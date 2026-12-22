// transmissao.cpp - ver transmissao.h
#include "transmissao.h"
#include "registro.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QFile>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QScreen>

#include "audiotv.h"
#include "codificador.h"
#include "emissorrtp.h"
#include "codificadortv.h"
#include "miracast.h"
#include "monitorvirtual.h"
#include "sessaocast.h"
#include "traducao.h"

namespace {
template<typename T>
void soltar(std::unique_ptr<T> &p, QObject *dono)
{
    // Objetos que podem estar emitindo o sinal que nos trouxe até aqui: apagar depois.
    if (!p)
        return;
    p->disconnect(dono);
    p.release()->deleteLater();
}
} // namespace

Transmissao::Transmissao(QObject *parent)
    : QObject(parent)
{
    m_reconexao.setSingleShot(true);
    connect(&m_reconexao, &QTimer::timeout, this, &Transmissao::conectarAparelho);
    m_vigia.setInterval(1000);
    connect(&m_vigia, &QTimer::timeout, this, &Transmissao::vigiar);
    m_silencio.setInterval(20);
    m_silencio.setTimerType(Qt::PreciseTimer);
    connect(&m_silencio, &QTimer::timeout, this, &Transmissao::preencherSilencio);
}

Transmissao::~Transmissao()
{
    parar();
}

QString Transmissao::nomeSaida(const Aparelho &a)
{
    QString base = a.nome.isEmpty() ? a.id : a.nome;
    base.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]+")), QStringLiteral("-"));
    return QStringLiteral("TV-") + base.left(40);
}

void Transmissao::mudar(Estado e)
{
    if (m_estado == e)
        return;
    m_estado = e;
    static const char *nomes[] = {"parada", "conectando", "transmitindo", "reconectando"};
    Registro::escrever(QStringLiteral("estado: %1 (%2)").arg(QLatin1String(nomes[int(e)]), m_aparelho.nome));
    Q_EMIT estadoMudou(e);
}

QSize Transmissao::tamanhoEspelho() const
{
    QScreen *tela = QGuiApplication::primaryScreen();
    for (QScreen *s : QGuiApplication::screens())
        if (s->name() == m_opcoes.telaEspelhada)
            tela = s;
    return tela->size() * tela->devicePixelRatio();
}

void Transmissao::iniciar(const Aparelho &a, const OpcoesTransmissao &o)
{
    pararPor(QStringLiteral("outra transmissão pedida"));
    m_aparelho = a;
    m_opcoes = o;
    m_tentativas = 0;
    m_quedasCurtas = 0;
    mudar(Estado::Conectando);
    if (o.impedirSuspensao)
        inibir(true);

    if (o.audio) {
        m_audio = std::make_unique<AudioTv>();
        if (m_audio->criar(T("TV: %1").arg(a.nome), o.audioPadrao))
            connect(m_audio.get(), &AudioTv::pcm, this, &Transmissao::aoAudio);
        else
            m_audio.reset();
    }

    // No Cast a tela já pode nascer; no Miracast o tamanho sai da negociação com a TV.
    if (a.tipo == Aparelho::Tipo::Cast)
        criarTela(o.monitorVirtual ? o.resolucao : tamanhoEspelho());
    if (m_estado == Estado::Parada)
        return; // a tela falhou na hora
    conectarAparelho();
}

