// emissorrtp.cpp - ver emissorrtp.h
#include "emissorrtp.h"

#include <QDateTime>
#include <QtEndian>
#include <chrono>
#include <openssl/evp.h>

namespace {
constexpr int kTamMaxPacote = 1500 - 20 - 8;        // IPv4 + UDP em Ethernet/Wi-Fi
constexpr int kCabecalhoRtp = 12;
constexpr int kCabecalhoCast = 7;
constexpr int kCargaMax = kTamMaxPacote - kCabecalhoRtp - kCabecalhoCast - 4; // folga p/ extensão
constexpr qint64 kIntervaloReenvioUs = 15'000;     // não reenviar o mesmo pacote antes disso
constexpr quint64 kSegundosAteEpocaNtp = 2208988800ULL;

void poe16(QByteArray &b, quint16 v) { char t[2]; qToBigEndian(v, t); b.append(t, 2); }
void poe32(QByteArray &b, quint32 v) { char t[4]; qToBigEndian(v, t); b.append(t, 4); }
void poe64(QByteArray &b, quint64 v) { char t[8]; qToBigEndian(v, t); b.append(t, 8); }
quint16 le16(const uchar *p) { return qFromBigEndian<quint16>(p); }
quint32 le32(const uchar *p) { return qFromBigEndian<quint32>(p); }
} // namespace

qint64 EmissorRtp::agoraUs()
{
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

EmissorRtp::EmissorRtp(const QHostAddress &host, quint16 porta, QObject *parent)
    : QObject(parent)
    , m_host(host)
    , m_porta(porta)
{
    m_inicioUs = agoraUs();
    m_sock.bind(QHostAddress(QHostAddress::AnyIPv4), 0);
    // Buffer de envio maior: um quadro-chave 4K pode ter centenas de pacotes.
    m_sock.setSocketOption(QAbstractSocket::SendBufferSizeSocketOption, 4 * 1024 * 1024);
    m_sock.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 1024 * 1024);
    // DSCP AF41 (vídeo interativo): ajuda roteadores com WMM a priorizar.
    m_sock.setSocketOption(QAbstractSocket::TypeOfServiceOption, 0x88);
    connect(&m_sock, &QUdpSocket::readyRead, this, &EmissorRtp::lerRtcp);

    m_ritmo.setTimerType(Qt::PreciseTimer);
    m_ritmo.setInterval(1);
    connect(&m_ritmo, &QTimer::timeout, this, &EmissorRtp::drenar);

    m_relatorio.setInterval(500); // kRtcpReportInterval do openscreen
    connect(&m_relatorio, &QTimer::timeout, this, &EmissorRtp::enviarRelatorios);
    m_relatorio.start();
}

EmissorRtp::~EmissorRtp()
{
    for (Fluxo &f : m_fluxos)
        EVP_CIPHER_CTX_free(static_cast<EVP_CIPHER_CTX *>(f.aes));
}

int EmissorRtp::adicionarFluxo(const FluxoCast &info)
{
    Fluxo f;
    f.info = info;
    f.seq = quint16(QDateTime::currentMSecsSinceEpoch() & 0xFFFF);
    f.aes = EVP_CIPHER_CTX_new();
    m_fluxos.push_back(std::move(f));
    return int(m_fluxos.size()) - 1;
}

void EmissorRtp::setTaxaEnvio(qint64 bps)
{
    m_bytesPorMs = qMax<qint64>(2000, bps / 8 / 1000);
}

quint32 EmissorRtp::rtpDe(const Fluxo &f, qint64 instanteUs) const
{
    return quint32(((instanteUs - m_inicioUs) * f.info.relogio) / 1'000'000);
}

QByteArray EmissorRtp::cifrar(Fluxo &f, quint32 frameId, const QByteArray &dados)
{
    uchar nonce[16] = {};
    qToBigEndian(frameId, nonce + 8);
    for (int i = 0; i < 16; ++i)
        nonce[i] ^= uchar(f.info.mascaraIv[i]);

    auto *ctx = static_cast<EVP_CIPHER_CTX *>(f.aes);
    QByteArray saida(dados.size(), Qt::Uninitialized);
    int n = 0;
    EVP_EncryptInit_ex(ctx, EVP_aes_128_ctr(), nullptr, reinterpret_cast<const uchar *>(f.info.chaveAes.constData()), nonce);
    EVP_EncryptUpdate(ctx, reinterpret_cast<uchar *>(saida.data()), &n, reinterpret_cast<const uchar *>(dados.constData()), int(dados.size()));
    return saida;
}

