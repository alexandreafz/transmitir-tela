// transmissao.cpp - ver transmissao.h
#include "transmissao.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QScreen>

#include "codificador.h"
#include "emissorrtp.h"
#include "monitorvirtual.h"
#include "traducao.h"

Transmissao::Transmissao(QObject *parent)
    : QObject(parent)
{
    m_reconexao.setSingleShot(true);
    connect(&m_reconexao, &QTimer::timeout, this, &Transmissao::conectarAparelho);
    m_vigia.setInterval(1000);
    connect(&m_vigia, &QTimer::timeout, this, &Transmissao::vigiar);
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
    Q_EMIT estadoMudou(e);
}

void Transmissao::iniciar(const Aparelho &a, const OpcoesTransmissao &o)
{
    parar();
    m_aparelho = a;
    m_opcoes = o;
    m_tentativas = 0;
    mudar(Estado::Conectando);
    if (o.impedirSuspensao)
        inibir(true);

    m_monitor = std::make_unique<MonitorVirtual>();
    connect(m_monitor.get(), &MonitorVirtual::pronto, this, [this](uint no) {
        m_no = no;
        if (m_emissor)
            comecarCodificar();
    });
    connect(m_monitor.get(), &MonitorVirtual::falhou, this, [this](const QString &motivo) {
        Q_EMIT erro(motivo);
        parar();
    });
    connect(m_monitor.get(), &MonitorVirtual::fechado, this, [this] {
        // O KWin removeu a tela (ex.: desativada nas Configurações de telas).
        Q_EMIT aviso(T("Transmissão encerrada"), T("A tela da TV foi removida pelo sistema."));
        parar();
    });

    if (o.monitorVirtual) {
        const QSize logico(qRound(o.resolucao.width() / o.escala), qRound(o.resolucao.height() / o.escala));
        m_monitor->criarVirtual(nomeSaida(a), T("TV: %1").arg(a.nome), logico, o.escala);
    } else {
        QScreen *tela = nullptr;
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() == o.telaEspelhada)
                tela = s;
        m_monitor->espelhar(tela ? tela : QGuiApplication::primaryScreen());
    }
    if (m_estado == Estado::Parada)
        return; // o monitor falhou na hora
    conectarAparelho();
}

void Transmissao::conectarAparelho()
{
    if (m_estado == Estado::Parada)
        return;
    if (m_sessao) {
        m_sessao->disconnect(this);
        m_sessao.release()->deleteLater();
    }
    m_sessao = std::make_unique<SessaoCast>();
    connect(m_sessao.get(), &SessaoCast::pronta, this, &Transmissao::aoSessaoPronta);
    connect(m_sessao.get(), &SessaoCast::falhou, this, [this](const QString &m) { aoSessaoCaiu(m, true); });
    connect(m_sessao.get(), &SessaoCast::encerrada, this, [this](bool naTv) {
        aoSessaoCaiu(naTv ? T("A transmissão foi encerrada na TV.") : T("A conexão com a TV caiu."), !naTv);
    });

    ParametrosCast p;
    if (m_opcoes.monitorVirtual) {
        p.resolucao = m_opcoes.resolucao;
    } else {
        QScreen *tela = QGuiApplication::primaryScreen();
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() == m_opcoes.telaEspelhada)
                tela = s;
        p.resolucao = tela->size() * tela->devicePixelRatio();
    }
    p.quadrosPorSegundo = m_opcoes.quadrosPorSegundo;
    p.bitrateMaximo = m_opcoes.bitrateMaximo;
    p.atrasoMs = m_opcoes.atrasoMs;
    m_sessao->iniciar(m_aparelho.host, m_aparelho.porta, p);
}

void Transmissao::aoSessaoPronta()
{
    const FluxoCast &v = m_sessao->video();
    m_emissor = std::make_unique<EmissorRtp>(QHostAddress(m_sessao->host()), m_sessao->portaUdp());
    m_fluxoVideo = m_emissor->adicionarFluxo(v);
    m_emissor->setTaxaEnvio(qMax<qint64>(qint64(m_opcoes.bitrateMaximo) * 3, 40'000'000));
    connect(m_emissor.get(), &EmissorRtp::pedidoQuadroChave, this, [this](int) {
        if (m_codificador)
            m_codificador->pedirQuadroChave();
    });
    if (m_no)
        comecarCodificar();

    const bool reconexao = m_estado == Estado::Reconectando;
    m_tentativas = 0;
    m_ultimasConfirmacoes = 0;
    m_segundosSemConfirmacao = 0;
    m_vigia.start();
    mudar(Estado::Transmitindo);
    if (reconexao)
        Q_EMIT aviso(T("Transmissão retomada"), T("Reconectado a %1.").arg(m_aparelho.nome));
}

