// codificador.cpp - ver codificador.h
#include "codificador.h"
#include "registro.h"

#include <KPipeWire/PipeWireEncodedStream>
#include <QDateTime>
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
        Q_EMIT quadro(p.data(), p.isKeyFrame());
    });
    connect(m_fluxo.get(), &PipeWireEncodedStream::sizeChanged, this, [this](const QSize &s) {
        m_tamanho = s;
        Q_EMIT tamanhoMudou(s);
    });
    connect(m_fluxo.get(), &PipeWireEncodedStream::errorFound, this, &Codificador::erro);
    m_fluxo->start();
}

void Codificador::parar()
{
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
    // Limita a um reinício a cada 2 s: o receptor costuma repetir o pedido.
    const qint64 agora = QDateTime::currentMSecsSinceEpoch();
    if (!m_fluxo || agora - m_ultimoPedidoMs < 2000)
        return;
    m_ultimoPedidoMs = agora;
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