void Transmissao::criarTela(const QSize &pixels)
{
    if (m_monitor)
        return;
    m_tamanhoTela = pixels;
    if (qEnvironmentVariableIsSet("TRANSMITIR_TESTE_NO")) { // teste: nó PipeWire pronto, sem o KWin
        m_no = qEnvironmentVariable("TRANSMITIR_TESTE_NO").toUInt();
        return;
    }
    m_monitor = std::make_unique<MonitorVirtual>();
    connect(m_monitor.get(), &MonitorVirtual::pronto, this, [this](uint no) {
        m_no = no;
        if (m_emissor || m_ts)
            comecarCodificar();
    });
    connect(m_monitor.get(), &MonitorVirtual::falhou, this, [this](const QString &motivo) {
        Registro::escrever(QStringLiteral("tela: o KWin recusou (%1)").arg(motivo));
        Q_EMIT erro(motivo);
        QTimer::singleShot(0, this, [this] { pararPor(QStringLiteral("a tela não pôde ser criada")); });
    });
    connect(m_monitor.get(), &MonitorVirtual::fechado, this, [this] {
        // O KWin removeu a tela (ex.: desativada nas Configurações de telas).
        Q_EMIT aviso(T("Transmissão encerrada"), T("A tela da TV foi removida pelo sistema."));
        QTimer::singleShot(0, this, [this] { pararPor(QStringLiteral("o KWin removeu a tela da TV")); });
    });

    if (m_opcoes.monitorVirtual) {
        const QSize logico(qRound(pixels.width() / m_opcoes.escala), qRound(pixels.height() / m_opcoes.escala));
        m_monitor->criarVirtual(nomeSaida(m_aparelho), T("TV: %1").arg(m_aparelho.nome), logico, m_opcoes.escala);
    } else {
        QScreen *tela = nullptr;
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() == m_opcoes.telaEspelhada)
                tela = s;
        m_monitor->espelhar(tela ? tela : QGuiApplication::primaryScreen());
    }
}

void Transmissao::conectarAparelho()
{
    if (m_estado == Estado::Parada)
        return;
    desmontarSessao();
    if (m_aparelho.tipo == Aparelho::Tipo::Cast)
        conectarCast();
    else
        conectarMiracast();
}

// ------------------------------------------------------------------ Cast
void Transmissao::conectarCast()
{
    m_sessao = std::make_unique<SessaoCast>();
    connect(m_sessao.get(), &SessaoCast::pronta, this, &Transmissao::aoCastPronto);
    connect(m_sessao.get(), &SessaoCast::aguardandoAceite, this, [this] {
        Q_EMIT aviso(T("Confirme na TV"), T("%1 está perguntando se aceita a transmissão. Escolha Permitir com o controle remoto.").arg(m_aparelho.nome));
    });
    connect(m_sessao.get(), &SessaoCast::falhou, this, [this](const QString &m) { aoSessaoCaiu(m, true); });
    connect(m_sessao.get(), &SessaoCast::encerrada, this, [this](bool naTv) {
        aoSessaoCaiu(naTv ? T("A transmissão foi encerrada na TV.") : T("A conexão com a TV caiu."), !naTv);
    });

    ParametrosCast p;
    p.resolucao = m_tamanhoTela;
    p.quadrosPorSegundo = qpsCast();
    p.bitrateMaximo = m_opcoes.bitrateMaximo;
    // 60 ms (o padrão) só foi aprovado no Mi Box. Nos outros, se o usuário não escolheu
    // outro valor, usa os 400 ms que o openscreen usa por padrão.
    if (m_opcoes.atrasoMs == OpcoesTransmissao().atrasoMs && !m_aparelho.modelo.startsWith(QLatin1String("MIBOX")))
        p.atrasoMs = 400;
    else
        p.atrasoMs = m_opcoes.atrasoMs;
    Registro::escrever(QStringLiteral("Cast: modelo %1, atraso %2 ms").arg(m_aparelho.modelo).arg(p.atrasoMs));
    p.audio = m_audio != nullptr;
    m_sessao->iniciar(m_aparelho.host, m_aparelho.porta, p);
}