void Transmissao::comecarCodificar()
{
    if (!m_codificador) {
        m_codificador = std::make_unique<Codificador>();
        connect(m_codificador.get(), &Codificador::quadro, this, [this](const QByteArray &d, bool chave) {
            if (m_emissor)
                m_emissor->enviarQuadro(m_fluxoVideo, d, chave, EmissorRtp::agoraUs());
        });
        connect(m_codificador.get(), &Codificador::erro, this, [this](const QString &m) {
            Q_EMIT erro(T("Erro no codificador de vídeo: %1").arg(m));
        });
        m_codificador->iniciar(m_no, m_opcoes.quadrosPorSegundo, m_opcoes.qualidade);
    } else {
        m_codificador->reiniciar(); // sessão nova precisa começar num quadro-chave
    }
}

void Transmissao::aoSessaoCaiu(const QString &motivo, bool podeReconectar)
{
    if (m_estado == Estado::Parada)
        return;
    m_vigia.stop();
    m_emissor.reset();
    const bool nuncaConectou = m_estado == Estado::Conectando;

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
    parar();
}

void Transmissao::vigiar()
{
    if (m_estado != Estado::Transmitindo || !m_emissor)
        return;
    const auto est = m_emissor->estatisticas();
    const bool enviouQuadros = est.quadros != m_quadrosAntes;
    m_quadrosAntes = est.quadros;
    if (est.confirmacoes != m_ultimasConfirmacoes) {
        m_ultimasConfirmacoes = est.confirmacoes;
        m_segundosSemConfirmacao = 0;
    } else if (enviouQuadros && ++m_segundosSemConfirmacao >= 6) {
        // Mandando vídeo e o receptor calado há 6 s: conexão morta.
        m_segundosSemConfirmacao = 0;
        if (m_sessao)
            m_sessao->encerrar();
        aoSessaoCaiu(T("A TV parou de responder."), true);
    }
}

void Transmissao::parar()
{
    const bool estava = m_estado != Estado::Parada;
    m_estado = Estado::Parada; // antes de tudo: os sinais abaixo ignoram Parada
    m_reconexao.stop();
    m_vigia.stop();
    if (m_codificador)
        m_codificador->parar();
    m_codificador.reset();
    m_emissor.reset();
    if (m_sessao) {
        m_sessao->disconnect(this);
        m_sessao->encerrar();
        m_sessao.release()->deleteLater();
    }
    if (m_monitor) {
        m_monitor->disconnect(this);
        m_monitor->parar();
        m_monitor.reset();
    }
    m_no = 0;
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
    if (sim) {
        if (!m_cookieTela) {
            QDBusInterface ss(QStringLiteral("org.freedesktop.ScreenSaver"), QStringLiteral("/org/freedesktop/ScreenSaver"),
                              QStringLiteral("org.freedesktop.ScreenSaver"), bus);
            QDBusReply<uint> r = ss.call(QStringLiteral("Inhibit"), app, T("Transmitindo a tela para a TV"));
            if (r.isValid())
                m_cookieTela = r.value();
        }
        if (!m_cookieEnergia) {
            QDBusInterface pm(QStringLiteral("org.freedesktop.PowerManagement"), QStringLiteral("/org/freedesktop/PowerManagement/Inhibit"),
                              QStringLiteral("org.freedesktop.PowerManagement.Inhibit"), bus);
            QDBusReply<uint> r = pm.call(QStringLiteral("Inhibit"), app, T("Transmitindo a tela para a TV"));
            if (r.isValid())
                m_cookieEnergia = r.value();
        }
    } else {
        if (m_cookieTela) {
            QDBusInterface ss(QStringLiteral("org.freedesktop.ScreenSaver"), QStringLiteral("/org/freedesktop/ScreenSaver"),
                              QStringLiteral("org.freedesktop.ScreenSaver"), bus);
            ss.call(QStringLiteral("UnInhibit"), m_cookieTela);
            m_cookieTela = 0;
        }
        if (m_cookieEnergia) {
            QDBusInterface pm(QStringLiteral("org.freedesktop.PowerManagement"), QStringLiteral("/org/freedesktop/PowerManagement/Inhibit"),
                              QStringLiteral("org.freedesktop.PowerManagement.Inhibit"), bus);
            pm.call(QStringLiteral("UnInhibit"), m_cookieEnergia);
            m_cookieEnergia = 0;
        }
    }
}
