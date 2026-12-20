// audiotv.cpp - ver audiotv.h
#include "audiotv.h"

#include <QMetaObject>
#include <QProcess>
#include <QRegularExpression>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
}

#include "emissorrtp.h"

namespace {
const char *kNomeNo = "transmitir_tela";

QString pactl(const QStringList &args)
{
    QProcess p;
    p.start(QStringLiteral("pactl"), args);
    p.waitForFinished(3000);
    return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
}

const pw_stream_events kEventos = [] {
    pw_stream_events e{};
    e.version = PW_VERSION_STREAM_EVENTS;
    e.process = nullptr; // preenchido no construtor de AudioTv::criar
    return e;
}();
} // namespace

AudioTv::AudioTv(QObject *parent)
    : QObject(parent)
{
    pw_init(nullptr, nullptr);
}

AudioTv::~AudioTv()
{
    destruir();
}

bool AudioTv::criar(const QString &descricao, bool tornarPadrao)
{
    destruir();
    m_laco = pw_thread_loop_new("transmitir-audio", nullptr);
    if (!m_laco)
        return false;

    const QByteArray desc = descricao.toUtf8();
    pw_properties *props = pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture", PW_KEY_MEDIA_CLASS, "Audio/Sink",
                                             PW_KEY_NODE_NAME, kNomeNo, PW_KEY_NODE_DESCRIPTION, desc.constData(), PW_KEY_MEDIA_ROLE, "Screen",
                                             "node.latency", "480/48000", "device.icon-name", "video-television", nullptr);

    static pw_stream_events eventos = kEventos;
    eventos.process = &AudioTv::aoProcessar;
    m_ouvinte = new spa_hook{};

    pw_thread_loop_lock(m_laco);
    m_fluxo = pw_stream_new_simple(pw_thread_loop_get_loop(m_laco), "Transmitir Tela", props, &eventos, this);

    uint8_t buffer[1024];
    spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    spa_audio_info_raw info{};
    info.format = SPA_AUDIO_FORMAT_S16_LE;
    info.rate = 48000;
    info.channels = 2;
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
    const spa_pod *params[1] = {spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info)};
    const int r = pw_stream_connect(m_fluxo, PW_DIRECTION_INPUT, PW_ID_ANY,
                                    pw_stream_flags(PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_AUTOCONNECT), params, 1);
    pw_thread_loop_unlock(m_laco);
    if (r < 0 || pw_thread_loop_start(m_laco) < 0) {
        destruir();
        return false;
    }

    if (tornarPadrao) {
        m_padraoAnterior = pactl({QStringLiteral("get-default-sink")});
        // O nó leva um instante para aparecer para o pipewire-pulse.
        QProcess::startDetached(QStringLiteral("sh"), {QStringLiteral("-c"), QStringLiteral("sleep 1; pactl set-default-sink %1").arg(QLatin1String(kNomeNo))});
        m_mudouPadrao = true;
    }
    return true;
}

void AudioTv::aoProcessar(void *dados)
{
    auto *self = static_cast<AudioTv *>(dados);
    pw_buffer *b = pw_stream_dequeue_buffer(self->m_fluxo);
    if (!b)
        return;
    spa_buffer *buf = b->buffer;
    if (buf->datas[0].data && buf->datas[0].chunk) {
        const auto *ini = static_cast<const char *>(buf->datas[0].data) + buf->datas[0].chunk->offset;
        const QByteArray pcm(ini, int(buf->datas[0].chunk->size));
        const qint64 agora = EmissorRtp::agoraUs();
        QMetaObject::invokeMethod(self, [self, pcm, agora] { Q_EMIT self->pcm(pcm, agora); }, Qt::QueuedConnection);
    }
    pw_stream_queue_buffer(self->m_fluxo, b);
}

void AudioTv::restaurarPadrao()
{
    if (!m_mudouPadrao)
        return;
    m_mudouPadrao = false;
    if (!m_padraoAnterior.isEmpty() && m_padraoAnterior != QLatin1String(kNomeNo))
        pactl({QStringLiteral("set-default-sink"), m_padraoAnterior});
}

void AudioTv::destruir()
{
    restaurarPadrao();
    if (m_laco)
        pw_thread_loop_stop(m_laco);
    if (m_fluxo) {
        pw_stream_destroy(m_fluxo);
        m_fluxo = nullptr;
    }
    if (m_laco) {
        pw_thread_loop_destroy(m_laco);
        m_laco = nullptr;
    }
    delete static_cast<spa_hook *>(m_ouvinte);
    m_ouvinte = nullptr;
}

// ------------------------------------------------------------------ Opus
CodificadorOpus::CodificadorOpus()
{
    const AVCodec *c = avcodec_find_encoder_by_name("libopus");
    if (!c)
        c = avcodec_find_encoder(AV_CODEC_ID_OPUS);
    if (!c)
        return;
    m_ctx = avcodec_alloc_context3(c);
    m_ctx->sample_rate = 48000;
    m_ctx->sample_fmt = AV_SAMPLE_FMT_S16;
    av_channel_layout_default(&m_ctx->ch_layout, 2);
    m_ctx->bit_rate = 128000;
    m_ctx->time_base = {1, 48000};
    AVDictionary *op = nullptr;
    av_dict_set(&op, "frame_duration", "10", 0);
    av_dict_set(&op, "application", "lowdelay", 0);
    if (avcodec_open2(m_ctx, c, &op) < 0)
        avcodec_free_context(&m_ctx);
    av_dict_free(&op);
}

CodificadorOpus::~CodificadorOpus()
{
    if (m_ctx)
        avcodec_free_context(&m_ctx);
}

QList<QPair<QByteArray, qint64>> CodificadorOpus::codificar(const QByteArray &pcm, qint64 instanteUs)
{
    QList<QPair<QByteArray, qint64>> saida;
    if (!m_ctx)
        return saida;
    if (m_pendente.isEmpty())
        m_instantePendente = instanteUs;
    m_pendente.append(pcm);
    const int n = m_ctx->frame_size > 0 ? m_ctx->frame_size : 480;
    const int bytes = n * 4;
    while (m_pendente.size() >= bytes) {
        AVFrame *f = av_frame_alloc();
        f->nb_samples = n;
        f->format = AV_SAMPLE_FMT_S16;
        av_channel_layout_copy(&f->ch_layout, &m_ctx->ch_layout);
        f->sample_rate = 48000;
        av_frame_get_buffer(f, 0);
        memcpy(f->data[0], m_pendente.constData(), size_t(bytes));
        m_pendente.remove(0, bytes);
        const qint64 instante = m_instantePendente;
        m_instantePendente += qint64(n) * 1'000'000 / 48000;
        if (avcodec_send_frame(m_ctx, f) >= 0) {
            AVPacket *p = av_packet_alloc();
            while (avcodec_receive_packet(m_ctx, p) >= 0) {
                saida.append({QByteArray(reinterpret_cast<const char *>(p->data), p->size), instante});
                av_packet_unref(p);
            }
            av_packet_free(&p);
        }
        av_frame_free(&f);
    }
    return saida;
}
