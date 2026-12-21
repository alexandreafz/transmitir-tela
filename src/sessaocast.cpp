// sessaocast.cpp - ver sessaocast.h
#include "sessaocast.h"
#include "registro.h"

#include <QJsonArray>
#include <QRandomGenerator>
#include <QTimer>

#include "traducao.h"

namespace {
constexpr char kAppEspelhamento[] = "0F5096E8";

QByteArray aleatorio(int n)
{
    QByteArray b(n, Qt::Uninitialized);
    QRandomGenerator::system()->generate(b.begin(), b.end());
    return b;
}

quint32 ssrcAleatorio(quint32 base)
{
    // Faixas distintas para áudio e vídeo (o openscreen faz o mesmo).
    return base + QRandomGenerator::system()->bounded(1u, 0x0FFFFFFFu);
}
} // namespace

SessaoCast::SessaoCast(QObject *parent)
    : QObject(parent)
{
    connect(&m_canal, &CanalCast::conectado, this, [this] {
        m_canal.enviar(QStringLiteral("receiver-0"), QString::fromLatin1(Ns::Receptor),
                       {{QStringLiteral("type"), QStringLiteral("LAUNCH")},
                        {QStringLiteral("appId"), QString::fromLatin1(kAppEspelhamento)},
                        {QStringLiteral("requestId"), m_pedido++}});
    });
    connect(&m_canal, &CanalCast::mensagem, this, &SessaoCast::aoMensagem);
    connect(&m_canal, &CanalCast::erro, this, [this](const QString &e) {
        if (m_encerrando)
            return;
        if (m_ativa)
            Q_EMIT encerrada(false);
        else
            Q_EMIT falhou(e);
        m_ativa = false;
    });
    connect(&m_canal, &CanalCast::desconectado, this, [this] {
        if (m_ativa && !m_encerrando)
            Q_EMIT encerrada(false);
        m_ativa = false;
    });
}

SessaoCast::~SessaoCast()
{
    encerrar();
}

void SessaoCast::iniciar(const QString &host, quint16 porta, const ParametrosCast &p)
{
    m_param = p;
    m_host = host;
    m_transporte.clear();
    m_idSessao.clear();
    m_ativa = false;
    m_encerrando = false;

    m_video = {};
    m_video.indice = 0;
    m_video.ssrc = ssrcAleatorio(0x20000000);
    m_video.tipoPayload = 96;
    m_video.relogio = 90000;
    m_video.chaveAes = aleatorio(16);
    m_video.mascaraIv = aleatorio(16);

    m_audio = {};
    m_audio.indice = 1;
    m_audio.ssrc = ssrcAleatorio(0x10000000);
    m_audio.tipoPayload = 127;
    m_audio.relogio = 48000;
    m_audio.chaveAes = aleatorio(16);
    m_audio.mascaraIv = aleatorio(16);

    m_canal.conectar(host, porta);

    // Se nada acontecer em 60 s, desiste. TVs como as Samsung pedem confirmação na
    // tela na primeira vez, e quem está usando precisa de tempo para achar o controle.
    QTimer::singleShot(60000, this, [this] {
        if (!m_ativa && !m_encerrando && m_portaUdp == 0) {
            Q_EMIT falhou(T("O aparelho não aceitou o espelhamento a tempo."));
            encerrar();
        }
    });
}

void SessaoCast::encerrar()
{
    if (m_encerrando)
        return;
    m_encerrando = true;
    if (m_canal.aberto()) {
        if (!m_idSessao.isEmpty())
            m_canal.enviar(QStringLiteral("receiver-0"), QString::fromLatin1(Ns::Receptor),
                           {{QStringLiteral("type"), QStringLiteral("STOP")},
                            {QStringLiteral("sessionId"), m_idSessao},
                            {QStringLiteral("requestId"), m_pedido++}});
        if (!m_transporte.isEmpty())
            m_canal.enviar(m_transporte, QString::fromLatin1(Ns::Conexao), {{QStringLiteral("type"), QStringLiteral("CLOSE")}});
    }
    m_canal.fechar();
    m_ativa = false;
    m_portaUdp = 0;
}