void EmissorRtp::enviarQuadro(int fluxo, const QByteArray &dados, bool chave, qint64 instanteUs)
{
    if (fluxo < 0 || fluxo >= int(m_fluxos.size()))
        return;
    Fluxo &f = m_fluxos[fluxo];
    const quint32 id = f.proximoId++;
    const quint32 referencia = (chave || id == 0) ? id : id - 1;
    const quint32 rtp = rtpDe(f, instanteUs);
    f.ultimoRtp = rtp;
    f.temRtp = true;

    const QByteArray cifrado = cifrar(f, id, dados);
    const int n = qMax(1, int((cifrado.size() + kCargaMax - 1) / kCargaMax));
    if (n > 0xFFFE)
        return; // quadro absurdamente grande: descarta

    QuadroEnviado &h = f.historico[id & 0xFF];
    h.id = id;
    h.valido = true;
    h.pacotes.clear();
    h.pacotes.reserve(n);
    h.ultimoEnvioUs.assign(n, agoraUs());

    for (int p = 0; p < n; ++p) {
        const bool ultimo = p == n - 1;
        QByteArray pk;
        pk.reserve(kTamMaxPacote);
        // Cabeçalho RTP
        pk.append(char(0x80));
        pk.append(char((ultimo ? 0x80 : 0) | (f.info.tipoPayload & 0x7F)));
        poe16(pk, f.seq++);
        poe32(pk, rtp);
        poe32(pk, f.info.ssrc);
        // Cabeçalho Cast
        pk.append(char((chave ? 0x80 : 0) | 0x40)); // quadro-chave | tem frame de referência
        pk.append(char(id & 0xFF));
        poe16(pk, quint16(p));
        poe16(pk, quint16(n - 1));
        pk.append(char(referencia & 0xFF));
        pk.append(cifrado.mid(p * kCargaMax, kCargaMax));
        h.pacotes.push_back(pk);
        enfileirar(pk);
        f.pacotesEnviados++;
        f.octetosEnviados += quint32(pk.size());
    }
    m_est.quadros++;
    f.dQuadros++;
    f.dChaves += chave ? 1 : 0;
    f.dBytes += quint64(dados.size());
    f.dMaiorQuadro = qMax<quint64>(f.dMaiorQuadro, quint64(dados.size()));
}

void EmissorRtp::enfileirar(const QByteArray &pacote)
{
    m_fila.push_back(pacote);
    if (!m_ritmo.isActive()) {
        m_ultimoDreno = agoraUs();
        m_credito = m_bytesPorMs * 2; // começa com uma pequena rajada
        drenar();
        if (!m_fila.empty())
            m_ritmo.start();
    }
}

void EmissorRtp::drenar()
{
    const qint64 agora = agoraUs();
    m_credito = qMin(m_credito + (agora - m_ultimoDreno) * m_bytesPorMs / 1000, m_bytesPorMs * 4);
    m_ultimoDreno = agora;
    while (!m_fila.empty() && m_credito > 0) {
        const QByteArray &pk = m_fila.front();
        m_sock.writeDatagram(pk, m_host, m_porta);
        m_credito -= pk.size();
        m_est.pacotes++;
        m_fila.pop_front();
    }
    if (m_fila.empty())
        m_ritmo.stop();
}

void EmissorRtp::lerRtcp()
{
    while (m_sock.hasPendingDatagrams()) {
        QByteArray d;
        d.resize(int(m_sock.pendingDatagramSize()));
        QHostAddress de;
        m_sock.readDatagram(d.data(), d.size(), &de);
        tratarRtcp(d);
    }
}