void Transmissao::aoCastPronto()
{
    m_emissor = std::make_unique<EmissorRtp>(QHostAddress(m_sessao->host()), m_sessao->portaUdp());
    m_fluxoVideo = m_emissor->adicionarFluxo(m_sessao->video());
    m_fluxoAudio = m_sessao->audio().aceito ? m_emissor->adicionarFluxo(m_sessao->audio()) : -1;
    if (m_fluxoAudio >= 0 && !m_opus)
        m_opus = std::make_unique<CodificadorOpus>();
    m_emissor->setTaxaEnvio(qMax<qint64>(qint64(m_opcoes.bitrateMaximo) * 3, 40'000'000));
    connect(m_emissor.get(), &EmissorRtp::pedidoQuadroChave, this, [this](int fluxo) {
        Registro::escrever(QStringLiteral("TV pediu quadro-chave (fluxo %1)").arg(fluxo));
        if (fluxo != m_fluxoVideo)
            return;
        if (m_codificadorTv)
            m_codificadorTv->pedirQuadroChave();
        else if (m_codificador)
            m_codificador->pedirQuadroChave();
    });
    m_ultimasConfirmacoes = 0;
    m_segundosSemConfirmacao = 0;
    m_segundosRegistro = 0;
    m_regAnt = {};
    Registro::escrever(QStringLiteral("sessão Cast pronta: %1:%2, %3 qps, áudio %4")
                           .arg(m_sessao->host()).arg(m_sessao->portaUdp())
                           .arg(qpsCast()).arg(m_fluxoAudio >= 0 ? QStringLiteral("sim") : QStringLiteral("não")));
    m_vigia.start();
    comecouTransmitir();
}

// ------------------------------------------------------------------ Miracast
void Transmissao::conectarMiracast()
{
    m_wfd = std::make_unique<SessaoWfd>();
    if (!m_wfd->escutar(7236)) {
        Q_EMIT erro(T("A porta 7236 (RTSP do Miracast) já está em uso por outro programa."));
        QTimer::singleShot(0, this, [this] { pararPor(QStringLiteral("porta 7236 ocupada")); });
        return;
    }
    connect(m_wfd.get(), &SessaoWfd::negociada, this, [this] {
        criarTela(m_opcoes.monitorVirtual ? m_wfd->resolucao() : tamanhoEspelho());
    });
    connect(m_wfd.get(), &SessaoWfd::tocar, this, &Transmissao::aoMiracastTocar);
    connect(m_wfd.get(), &SessaoWfd::pedidoQuadroChave, this, [this] {
        if (m_codificadorTv)
            m_codificadorTv->pedirQuadroChave();
    });
    connect(m_wfd.get(), &SessaoWfd::encerrada, this, [this](const QString &m, bool naTv) { aoSessaoCaiu(m, !naTv); });

    Registro::escrever(QStringLiteral("Miracast: conectando por Wi-Fi Direct a %1").arg(m_aparelho.nome));
    m_p2p = std::make_unique<ConexaoMiracast>();
    // Ligada no Wi-Fi Direct, a TV fica preta até abrir o RTSP; sem isto, ficaria assim para sempre.
    connect(m_p2p.get(), &ConexaoMiracast::conectada, m_wfd.get(), [this] {
        QTimer::singleShot(30000, m_wfd.get(), [this] {
            if (m_estado != Estado::Transmitindo && m_wfd)
                aoSessaoCaiu(m_wfd->enderecoTv().isNull()
                                 ? T("A TV conectou por Wi-Fi Direct, mas não abriu a porta 7236 do computador. Veja o firewall na aba Ajuda.")
                                 : T("A TV não concluiu a negociação Miracast."), true);
        });
    });
    connect(m_p2p.get(), &ConexaoMiracast::falhou, this, [this](const QString &m) { aoSessaoCaiu(m, true); });
    connect(m_p2p.get(), &ConexaoMiracast::caiu, this, [this] { aoSessaoCaiu(T("A conexão Wi-Fi Direct com a TV caiu."), true); });
    if (qEnvironmentVariableIsSet("TRANSMITIR_TESTE_MIRACAST"))
        return; // tools/tv_miracast_simulada.py conecta direto na porta 7236
    // Visto numa Samsung DU7700 com placa Intel: com o Wi-Fi em 5 GHz a TV não entra na rede
    // direta (que fica em 2,4 GHz); com o Wi-Fi em 2,4 GHz as duas dividem o canal e funciona.
    const int mhz = ConexaoMiracast::frequenciaWifi();
    Registro::escrever(QStringLiteral("Miracast: Wi-Fi normal em %1 MHz").arg(mhz));
    if (mhz > 4000 && m_estado == Estado::Conectando)
        Q_EMIT aviso(T("Wi-Fi em 5 GHz"), T("A conexão direta com a TV pode não completar. Se falhar, mude o Wi-Fi para a rede de 2,4 GHz."));
    m_p2p->conectar(m_aparelho.id);
}

