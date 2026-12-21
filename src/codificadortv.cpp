// codificadortv.cpp - ver codificadortv.h
#include "codificadortv.h"
#include "emissorrtp.h"
#include "registro.h"

#include <KPipeWire/PipeWireSourceStream>
#include <QImage>
#include <chrono>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

namespace {
AVFrame *quadroPreto(const QSize &t)
{
    AVFrame *f = av_frame_alloc();
    f->format = AV_PIX_FMT_YUV420P;
    f->width = t.width();
    f->height = t.height();
    if (av_frame_get_buffer(f, 0) < 0) {
        av_frame_free(&f);
        return nullptr;
    }
    const ptrdiff_t passos[4] = {f->linesize[0], f->linesize[1], f->linesize[2], 0};
    av_image_fill_black(f->data, passos, AV_PIX_FMT_YUV420P, AVCOL_RANGE_MPEG, f->width, f->height);
    return f;
}

AVPixelFormat formato(spa_video_format f)
{
    switch (f) {
    case SPA_VIDEO_FORMAT_BGRx:
    case SPA_VIDEO_FORMAT_BGRA:
        return AV_PIX_FMT_BGR0;
    case SPA_VIDEO_FORMAT_RGBx:
    case SPA_VIDEO_FORMAT_RGBA:
        return AV_PIX_FMT_RGB0;
    case SPA_VIDEO_FORMAT_RGB:
        return AV_PIX_FMT_RGB24;
    case SPA_VIDEO_FORMAT_BGR:
        return AV_PIX_FMT_BGR24;
    default:
        return AV_PIX_FMT_NONE;
    }
}
} // namespace

CodificadorTv::CodificadorTv(QObject *parent)
    : QObject(parent)
{
}

CodificadorTv::~CodificadorTv()
{
    parar();
}

void CodificadorTv::iniciar(uint no, const QSize &saida, int fps, int bitrate)
{
    parar();
    m_saida = saida;
    m_fim = false;
    m_chave = false;
    m_ultimo = quadroPreto(saida); // a TV recebe vídeo desde já, mesmo antes da primeira imagem
    if (!m_ultimo) {
        Q_EMIT erro(QStringLiteral("av_frame_get_buffer"));
        return;
    }
    m_fluxo = std::make_unique<PipeWireSourceStream>();
    m_fluxo->setAllowDmaBuf(false);
    m_fluxo->setUsageHint(PipeWireSourceStream::UsageHint::EncodeSoftware);
    m_fluxo->setMaxFramerate({quint32(fps), 1});
    connect(m_fluxo.get(), &PipeWireSourceStream::frameReceived, this, &CodificadorTv::receber);
    if (!m_fluxo->createStream(no, 0)) {
        Q_EMIT erro(m_fluxo->error());
        return;
    }
    m_fluxo->setActive(true);
    m_thread = std::thread([this, fps, bitrate] { trabalhar(fps, bitrate); });
}

void CodificadorTv::parar()
{
    if (m_thread.joinable()) {
        {
            std::lock_guard l(m_trava);
            m_fim = true;
        }
        m_acorda.notify_all();
        m_thread.join();
    }
    if (m_fluxo) {
        m_fluxo->disconnect(this);
        m_fluxo->setActive(false);
        m_fluxo.reset();
    }
    av_frame_free(&m_ultimo);
    sws_freeContext(m_sws);
    m_sws = nullptr;
}

void CodificadorTv::receber(const PipeWireFrame &f)
{
    if (!f.dataFrame || !f.dataFrame->data) // só o cursor mudou, ou veio sem imagem
        return;
    const AVPixelFormat fmt = formato(f.dataFrame->format);
    if (fmt == AV_PIX_FMT_NONE) {
        static bool avisado = false;
        if (!avisado)
            Registro::escrever(QStringLiteral("codificador TV: formato de imagem %1 não tratado").arg(int(f.dataFrame->format)));
        avisado = true;
        return;
    }
    const QSize ent = f.dataFrame->size;
    QSize d = ent.scaled(m_saida, Qt::KeepAspectRatio);
    d = QSize(qMax(2, d.width() & ~1), qMax(2, d.height() & ~1));
    m_sws = sws_getCachedContext(m_sws, ent.width(), ent.height(), fmt, d.width(), d.height(), AV_PIX_FMT_YUV420P,
                                 ent == d ? SWS_POINT : SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!m_sws)
        return;
    const int *bt709 = sws_getCoefficients(SWS_CS_ITU709);
    sws_setColorspaceDetails(m_sws, bt709, 1, bt709, 0, 0, 1 << 16, 1 << 16);
    AVFrame *novo = quadroPreto(m_saida);
    if (!novo)
        return;
    const int x = ((m_saida.width() - d.width()) / 2) & ~1;
    const int y = ((m_saida.height() - d.height()) / 2) & ~1;
    const uint8_t *orig[4] = {static_cast<const uint8_t *>(f.dataFrame->data), nullptr, nullptr, nullptr};
    const int passoOrig[4] = {f.dataFrame->stride, 0, 0, 0};
    uint8_t *dest[4] = {novo->data[0] + y * novo->linesize[0] + x, novo->data[1] + y / 2 * novo->linesize[1] + x / 2,
                        novo->data[2] + y / 2 * novo->linesize[2] + x / 2, nullptr};
    sws_scale(m_sws, orig, passoOrig, 0, ent.height(), dest, novo->linesize);
    {
        std::lock_guard l(m_trava);
        std::swap(novo, m_ultimo);
    }
    av_frame_free(&novo);
}