void SessaoCast::aoMensagem(const QString &origem, const QString &ns, const QJsonObject &json)
{
    const QString tipo = json.value(QStringLiteral("type")).toString();

    if (ns == QLatin1String(Ns::Receptor) && tipo == QLatin1String("RECEIVER_STATUS")) {
        const QJsonArray apps = json.value(QStringLiteral("status")).toObject().value(QStringLiteral("applications")).toArray();
        bool nossoAberto = false;
        for (const QJsonValue &v : apps) {
            const QJsonObject a = v.toObject();
            if (a.value(QStringLiteral("appId")).toString() != QLatin1String(kAppEspelhamento))
                continue;
            const QString sessao = a.value(QStringLiteral("sessionId")).toString();
            if (!m_idSessao.isEmpty() && sessao != m_idSessao)
                continue; // outro emissor abriu um espelhamento novo
            nossoAberto = true;
            if (m_transporte.isEmpty()) {
                m_idSessao = sessao;
                m_transporte = a.value(QStringLiteral("transportId")).toString();
                m_canal.conectarDestino(m_transporte);
                enviarOferta();
            }
        }
        if (!nossoAberto && !m_transporte.isEmpty() && !m_encerrando) {
            // O app de espelhamento foi fechado na TV (botão voltar, outro app etc.).
            m_encerrando = true;
            m_canal.fechar();
            if (m_ativa)
                Q_EMIT encerrada(true);
            else
                Q_EMIT falhou(T("O aparelho fechou o espelhamento."));
            m_ativa = false;
        }
        return;
    }

    if (ns == QLatin1String(Ns::Receptor) && tipo == QLatin1String("LAUNCH_STATUS")) {
        // USER_PENDING_AUTHORIZATION: esperando o usuário; USER_ALLOWED: aceitou.
        const QString st = json.value(QStringLiteral("status")).toString();
        Registro::escrever(QStringLiteral("abertura na TV: %1").arg(st));
        if (st == QLatin1String("USER_PENDING_AUTHORIZATION"))
            Q_EMIT aguardandoAceite();
        return;
    }

    if (ns == QLatin1String(Ns::Receptor) && (tipo == QLatin1String("LAUNCH_ERROR") || tipo == QLatin1String("INVALID_REQUEST"))) {
        Q_EMIT falhou(T("O aparelho recusou abrir o espelhamento (%1).").arg(json.value(QStringLiteral("reason")).toString(tipo)));
        encerrar();
        return;
    }

    if (ns == QLatin1String(Ns::Conexao) && tipo == QLatin1String("CLOSE") && origem == m_transporte) {
        if (!m_encerrando) {
            m_encerrando = true;
            m_canal.fechar();
            if (m_ativa)
                Q_EMIT encerrada(true);
            m_ativa = false;
        }
        return;
    }

    if (ns == QLatin1String(Ns::Webrtc) && tipo == QLatin1String("ANSWER")) {
        if (json.value(QStringLiteral("result")).toString() != QLatin1String("ok")) {
            const QJsonObject e = json.value(QStringLiteral("error")).toObject();
            Q_EMIT falhou(T("O aparelho recusou o vídeo oferecido: %1").arg(e.value(QStringLiteral("description")).toString()));
            encerrar();
            return;
        }
        const QJsonObject r = json.value(QStringLiteral("answer")).toObject();
        m_portaUdp = quint16(r.value(QStringLiteral("udpPort")).toInt());
        const QJsonArray indices = r.value(QStringLiteral("sendIndexes")).toArray();
        const QJsonArray ssrcs = r.value(QStringLiteral("ssrcs")).toArray();
        for (int i = 0; i < indices.size(); ++i) {
            const int idx = indices.at(i).toInt();
            const quint32 ssrc = quint32(ssrcs.at(i).toDouble());
            FluxoCast &f = (idx == m_audio.indice && m_param.audio) ? m_audio : m_video;
            f.aceito = true;
            f.ssrcReceptor = ssrc;
        }
        const QJsonObject dim = r.value(QStringLiteral("display")).toObject().value(QStringLiteral("dimensions")).toObject();
        m_telaReceptor = QSize(dim.value(QStringLiteral("width")).toInt(), dim.value(QStringLiteral("height")).toInt());
        if (!m_video.aceito || m_portaUdp == 0) {
            Q_EMIT falhou(T("O aparelho não aceitou o vídeo."));
            encerrar();
            return;
        }
        m_ativa = true;
        Q_EMIT pronta();
        return;
    }
}

void SessaoCast::enviarOferta()
{
    auto base = [this](const FluxoCast &f, const QString &tipo) {
        return QJsonObject{
            {QStringLiteral("index"), f.indice},
            {QStringLiteral("type"), tipo},
            {QStringLiteral("rtpProfile"), QStringLiteral("cast")},
            {QStringLiteral("rtpPayloadType"), int(f.tipoPayload)},
            {QStringLiteral("ssrc"), double(f.ssrc)},
            {QStringLiteral("targetDelay"), m_param.atrasoMs},
            {QStringLiteral("aesKey"), QString::fromLatin1(f.chaveAes.toHex())},
            {QStringLiteral("aesIvMask"), QString::fromLatin1(f.mascaraIv.toHex())},
            {QStringLiteral("receiverRtcpEventLog"), false},
            {QStringLiteral("timeBase"), QStringLiteral("1/%1").arg(f.relogio)},
        };
    };

    QJsonArray fluxos;
    if (m_param.audio) {
        QJsonObject a = base(m_audio, QStringLiteral("audio_source"));
        a.insert(QStringLiteral("codecName"), QStringLiteral("opus"));
        a.insert(QStringLiteral("channels"), 2);
        a.insert(QStringLiteral("bitRate"), 128000);
        fluxos.append(a);
    }
    QJsonObject v = base(m_video, QStringLiteral("video_source"));
    v.insert(QStringLiteral("codecName"), QStringLiteral("h264"));
    v.insert(QStringLiteral("channels"), 1);
    v.insert(QStringLiteral("maxFrameRate"), QString::number(m_param.quadrosPorSegundo * 1000) + QStringLiteral("/1000"));
    v.insert(QStringLiteral("maxBitRate"), m_param.bitrateMaximo);
    v.insert(QStringLiteral("resolutions"),
             QJsonArray{QJsonObject{{QStringLiteral("width"), m_param.resolucao.width()},
                                    {QStringLiteral("height"), m_param.resolucao.height()}}});
    fluxos.append(v);

    m_canal.enviar(m_transporte, QString::fromLatin1(Ns::Webrtc),
                   {{QStringLiteral("type"), QStringLiteral("OFFER")},
                    {QStringLiteral("seqNum"), m_seq++},
                    {QStringLiteral("offer"),
                     QJsonObject{{QStringLiteral("castMode"), QStringLiteral("mirroring")},
                                 {QStringLiteral("receiverGetStatus"), true},
                                 {QStringLiteral("supportedStreams"), fluxos}}}});
}