void Transmissao::aoMiracastTocar()
{
    m_ts = std::make_unique<EmissorTs>(m_wfd->enderecoTv(), m_wfd->portaRtp(), m_wfd->resolucao(), m_wfd->aac() && m_audio);
    if (!m_ts->ok()) {
        aoSessaoCaiu(T("Não foi possível preparar o vídeo MPEG-TS."), false);
        return;
    }
    m_segundosRegistro = 0;
    m_vigia.start();
    comecouTransmitir();
}

// ------------------------------------------------------------------ comum
void Transmissao::comecouTransmitir()
{
    if (m_no)
        comecarCodificar();
    const bool reconexao = m_estado == Estado::Reconectando;
    m_tentativas = 0;
    m_inicioSessaoUs = EmissorRtp::agoraUs();
    mudar(Estado::Transmitindo);
    m_audioAteUs = 0;
    m_silencio.start();
    if (reconexao)
        Q_EMIT aviso(T("Transmissão retomada"), T("Reconectado a %1.").arg(m_aparelho.nome));
}

int Transmissao::qpsCast() const
{
    // O codificador de cadência fixa (libx264, no processador) vai bem a 30 qps em 1080p.
    return qBound(10, m_opcoes.quadrosPorSegundo, 30);
}

void Transmissao::comecarCodificar()
{
    // Cast e Miracast usam o codificador de cadência fixa: a TV recebe quadros sempre (mesmo
    // com a tela parada) e um quadro-chave por segundo. O KPipeWire só codifica quando o KWin
    // manda imagem nova, o que na tela virtual dava ~5 qps no Cast e, se o primeiro
    // quadro-chave se perdesse com a tela parada, a TV ficava preta para sempre.
    // TRANSMITIR_KPIPEWIRE=1 volta ao caminho antigo no Cast (diagnóstico).
    const bool cast = m_aparelho.tipo == Aparelho::Tipo::Cast;
    if (!cast || !qEnvironmentVariableIsSet("TRANSMITIR_KPIPEWIRE")) {
        if (m_codificadorTv) {
            m_codificadorTv->pedirQuadroChave(); // sessão nova precisa começar num quadro-chave
            return;
        }
        m_codificadorTv = std::make_unique<CodificadorTv>();
        connect(m_codificadorTv.get(), &CodificadorTv::quadro, this, [this](const QByteArray &d, bool chave, qint64 instanteUs) {
            if (m_ts)
                m_ts->video(d, chave, instanteUs);
            else if (m_emissor)
                m_emissor->enviarQuadro(m_fluxoVideo, d, chave, instanteUs);
        });
        connect(m_codificadorTv.get(), &CodificadorTv::erro, this, [this](const QString &m) {
            Q_EMIT erro(T("Erro no codificador de vídeo: %1").arg(m));
        });
        if (cast) {
            const QSize t(m_tamanhoTela.width() & ~1, m_tamanhoTela.height() & ~1);
            m_codificadorTv->iniciar(m_no, t, qpsCast(), qBound(2'000'000, m_opcoes.bitrateMaximo, 8'000'000));
        } else {
            m_codificadorTv->iniciar(m_no, m_wfd->resolucao(), m_wfd->quadrosPorSegundo(), 8'000'000);
        }
        return;
    }
    if (!m_codificador) {
        m_codificador = std::make_unique<Codificador>();
        connect(m_codificador.get(), &Codificador::quadro, this, [this](const QByteArray &d, bool chave) {
            const qint64 agora = EmissorRtp::agoraUs();
            if (m_emissor)
                m_emissor->enviarQuadro(m_fluxoVideo, d, chave, agora);
        });
        connect(m_codificador.get(), &Codificador::erro, this, [this](const QString &m) {
            Q_EMIT erro(T("Erro no codificador de vídeo: %1").arg(m));
        });
        m_codificador->iniciar(m_no, m_opcoes.quadrosPorSegundo, m_opcoes.qualidade);
    } else {
        m_codificador->reiniciar(); // sessão nova precisa começar num quadro-chave
    }
}