void CodificadorTv::trabalhar(int fps, int bitrate)
{
    const AVCodec *c = avcodec_find_encoder_by_name("libx264");
    AVCodecContext *cc = c ? avcodec_alloc_context3(c) : nullptr;
    if (!cc) {
        Q_EMIT erro(QStringLiteral("libx264?"));
        return;
    }
    cc->width = m_saida.width();
    cc->height = m_saida.height();
    cc->pix_fmt = AV_PIX_FMT_YUV420P;
    cc->time_base = {1, fps};
    cc->framerate = {fps, 1};
    cc->gop_size = fps; // um quadro-chave por segundo
    cc->max_b_frames = 0;
    cc->refs = 1;
    cc->thread_count = 1;
    cc->rc_max_rate = bitrate;
    cc->rc_buffer_size = bitrate / 8; // limita a rajada do quadro-chave no Wi-Fi
    cc->color_range = AVCOL_RANGE_MPEG;
    cc->colorspace = AVCOL_SPC_BT709;
    cc->color_primaries = AVCOL_PRI_BT709;
    cc->color_trc = AVCOL_TRC_BT709;
    av_opt_set(cc->priv_data, "preset", "ultrafast", 0);
    av_opt_set(cc->priv_data, "tune", "zerolatency", 0);
    av_opt_set(cc->priv_data, "profile", "baseline", 0);
    av_opt_set(cc->priv_data, "crf", "21", 0);
    av_opt_set(cc->priv_data, "forced-idr", "1", 0);
    // Uma fatia por quadro: as TVs anunciam não aceitar várias.
    av_opt_set(cc->priv_data, "x264-params", "aud=1:repeat-headers=1:sliced-threads=0:slices=1:scenecut=0", 0);
    if (avcodec_open2(cc, c, nullptr) < 0) {
        avcodec_free_context(&cc);
        Q_EMIT erro(QStringLiteral("avcodec_open2 (libx264)"));
        return;
    }
    Registro::escrever(QStringLiteral("codificador TV: libx264 %1x%2, %3 qps, até %4 kbit/s").arg(cc->width).arg(cc->height).arg(fps).arg(bitrate / 1000));

    using Relogio = std::chrono::steady_clock;
    const auto passo = std::chrono::nanoseconds(1'000'000'000 / fps);
    auto proximo = Relogio::now();
    AVPacket *p = av_packet_alloc();
    for (int64_t n = 0;; ++n) {
        AVFrame *f = nullptr;
        {
            std::unique_lock l(m_trava);
            if (m_acorda.wait_until(l, proximo, [this] { return m_fim; }))
                break;
            f = av_frame_clone(m_ultimo);
        }
        const qint64 instante = EmissorRtp::agoraUs() - std::chrono::duration_cast<std::chrono::microseconds>(Relogio::now() - proximo).count();
        proximo += passo;
        if (proximo < Relogio::now()) // o computador engasgou: não tenta recuperar o atraso
            proximo = Relogio::now() + passo;
        if (!f)
            continue;
        f->pts = n;
        f->pict_type = m_chave.exchange(false) ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
        if (avcodec_send_frame(cc, f) >= 0)
            while (avcodec_receive_packet(cc, p) >= 0) {
                // O receptor vive na thread principal: o Qt enfileira o sinal.
                Q_EMIT quadro(QByteArray(reinterpret_cast<const char *>(p->data), p->size), p->flags & AV_PKT_FLAG_KEY, instante);
                av_packet_unref(p);
            }
        av_frame_free(&f);
    }
    av_packet_free(&p);
    avcodec_free_context(&cc);
}
