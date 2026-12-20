// codificador.cpp - ver codificador.h
#include "codificador.h"
#include "registro.h"

#include <KPipeWire/PipeWireEncodedStream>
#include <QDateTime>
#include <atomic>
#include <QTimer>

Codificador::Codificador(QObject *parent)
    : QObject(parent)
{
}

Codificador::~Codificador()
{
    parar();
}

void Codificador::iniciar(uint no, int fps, int qualidade, bool baseline)
{
    m_baseline = baseline;
    m_no = no;
    m_fps = fps;
    m_qualidade = qualidade;
    criar();
}

void Codificador::criar()
{
    if (m_fluxo) {
        m_fluxo->disconnect(this);
        m_fluxo->stop();
        // O KPipeWire termina as threads de codificação de forma assíncrona;
        // o objeto antigo só pode ser apagado quando voltar a Idle.
        auto *velho = m_fluxo.release();
        if (velho->state() == PipeWireEncodedStream::Idle)
            velho->deleteLater();
        else
            connect(velho, &PipeWireEncodedStream::stateChanged, velho, [velho] {
                if (velho->state() == PipeWireEncodedStream::Idle)
                    velho->deleteLater();
            });
    }
    m_esperandoChave = true;
    m_segundosParado = 0;
    m_pacotesNoSegundo = 0;
    instalarDetector();
    if (!m_vigia.isActive()) {
        m_vigia.setInterval(1000);
        connect(&m_vigia, &QTimer::timeout, this, &Codificador::vigiar, Qt::UniqueConnection);
        m_vigia.start();
    }
    Registro::escrever(QStringLiteral("codificador: %1").arg(m_fluxo ? QStringLiteral("reiniciado") : QStringLiteral("iniciado")));
    m_fluxo = std::make_unique<PipeWireEncodedStream>();
    m_fluxo->setNodeId(m_no);
    m_fluxo->setMaxFramerate(quint32(m_fps), 1);
    m_fluxo->setMaxPendingFrames(3); // fila curta = menos atraso
    m_fluxo->setEncodingPreference(PipeWireEncodedStream::Speed);
    m_fluxo->setQuality(quint8(m_qualidade));

    const auto sugeridos = m_fluxo->suggestedEncoders();
    PipeWireEncodedStream::Encoder enc = m_baseline ? PipeWireEncodedStream::H264Baseline : PipeWireEncodedStream::H264Main;
    if (!m_baseline && !sugeridos.contains(enc) && sugeridos.contains(PipeWireEncodedStream::H264Baseline))
        enc = PipeWireEncodedStream::H264Baseline;
    m_fluxo->setEncoder(enc);

    connect(m_fluxo.get(), &PipeWireEncodedStream::newPacket, this, [this](const PipeWireEncodedStream::Packet &p) {
        if (m_esperandoChave && !p.isKeyFrame())
            return; // o receptor não decodifica nada antes do primeiro quadro-chave
        m_esperandoChave = false;
        const qint64 agora = QDateTime::currentMSecsSinceEpoch();
        m_ultimoPacoteMs = agora;
        if (p.isKeyFrame())
            m_ultimaChaveMs = agora;
        ++m_pacotesNoSegundo;
        Q_EMIT quadro(p.data(), p.isKeyFrame());
    });
    connect(m_fluxo.get(), &PipeWireEncodedStream::sizeChanged, this, [this](const QSize &s) {
        m_tamanho = s;
        Q_EMIT tamanhoMudou(s);
    });
    connect(m_fluxo.get(), &PipeWireEncodedStream::errorFound, this, &Codificador::erro);
    m_fluxo->start();
}

namespace {
std::atomic<int> g_filaCheia{0};
QtMessageHandler g_anterior = nullptr;

void aoMensagem(QtMsgType tipo, const QMessageLogContext &ctx, const QString &msg)
{
    // O KPipeWire só avisa pelo log quando descarta quadros porque a codificação não anda.
    if (ctx.category && qstrncmp(ctx.category, "kpipewire", 9) == 0 && msg.contains(QLatin1String("Encode queue is full")))
        g_filaCheia.fetch_add(1, std::memory_order_relaxed);
    if (g_anterior)
        g_anterior(tipo, ctx, msg);
}
} // namespace

void Codificador::instalarDetector()
{
    static bool feito = false;
    if (!feito) {
        feito = true;
        g_anterior = qInstallMessageHandler(aoMensagem);
    }
}

void Codificador::vigiar()
{
    // Travamento: o KWin continua mandando imagens (o KPipeWire avisa "fila cheia"),
    // mas nenhum quadro codificado sai há 3 s. Cria outro codificador.
    const int cheia = g_filaCheia.exchange(0, std::memory_order_relaxed);
    const int saiu = m_pacotesNoSegundo;
    m_pacotesNoSegundo = 0;
    if (saiu > 0) {
        m_segundosParado = 0; // está saindo vídeo: tudo certo
        return;
    }
    if (cheia == 0 && m_segundosParado == 0)
        return; // tela parada: o KWin não manda nada e nada sai, normal
    if (++m_segundosParado >= 3) {
        ++m_travamentos;
        Registro::escrever(QStringLiteral("codificador: travou (fila cheia e nada saindo há 3 s); criando outro (vez %1)").arg(m_travamentos));
        criar();
    }
}

void Codificador::parar()
{
    m_vigia.stop();
    if (!m_fluxo)
        return;
    m_fluxo->disconnect(this);
    m_fluxo->stop();
    auto *velho = m_fluxo.release();
    if (velho->state() == PipeWireEncodedStream::Idle)
        velho->deleteLater();
    else
        connect(velho, &PipeWireEncodedStream::stateChanged, velho, [velho] {
            if (velho->state() == PipeWireEncodedStream::Idle)
                velho->deleteLater();
        });
}

void Codificador::pedirQuadroChave()
{
    const qint64 agora = QDateTime::currentMSecsSinceEpoch();
    if (!m_fluxo || m_esperandoChave)
        return; // o primeiro quadro já será chave
    if (agora - m_ultimaChaveMs < 5000 || agora - m_ultimoPedidoMs < 10000)
        return; // um quadro-chave periódico vem logo
    m_ultimoPedidoMs = agora;
    Registro::escrever(QStringLiteral("codificador: sem quadro-chave há %1 s, reiniciando").arg((agora - m_ultimaChaveMs) / 1000));
    criar();
}

void Codificador::reiniciar()
{
    if (!m_no)
        return;
    m_ultimoPedidoMs = QDateTime::currentMSecsSinceEpoch();
    criar();
}

bool Codificador::ativo() const
{
    return m_fluxo && m_fluxo->state() == PipeWireEncodedStream::Recording;
}

QString Codificador::nomeCodificador() const
{
    if (!m_fluxo)
        return {};
    return m_fluxo->encoder() == PipeWireEncodedStream::H264Baseline ? QStringLiteral("H.264 Baseline") : QStringLiteral("H.264 Main");
}