void Transmissao::aoAudio(const QByteArray &pcm, qint64 instanteUs)
{
    if (m_estado != Estado::Transmitindo)
        return;
    m_audioAteUs = qMax(m_audioAteUs, instanteUs) + qint64(pcm.size() / 4) * 1'000'000 / 48000;
    enviarPcm(pcm, instanteUs);
}

void Transmissao::preencherSilencio()
{
    // O PipeWire suspende a saída "TV: ..." quando nada toca e o som para de chegar.
    // Prometemos uma faixa de som à TV: há receptores que não mostram a imagem
    // enquanto ela não começa. Então o vazio vira silêncio, sem buracos no tempo.
    if (m_estado != Estado::Transmitindo || !m_audio)
        return;
    const qint64 agora = EmissorRtp::agoraUs();
    if (agora - m_audioAteUs < 60'000)
        return; // há som de verdade chegando
    if (agora - m_audioAteUs > 500'000)
        m_audioAteUs = agora - 40'000; // começo da sessão ou pausa longa do programa
    const qint64 falta = (agora - 30'000 - m_audioAteUs) / 10'000; // blocos de 10 ms
    if (falta <= 0)
        return;
    const qint64 instante = m_audioAteUs;
    m_audioAteUs += falta * 10'000;
    enviarPcm(QByteArray(int(falta) * 480 * 4, char(0)), instante);
}

void Transmissao::enviarPcm(const QByteArray &pcm, qint64 instanteUs)
{
    if (m_emissor && m_fluxoAudio >= 0 && m_opus) {
        for (const auto &[pacote, instante] : m_opus->codificar(pcm, instanteUs))
            m_emissor->enviarQuadro(m_fluxoAudio, pacote, true, instante);
    } else if (m_ts) {
        m_ts->audio(pcm, instanteUs);
    }
}

void Transmissao::desmontarSessao()
{
    m_vigia.stop();
    m_silencio.stop();
    m_emissor.reset();
    m_ts.reset();
    m_fluxoVideo = m_fluxoAudio = -1;
    if (m_sessao) {
        m_sessao->disconnect(this);
        m_sessao->encerrar();
        soltar(m_sessao, this);
    }
    if (m_wfd) {
        m_wfd->disconnect(this);
        m_wfd->encerrar();
        soltar(m_wfd, this);
    }
    if (m_p2p) {
        m_p2p->disconnect(this);
        m_p2p->desconectar();
        soltar(m_p2p, this);
    }
}

void Transmissao::aoSessaoCaiu(const QString &motivo, bool podeReconectar)
{
    if (m_estado == Estado::Parada)
        return;
    m_vigia.stop();
    m_silencio.stop();
    Registro::escrever(QStringLiteral("caiu: %1 | %2%3").arg(motivo, resumoEstatisticas(),
                                                            podeReconectar ? QString() : QStringLiteral(" | sem reconexão")));
    m_emissor.reset();
    m_ts.reset();
    const bool nuncaConectou = m_estado == Estado::Conectando;

    // Cada reconexão Miracast recria a rede Wi-Fi Direct. Insistir sem fim quando a TV sempre
    // desiste só castiga o Wi-Fi (um notebook travou depois de mais de 25 seguidas).
    if (m_aparelho.tipo == Aparelho::Tipo::Miracast && podeReconectar && !nuncaConectou) {
        if (m_estado == Estado::Transmitindo)
            m_quedasCurtas = EmissorRtp::agoraUs() - m_inicioSessaoUs < 60'000'000 ? m_quedasCurtas + 1 : 0;
        if (m_quedasCurtas >= 3 || m_tentativas >= 5) {
            Q_EMIT aviso(T("Transmissão encerrada"), T("A conexão Miracast caiu várias vezes seguidas e o programa parou de insistir. Se a TV estiver na mesma rede, use o Google Cast."));
            QTimer::singleShot(0, this, [this] { pararPor(QStringLiteral("quedas seguidas no Miracast")); });
            return;
        }
    }

    if (podeReconectar && m_opcoes.reconectar && !nuncaConectou) {
        const int espera = qMin(1 << qMin(m_tentativas, 4), 15); // 1, 2, 4, 8, 15, 15... s
        ++m_tentativas;
        if (m_estado != Estado::Reconectando)
            Q_EMIT aviso(T("Reconectando…"), T("%1 Tentando de novo.").arg(motivo));
        mudar(Estado::Reconectando);
        m_reconexao.start(espera * 1000);
        return;
    }
    if (nuncaConectou)
        Q_EMIT erro(T("Não foi possível transmitir para %1: %2").arg(m_aparelho.nome, motivo));
    else
        Q_EMIT aviso(T("Transmissão encerrada"), motivo);
    QTimer::singleShot(0, this, [this, motivo] { pararPor(motivo); });
}

QString Transmissao::wifi()
{
    // /proc/net/wireless: interface, status, qualidade, sinal (dBm), ruído...
    QFile f(QStringLiteral("/proc/net/wireless"));
    if (!f.open(QIODevice::ReadOnly))
        return QStringLiteral("wifi ?");
    const auto linhas = f.readAll().split('\n');
    for (const QByteArray &l : linhas) {
        const auto c = l.simplified().split(' ');
        if (c.size() >= 4 && c[0].endsWith(':'))
            return QStringLiteral("wifi %1 sinal %2 dBm").arg(QString::fromLatin1(c[0].chopped(1)), QString::fromLatin1(c[3]).remove(u'.'));
    }
    return QStringLiteral("wifi ?");
}

QString Transmissao::resumoEstatisticas()
{
    if (!m_emissor)
        return QStringLiteral("sem emissor");
    const auto e = m_emissor->estatisticas();
    const QString r = QStringLiteral("quadros %1 (+%2) pacotes %3 reenvios +%4 confirmações +%5 pedidos-chave +%6 atraso TV %7 ms | %8")
                          .arg(e.quadros).arg(e.quadros - m_regAnt.quadros).arg(e.pacotes)
                          .arg(e.reenvios - m_regAnt.reenvios).arg(e.confirmacoes - m_regAnt.confirmacoes)
                          .arg(e.pedidosChave - m_regAnt.pedidosChave).arg(e.atrasoReceptorMs).arg(wifi());
    m_regAnt = e;
    return r;
}

void Transmissao::vigiar()
{
    if (m_estado == Estado::Transmitindo && m_ts) {
        if (++m_segundosRegistro >= 5) {
            m_segundosRegistro = 0;
            Registro::escrever(QStringLiteral("Miracast: %1 | %2").arg(m_ts->resumo(), wifi()));
        }
        return;
    }
    if (m_estado != Estado::Transmitindo || !m_emissor)
        return;
    const auto est = m_emissor->estatisticas();
    if (++m_segundosRegistro >= 10) {
        m_segundosRegistro = 0;
        Registro::escrever(resumoEstatisticas());
        Registro::escrever(QStringLiteral("  fluxos: %1").arg(m_emissor->diagnostico()));
    }
    const bool enviouQuadros = est.quadros != m_quadrosAntes;
    m_quadrosAntes = est.quadros;
    if (est.confirmacoes != m_ultimasConfirmacoes) {
        m_ultimasConfirmacoes = est.confirmacoes;
        m_segundosSemConfirmacao = 0;
    } else if (enviouQuadros && ++m_segundosSemConfirmacao >= 2) {
        Registro::escrever(QStringLiteral("TV sem confirmar quadros há %1 s | %2").arg(m_segundosSemConfirmacao).arg(wifi()));
    }
    if (m_segundosSemConfirmacao >= 6) {
        // Mandando vídeo e o receptor calado há 6 s: conexão morta.
        m_segundosSemConfirmacao = 0;
        if (m_sessao)
            m_sessao->encerrar();
        aoSessaoCaiu(T("A TV parou de responder."), true);
    }
}

void Transmissao::pararPor(const QString &motivo)
{
    m_motivoParada = motivo;
    parar();
}

void Transmissao::parar()
{
    const bool estava = m_estado != Estado::Parada;
    if (estava)
        Registro::escrever(QStringLiteral("parada (%1): %2").arg(m_aparelho.nome, m_motivoParada.isEmpty() ? QStringLiteral("sem motivo anotado") : m_motivoParada));
    m_motivoParada.clear();
    m_estado = Estado::Parada; // antes de tudo: os sinais abaixo ignoram Parada
    m_reconexao.stop();
    desmontarSessao();
    if (m_codificador)
        m_codificador->parar();
    m_codificador.reset();
    m_codificadorTv.reset();
    m_opus.reset();
    if (m_audio) {
        m_audio->disconnect(this);
        m_audio->destruir();
        m_audio.reset();
    }
    if (m_monitor) {
        m_monitor->disconnect(this);
        m_monitor->parar();
        soltar(m_monitor, this);
    }
    m_no = 0;
    m_tamanhoTela = {};
    inibir(false);
    if (estava)
        Q_EMIT estadoMudou(Estado::Parada);
}

QString Transmissao::resumo() const
{
    switch (m_estado) {
    case Estado::Parada:
        return T("Nada sendo transmitido");
    case Estado::Conectando:
        return T("Conectando a %1…").arg(m_aparelho.nome);
    case Estado::Reconectando:
        return T("Reconectando a %1…").arg(m_aparelho.nome);
    case Estado::Transmitindo:
        break;
    }
    QString s = T("Transmitindo para %1").arg(m_aparelho.nome);
    if (m_emissor) {
        const auto e = m_emissor->estatisticas();
        s += T("\n%1 quadros, %2 reenvios, atraso na TV %3 ms").arg(e.quadros).arg(e.reenvios).arg(e.atrasoReceptorMs);
    }
    return s;
}

void Transmissao::inibir(bool sim)
{
    auto bus = QDBusConnection::sessionBus();
    const QString app = QStringLiteral("Transmitir Tela");
    QDBusInterface ss(QStringLiteral("org.freedesktop.ScreenSaver"), QStringLiteral("/org/freedesktop/ScreenSaver"),
                      QStringLiteral("org.freedesktop.ScreenSaver"), bus);
    QDBusInterface pm(QStringLiteral("org.freedesktop.PowerManagement"), QStringLiteral("/org/freedesktop/PowerManagement/Inhibit"),
                      QStringLiteral("org.freedesktop.PowerManagement.Inhibit"), bus);
    if (sim) {
        if (!m_cookieTela) {
            QDBusReply<uint> r = ss.call(QStringLiteral("Inhibit"), app, T("Transmitindo a tela para a TV"));
            if (r.isValid())
                m_cookieTela = r.value();
        }
        if (!m_cookieEnergia) {
            QDBusReply<uint> r = pm.call(QStringLiteral("Inhibit"), app, T("Transmitindo a tela para a TV"));
            if (r.isValid())
                m_cookieEnergia = r.value();
        }
    } else {
        if (m_cookieTela) {
            ss.call(QStringLiteral("UnInhibit"), m_cookieTela);
            m_cookieTela = 0;
        }
        if (m_cookieEnergia) {
            pm.call(QStringLiteral("UnInhibit"), m_cookieEnergia);
            m_cookieEnergia = 0;
        }
    }
}