void EmissorRtp::tratarRtcp(const QByteArray &d)
{
    const auto *b = reinterpret_cast<const uchar *>(d.constData());
    int i = 0;
    while (i + 4 <= d.size()) {
        if ((b[i] >> 6) != 2)
            return;
        const int sub = b[i] & 0x1F;
        const int tipo = b[i + 1];
        const int tam = (le16(b + i + 2) + 1) * 4;
        if (i + tam > d.size())
            return;
        const uchar *c = b + i + 4;
        const int ct = tam - 4;
        m_rtcpTipos[tipo * 100 + sub]++;

        if (tipo == 206 && ct >= 8) {
            const quint32 ssrcMidia = le32(c + 4);
            for (int fi = 0; fi < int(m_fluxos.size()); ++fi) {
                Fluxo &f = m_fluxos[fi];
                if (f.info.ssrc != ssrcMidia)
                    continue;
                if (sub == 1) { // PLI
                    m_est.pedidosChave++;
                    f.dPli++;
                    Q_EMIT pedidoQuadroChave(fi);
                } else if (sub == 15 && ct >= 16 && le32(c + 8) == 0x43415354 /* CAST */) {
                    m_est.confirmacoes++;
                    m_est.atrasoReceptorMs = le16(c + 14);
                    const int perdas = c[13];
                    f.dRetornos++;
                    f.ultimoCheckpoint = c[12];
                    for (int k = 0; k < perdas && 16 + 4 * k + 4 <= ct; ++k)
                        (le16(c + 16 + 4 * k + 1) == 0xFFFF ? f.dPerdasQuadro : f.dPerdasPacote)++;
                    const qint64 agora = agoraUs();
                    for (int k = 0; k < perdas && 16 + 4 * k + 4 <= ct; ++k) {
                        const uchar *l = c + 16 + 4 * k;
                        QuadroEnviado &h = f.historico[l[0]];
                        if (!h.valido)
                            continue;
                        const quint16 pid = le16(l + 1);
                        const quint8 bits = l[3];
                        auto reenviar = [&](int p) {
                            if (p < 0 || p >= int(h.pacotes.size()))
                                return;
                            if (agora - h.ultimoEnvioUs[p] < kIntervaloReenvioUs)
                                return;
                            h.ultimoEnvioUs[p] = agora;
                            m_sock.writeDatagram(h.pacotes[p], m_host, m_porta); // reenvio fura a fila
                            m_est.reenvios++;
                        };
                        if (pid == 0xFFFF) {
                            for (int p = 0; p < int(h.pacotes.size()); ++p)
                                reenviar(p);
                        } else {
                            reenviar(pid);
                            for (int bit = 0; bit < 8; ++bit)
                                if (bits & (1 << bit))
                                    reenviar(pid + 1 + bit);
                        }
                    }
                }
            }
        }
        i += tam;
    }
}

void EmissorRtp::enviarRelatorios()
{
    // Sender Report: liga o carimbo RTP ao relógio de parede (NTP) para o receptor
    // sincronizar áudio e vídeo e calcular o atraso de reprodução.
    const qint64 agora = agoraUs();
    const qint64 parede = QDateTime::currentMSecsSinceEpoch() * 1000;
    const quint64 seg = quint64(parede / 1'000'000) + kSegundosAteEpocaNtp;
    const quint64 frac = (quint64(parede % 1'000'000) << 32) / 1'000'000;
    const quint64 ntp = (seg << 32) | frac;
    for (Fluxo &f : m_fluxos) {
        if (!f.temRtp)
            continue;
        QByteArray sr;
        sr.append(char(0x80));
        sr.append(char(200));
        poe16(sr, 6);
        poe32(sr, f.info.ssrc);
        poe64(sr, ntp);
        poe32(sr, rtpDe(f, agora));
        poe32(sr, f.pacotesEnviados);
        poe32(sr, f.octetosEnviados);
        m_sock.writeDatagram(sr, m_host, m_porta);
    }
}

QString EmissorRtp::diagnostico()
{
    QStringList partes;
    for (Fluxo &f : m_fluxos) {
        partes << QStringLiteral("[%1 pt%2] enviados %3 (chave %4, %5 KB, maior %6 KB, último id %7) | TV: retornos %8, confirmou até %9, perdas quadro-inteiro %10 pacote %11, PLI %12")
                      .arg(f.info.relogio == 90000 ? QStringLiteral("vídeo") : QStringLiteral("som"))
                      .arg(f.info.tipoPayload)
                      .arg(f.dQuadros).arg(f.dChaves).arg(f.dBytes / 1024).arg(f.dMaiorQuadro / 1024)
                      .arg(f.proximoId ? int((f.proximoId - 1) & 0xFF) : -1)
                      .arg(f.dRetornos).arg(f.ultimoCheckpoint).arg(f.dPerdasQuadro).arg(f.dPerdasPacote).arg(f.dPli);
        f.dQuadros = f.dChaves = f.dBytes = f.dMaiorQuadro = f.dRetornos = f.dPerdasQuadro = f.dPerdasPacote = f.dPli = 0;
    }
    QStringList tipos;
    for (auto it = m_rtcpTipos.cbegin(); it != m_rtcpTipos.cend(); ++it)
        tipos << QStringLiteral("%1/%2:%3").arg(it.key() / 100).arg(it.key() % 100).arg(it.value());
    m_rtcpTipos.clear();
    return partes.join(QStringLiteral(" || ")) + QStringLiteral(" || RTCP recebido ") + tipos.join(QLatin1Char(' '));
}
