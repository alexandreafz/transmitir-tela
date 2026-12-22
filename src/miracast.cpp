// miracast.cpp - ver miracast.h
#include "miracast.h"
#include "registro.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDateTime>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QSettings>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QtEndian>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
}

#include "emissorrtp.h"
#include "traducao.h"

using Configuracao = QMap<QString, QVariantMap>;
Q_DECLARE_METATYPE(Configuracao)

namespace {
const QString kNm = QStringLiteral("org.freedesktop.NetworkManager");
const QString kNmCaminho = QStringLiteral("/org/freedesktop/NetworkManager");
const QString kP2p = QStringLiteral("org.freedesktop.NetworkManager.Device.WifiP2P");
const QString kPar = QStringLiteral("org.freedesktop.NetworkManager.WifiP2PPeer");
const QString kAtiva = QStringLiteral("org.freedesktop.NetworkManager.Connection.Active");
const QString kWpa = QStringLiteral("fi.w1.wpa_supplicant1");
const QString kWpaP2p = QStringLiteral("fi.w1.wpa_supplicant1.Interface.P2PDevice");
// Quem cria a rede direta, por TV. Padrão: a TV. A Samsung DU7700 sai aos 30 s exatos quando
// é o computador que cria; se a TV não aceitar criar, a tentativa seguinte inverte.
QHash<QString, bool> s_computadorCria;
// TVs em que a TV criar a rede já deu certo: com elas não se volta mais para o computador
// criar (era assim que uma falha por outro motivo, como o Wi-Fi em 5 GHz ou a TV ainda
// ocupada, acabava numa sessão que a Samsung derruba aos 30 s).
// Fica gravado nas configurações: reabrir o programa não pode esquecer isso.
QSettings configuracoes()
{
    return QSettings(QStringLiteral("transmitir-tela"), QStringLiteral("transmitir-tela"));
}
bool tvCriaFunciona(const QString &mac)
{
    return configuracoes().value(QStringLiteral("miracast/tvCriaFunciona")).toStringList().contains(mac.toLower());
}
void anotarTvCriaFunciona(const QString &mac)
{
    QSettings s = configuracoes();
    QStringList l = s.value(QStringLiteral("miracast/tvCriaFunciona")).toStringList();
    if (!l.contains(mac.toLower())) {
        l << mac.toLower();
        s.setValue(QStringLiteral("miracast/tvCriaFunciona"), l);
    }
}
constexpr uint kTipoWifiP2p = 30; // NM_DEVICE_TYPE_WIFI_P2P

QVariant propriedade(const QString &caminho, const QString &interface, const QString &nome, const QString &servico = kNm)
{
    QDBusInterface p(servico, caminho, QStringLiteral("org.freedesktop.DBus.Properties"), QDBusConnection::systemBus());
    QDBusReply<QDBusVariant> r = p.call(QStringLiteral("Get"), interface, nome);
    return r.isValid() ? r.value().variant() : QVariant();
}

QVariantMap todasPropriedades(const QString &caminho, const QString &interface)
{
    QDBusInterface p(kNm, caminho, QStringLiteral("org.freedesktop.DBus.Properties"), QDBusConnection::systemBus());
    QDBusReply<QVariantMap> r = p.call(QStringLiteral("GetAll"), interface);
    return r.isValid() ? r.value() : QVariantMap();
}

QList<QDBusObjectPath> listaCaminhos(const QVariant &v)
{
    QList<QDBusObjectPath> lista;
    if (v.canConvert<QDBusArgument>()) {
        const QDBusArgument arg = v.value<QDBusArgument>();
        arg >> lista;
    } else {
        lista = v.value<QList<QDBusObjectPath>>();
    }
    return lista;
}

/** WFD IEs: sequência de subelementos (id 1 byte, tamanho 2 bytes, dados). O
 *  subelemento 0 (Device Information) diz o tipo: 0 fonte, 1 sink primário,
 *  2 sink secundário, 3 os dois. */
bool ehReceptor(const QByteArray &ies)
{
    int i = 0;
    while (i + 3 <= ies.size()) {
        const int id = quint8(ies[i]);
        const int tam = qFromBigEndian<quint16>(ies.constData() + i + 1);
        if (i + 3 + tam > ies.size())
            break;
        if (id == 0 && tam >= 2) {
            const quint16 info = qFromBigEndian<quint16>(ies.constData() + i + 3);
            return (info & 0x3) != 0;
        }
        i += 3 + tam;
    }
    return false;
}

// Tabela CEA do Wi-Fi Display (wfd-video-codec.c do gnome-network-displays).
struct Res {
    int w, h, fps;
};
constexpr Res kCea[] = {{640, 480, 60},   {720, 480, 60},   {720, 480, 60},   {720, 576, 50},   {720, 576, 50},
                        {1280, 720, 30},  {1280, 720, 60},  {1920, 1080, 30}, {1920, 1080, 60}, {1920, 1080, 60},
                        {1280, 720, 25},  {1280, 720, 50},  {1920, 1080, 25}, {1920, 1080, 50}, {1920, 1080, 50},
                        {1280, 720, 24},  {1920, 1080, 24}};
} // namespace

// ============================================================== descoberta
DescobertaMiracast::DescobertaMiracast(QObject *parent)
    : QObject(parent)
{
    qDBusRegisterMetaType<Configuracao>();
    m_varredura.setInterval(3000);
    connect(&m_varredura, &QTimer::timeout, this, &DescobertaMiracast::varrer);
    m_renovarBusca.setSingleShot(true);
    connect(&m_renovarBusca, &QTimer::timeout, this, [this] { m_varredura.stop(); });
}

void DescobertaMiracast::iniciar()
{
    QDBusInterface nm(kNm, kNmCaminho, kNm, QDBusConnection::systemBus());
    QDBusReply<QList<QDBusObjectPath>> r = nm.call(QStringLiteral("GetDevices"));
    if (!r.isValid())
        return;
    for (const QDBusObjectPath &d : r.value()) {
        if (propriedade(d.path(), QStringLiteral("org.freedesktop.NetworkManager.Device"), QStringLiteral("DeviceType")).toUInt() == kTipoWifiP2p) {
            m_dispositivo = d.path();
            break;
        }
    }
    if (!m_dispositivo.isEmpty())
        buscar();
}

void DescobertaMiracast::buscar()
{
    if (m_dispositivo.isEmpty())
        return;
    // A busca Wi-Fi Direct atrapalha um pouco o Wi-Fi normal: só por 60 s de cada vez.
    QDBusInterface dev(kNm, m_dispositivo, kP2p, QDBusConnection::systemBus());
    dev.asyncCall(QStringLiteral("StartFind"), QVariantMap{{QStringLiteral("timeout"), 60}});
    m_varredura.start();
    m_renovarBusca.start(65000);
    varrer();
}

void DescobertaMiracast::varrer()
{
    const auto pares = listaCaminhos(propriedade(m_dispositivo, kP2p, QStringLiteral("Peers")));
    QStringList vistos;
    for (const QDBusObjectPath &p : pares) {
        const QVariantMap pr = todasPropriedades(p.path(), kPar);
        const QByteArray ies = pr.value(QStringLiteral("WfdIEs")).toByteArray();
        if (ies.isEmpty() || !ehReceptor(ies))
            continue;
        Aparelho a;
        a.tipo = Aparelho::Tipo::Miracast;
        a.id = pr.value(QStringLiteral("HwAddress")).toString();
        a.nome = pr.value(QStringLiteral("Name")).toString();
        if (a.nome.isEmpty())
            a.nome = a.id;
        a.modelo = (pr.value(QStringLiteral("Manufacturer")).toString() + QLatin1Char(' ') + pr.value(QStringLiteral("Model")).toString()).trimmed();
        a.host = p.path();
        a.porta = 7236;
        vistos << a.id;
        Q_EMIT encontrado(a);
    }
    // Só esquece os pares que o NetworkManager também esqueceu.
    for (const QString &id : std::as_const(m_conhecidos))
        if (!vistos.contains(id))
            Q_EMIT perdido(id);
    m_conhecidos = vistos;
}

// ============================================================== enlace P2P
ConexaoMiracast::ConexaoMiracast(QObject *parent)
    : QObject(parent)
{
    qDBusRegisterMetaType<Configuracao>();
    m_prazo.setSingleShot(true);
    connect(&m_prazo, &QTimer::timeout, this, [this] {
        if (!m_conectada) {
            desconectar();
            inverterQuemCria("prazo esgotado");
            Q_EMIT falhou(frequenciaWifi() > 4000
                              ? T("A TV não entrou na conexão direta. O Wi-Fi deste computador está em 5 GHz: mude para a rede de 2,4 GHz e tente de novo.")
                              : T("A TV não aceitou a conexão Wi-Fi Direct a tempo (confirme na TV, se ela pedir)."));
        }
    });
    m_procura.setInterval(1000);
    connect(&m_procura, &QTimer::timeout, this, &ConexaoMiracast::procurarPar);
    // Etapas do NetworkManager (40 preparando, 50 configurando, 70 IP, 80 checando, 100 ativo).
    m_acompanhar.setInterval(500);
    connect(&m_acompanhar, &QTimer::timeout, this, [this] {
        const uint e = propriedade(m_dispositivo, QStringLiteral("org.freedesktop.NetworkManager.Device"), QStringLiteral("State")).toUInt();
        if (e != m_estadoDispositivo) {
            m_estadoDispositivo = e;
            Registro::escrever(QStringLiteral("Miracast: placa Wi-Fi Direct no estado %1").arg(e));
            // Configurando: o NetworkManager acabou de pedir a rede (sempre com o computador como
            // dono, go_intent 7, sem opção de mudar). Refaz o pedido com a TV como dona.
            if (e == 50 && !m_pediuRede && !s_computadorCria.value(m_mac)) {
                m_pediuRede = true;
                QTimer::singleShot(300, this, &ConexaoMiracast::pedirRedeDaTv);
            }
        }
    });
}

ConexaoMiracast::~ConexaoMiracast()
{
    desconectar();
}

void ConexaoMiracast::conectar(const QString &mac)
{
    // Achar o dispositivo wifi-p2p (o par pertence a ele).
    QString dispositivo;
    {
        QDBusInterface nm(kNm, kNmCaminho, kNm, QDBusConnection::systemBus());
        QDBusReply<QList<QDBusObjectPath>> r = nm.call(QStringLiteral("GetDevices"));
        for (const QDBusObjectPath &d : r.value())
            if (propriedade(d.path(), QStringLiteral("org.freedesktop.NetworkManager.Device"), QStringLiteral("DeviceType")).toUInt() == kTipoWifiP2p)
                dispositivo = d.path();
    }
    if (dispositivo.isEmpty()) {
        Q_EMIT falhou(T("Este computador não tem Wi-Fi Direct disponível no NetworkManager."));
        return;
    }
    m_dispositivo = dispositivo;
    m_mac = mac;
    m_tentativasPar = 0;
    procurarPar();
}

int ConexaoMiracast::frequenciaWifi()
{
    QDBusInterface nm(kNm, kNmCaminho, kNm, QDBusConnection::systemBus());
    QDBusReply<QList<QDBusObjectPath>> r = nm.call(QStringLiteral("GetDevices"));
    for (const QDBusObjectPath &d : r.value()) {
        if (propriedade(d.path(), QStringLiteral("org.freedesktop.NetworkManager.Device"), QStringLiteral("DeviceType")).toUInt() != 2) // Wi-Fi
            continue;
        const auto ap = propriedade(d.path(), QStringLiteral("org.freedesktop.NetworkManager.Device.Wireless"), QStringLiteral("ActiveAccessPoint")).value<QDBusObjectPath>();
        if (ap.path().size() > 1)
            return propriedade(ap.path(), QStringLiteral("org.freedesktop.NetworkManager.AccessPoint"), QStringLiteral("Frequency")).toInt();
    }
    return 0;
}

void ConexaoMiracast::procurarPar()
{
    for (const QDBusObjectPath &p : listaCaminhos(propriedade(m_dispositivo, kP2p, QStringLiteral("Peers"))))
        if (propriedade(p.path(), kPar, QStringLiteral("HwAddress")).toString().compare(m_mac, Qt::CaseInsensitive) == 0) {
            m_procura.stop();
            ativar(p.path());
            return;
        }
    if (m_tentativasPar++ == 0) {
        Registro::escrever(QStringLiteral("Miracast: a TV saiu da lista do Wi-Fi Direct; procurando de novo"));
        QDBusInterface dev(kNm, m_dispositivo, kP2p, QDBusConnection::systemBus());
        dev.asyncCall(QStringLiteral("StartFind"), QVariantMap{{QStringLiteral("timeout"), 30}});
        m_procura.start();
    } else if (m_tentativasPar > 30) {
        m_procura.stop();
        Q_EMIT falhou(T("A TV não apareceu no Wi-Fi Direct. Abra o espelhamento de tela na TV e tente de novo."));
    }
}

void ConexaoMiracast::ativar(const QString &par)
{
    const QString mac = m_mac;
    const QString dispositivo = m_dispositivo;

    // WFD IEs de fonte com o RTSP na porta 7236 (os mesmos do gnome-network-displays).
    const QByteArray ies("\x00\x00\x06\x00\x90\x1c\x44\x00\xc8", 9);
    Configuracao cfg;
    cfg[QStringLiteral("connection")] = QVariantMap{
        {QStringLiteral("type"), QStringLiteral("wifi-p2p")},
        {QStringLiteral("id"), QStringLiteral("Transmitir Tela (Miracast)")},
        {QStringLiteral("autoconnect"), false},
        {QStringLiteral("permissions"), QStringList{QStringLiteral("user:%1:").arg(qEnvironmentVariable("USER"))}},
    };
    cfg[QStringLiteral("wifi-p2p")] = QVariantMap{
        {QStringLiteral("peer"), mac},
        {QStringLiteral("wfd-ies"), ies},
    };
    cfg[QStringLiteral("ipv4")] = QVariantMap{
        {QStringLiteral("method"), QStringLiteral("auto")},
        {QStringLiteral("never-default"), true},
    };
    cfg[QStringLiteral("ipv6")] = QVariantMap{
        {QStringLiteral("method"), QStringLiteral("auto")},
        {QStringLiteral("never-default"), true},
        {QStringLiteral("may-fail"), true},
    };
    const QVariantMap opcoes{{QStringLiteral("bind-activation"), QStringLiteral("dbus-client")},
                             {QStringLiteral("persist"), QStringLiteral("volatile")}};

    QDBusInterface nm(kNm, kNmCaminho, kNm, QDBusConnection::systemBus());
    QDBusPendingCall chamada = nm.asyncCall(QStringLiteral("AddAndActivateConnection2"), QVariant::fromValue(cfg),
                                            QVariant::fromValue(QDBusObjectPath(dispositivo)), QVariant::fromValue(QDBusObjectPath(par)), opcoes);
    auto *w = new QDBusPendingCallWatcher(chamada, this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QDBusObjectPath, QDBusObjectPath, QVariantMap> r = *w;
        if (r.isError()) {
            Q_EMIT falhou(T("O NetworkManager recusou a conexão Wi-Fi Direct: %1").arg(r.error().message()));
            return;
        }
        m_ativa = r.argumentAt<1>().path();
        QDBusConnection::systemBus().connect(kNm, m_ativa, kAtiva, QStringLiteral("StateChanged"), this, SLOT(aoEstadoDbus(uint, uint)));
        const uint estado = propriedade(m_ativa, kAtiva, QStringLiteral("State")).toUInt();
        aoEstado(estado, 0);
    });
    m_prazo.start(45000);
    m_estadoDispositivo = 0;
    m_pediuRede = false;
    m_tvCria = false;
    m_acompanhar.start();
}

void ConexaoMiracast::pedirRedeDaTv()
{
    if (m_ativa.isEmpty() || m_conectada)
        return;
    const QString fim = QStringLiteral("/Peers/") + QString(m_mac).remove(QLatin1Char(':')).toLower();
    QString interface, par;
    for (const QDBusObjectPath &i : listaCaminhos(propriedade(QStringLiteral("/fi/w1/wpa_supplicant1"), kWpa, QStringLiteral("Interfaces"), kWpa)))
        for (const QDBusObjectPath &p : listaCaminhos(propriedade(i.path(), kWpaP2p, QStringLiteral("Peers"), kWpa)))
            if (p.path().endsWith(fim)) {
                interface = i.path();
                par = p.path();
            }
    if (par.isEmpty()) {
        Registro::escrever(QStringLiteral("Miracast: sem acesso ao wpa_supplicant (grupo netdev?); o computador cria a rede"));
        return;
    }
    QDBusInterface wpa(kWpa, interface, kWpaP2p, QDBusConnection::systemBus());
    wpa.call(QStringLiteral("Cancel")); // erro aqui só quer dizer que não havia pedido em andamento
    const QDBusMessage r = wpa.call(QStringLiteral("Connect"), QVariantMap{
        {QStringLiteral("peer"), QVariant::fromValue(QDBusObjectPath(par))},
        {QStringLiteral("wps_method"), QStringLiteral("pbc")},
        {QStringLiteral("go_intent"), 0},
        {QStringLiteral("join"), false},
        {QStringLiteral("persistent"), false},
    });
    m_tvCria = r.type() != QDBusMessage::ErrorMessage;
    Registro::escrever(m_tvCria ? QStringLiteral("Miracast: pedido para a TV criar a rede")
                                : QStringLiteral("Miracast: pedido para a TV criar a rede recusado: %1").arg(r.errorMessage()));
}

void ConexaoMiracast::inverterQuemCria(const char *motivo)
{
    const bool computador = s_computadorCria.value(m_mac);
    if (tvCriaFunciona(m_mac)) {
        s_computadorCria[m_mac] = false; // já funcionou com a TV criando: insiste nisso
    } else if (!computador && frequenciaWifi() > 4000) {
        // Em 5 GHz a TV não entra em rede nenhuma; trocar quem cria não ajuda e só
        // deixaria a próxima tentativa (já em 2,4 GHz) no modo que cai aos 30 s.
    } else {
        s_computadorCria[m_mac] = !computador;
    }
    Registro::escrever(QStringLiteral("Miracast: %1; próxima tentativa: %2 cria a rede")
                           .arg(QLatin1String(motivo), s_computadorCria.value(m_mac) ? QStringLiteral("o computador") : QStringLiteral("a TV")));
}

void ConexaoMiracast::aoEstado(uint estado, uint motivo)
{
    Registro::escrever(QStringLiteral("Miracast: Wi-Fi Direct estado %1 motivo %2").arg(estado).arg(motivo));
    // NM_ACTIVE_CONNECTION_STATE: 1 ativando, 2 ativa, 3 desativando, 4 desativada
    if (estado == 2 && !m_conectada) {
        m_conectada = true;
        m_prazo.stop();
        if (m_tvCria)
            anotarTvCriaFunciona(m_mac);
        Registro::escrever(QStringLiteral("Miracast: rede direta criada pel%1").arg(m_tvCria ? QStringLiteral("a TV") : QStringLiteral("o computador")));
        Q_EMIT conectada();
    } else if (estado >= 3) {
        const bool estava = m_conectada;
        m_conectada = false;
        m_ativa.clear();
        m_prazo.stop();
        if (!estava || s_computadorCria.value(m_mac))
            inverterQuemCria(estava ? "a TV saiu da rede criada pelo computador" : "a rede direta não se completou");
        if (estava)
            Q_EMIT caiu();
        else
            Q_EMIT falhou(T("A conexão Wi-Fi Direct com a TV não se completou."));
    }
}

void ConexaoMiracast::desconectar()
{
    m_procura.stop();
    m_acompanhar.stop();
    m_prazo.stop();
    if (m_ativa.isEmpty())
        return;
    QDBusConnection::systemBus().disconnect(kNm, m_ativa, kAtiva, QStringLiteral("StateChanged"), this, SLOT(aoEstadoDbus(uint, uint)));
    QDBusInterface nm(kNm, kNmCaminho, kNm, QDBusConnection::systemBus());
    nm.asyncCall(QStringLiteral("DeactivateConnection"), QVariant::fromValue(QDBusObjectPath(m_ativa)));
    m_ativa.clear();
    m_conectada = false;
}

// ============================================================== MPEG-TS/RTP
EmissorTs::EmissorTs(const QHostAddress &destino, quint16 porta, const QSize &tamanho, bool aac, QObject *parent)
    : QObject(parent)
    , m_destino(destino)
    , m_porta(porta)
{
    m_inicioUs = EmissorRtp::agoraUs();
    m_seq = quint16(QRandomGenerator::global()->generate());
    m_ssrc = QRandomGenerator::global()->generate();
    // As portas anunciadas à TV no SETUP (server_port).
    if (!m_sock.bind(QHostAddress(QHostAddress::AnyIPv4), 19000))
        m_sock.bind(QHostAddress(QHostAddress::AnyIPv4), 0);
    m_portaRtcpTv = quint16(porta + 1);
    if (!m_rtcp.bind(QHostAddress(QHostAddress::AnyIPv4), 19001))
        Registro::escrever(QStringLiteral("Miracast: porta 19001 ocupada, sem relatórios da TV"));
    connect(&m_rtcp, &QUdpSocket::readyRead, this, &EmissorTs::lerRtcp);
    connect(&m_relatorio, &QTimer::timeout, this, &EmissorTs::enviarRelatorio);
    m_relatorio.start(2000);
    m_sock.setSocketOption(QAbstractSocket::SendBufferSizeSocketOption, 2 * 1024 * 1024);
    m_sock.setSocketOption(QAbstractSocket::TypeOfServiceOption, 0x88);

    if (avformat_alloc_output_context2(&m_fmt, nullptr, "mpegts", nullptr) < 0 || !m_fmt)
        return;
    constexpr int kTam = 188 * 7; // 7 pacotes TS por pacote RTP (padrão Wi-Fi Display)
    auto *buf = static_cast<uint8_t *>(av_malloc(kTam));
    m_io = avio_alloc_context(buf, kTam, 1, this, nullptr, &EmissorTs::escrever, nullptr);
    m_fmt->pb = m_io;
    m_fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    // Folga entre o relógio (PCR) e a hora de exibir (PTS). Sem ela os dois saem iguais e o
    // quadro já chega atrasado na TV.
    m_fmt->max_delay = 250'000; // o som passa por mais etapas e chega ~100 ms depois do vídeo

    // PIDs que as TVs Miracast esperam: PMT 0x100, vídeo 0x1011, áudio 0x1100.
    m_sv = avformat_new_stream(m_fmt, nullptr);
    m_sv->id = 0x1011;
    m_sv->time_base = {1, 90000};
    m_sv->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    m_sv->codecpar->codec_id = AV_CODEC_ID_H264;
    m_sv->codecpar->width = tamanho.width();
    m_sv->codecpar->height = tamanho.height();

    if (aac) {
        const AVCodec *c = avcodec_find_encoder(AV_CODEC_ID_AAC);
        m_aac = c ? avcodec_alloc_context3(c) : nullptr;
        if (m_aac) {
            m_aac->sample_rate = 48000;
            m_aac->sample_fmt = AV_SAMPLE_FMT_FLTP;
            m_aac->bit_rate = 128000;
            av_channel_layout_default(&m_aac->ch_layout, 2);
            m_aac->time_base = {1, 48000};
            if (avcodec_open2(m_aac, c, nullptr) < 0) {
                avcodec_free_context(&m_aac);
            } else {
                m_sa = avformat_new_stream(m_fmt, nullptr);
                m_sa->id = 0x1100;
                m_sa->time_base = {1, 90000};
                avcodec_parameters_from_context(m_sa->codecpar, m_aac);
            }
        }
    }

    AVDictionary *op = nullptr;
    av_dict_set(&op, "mpegts_pmt_start_pid", "256", 0);
    av_dict_set(&op, "pcr_period", "20", 0);
    av_dict_set(&op, "pat_period", "0.1", 0);
    av_dict_set(&op, "sdt_period", "1", 0);
    m_ok = avformat_write_header(m_fmt, &op) >= 0;
    av_dict_free(&op);
    m_cabecalho = m_ok;
}

EmissorTs::~EmissorTs()
{
    if (m_fmt) {
        if (m_cabecalho)
            av_write_trailer(m_fmt);
        avformat_free_context(m_fmt);
    }
    if (m_io) {
        av_freep(&m_io->buffer);
        avio_context_free(&m_io);
    }
    if (m_aac)
        avcodec_free_context(&m_aac);
}

int EmissorTs::escrever(void *opaco, const uint8_t *buf, int tam)
{
    static_cast<EmissorTs *>(opaco)->enviarRtp(buf, tam);
    return tam;
}

void EmissorTs::enviarRtp(const uint8_t *dados, int tam)
{
    QByteArray pk;
    pk.reserve(12 + tam);
    char h[12];
    h[0] = char(0x80);
    h[1] = char(33); // MP2T
    qToBigEndian<quint16>(m_seq++, h + 2);
    qToBigEndian<quint32>(quint32((EmissorRtp::agoraUs() - m_inicioUs) * 9 / 100), h + 4);
    qToBigEndian<quint32>(m_ssrc, h + 8);
    pk.append(h, 12);
    pk.append(reinterpret_cast<const char *>(dados), tam);
    ++m_pacotes;
    m_octetos += quint32(tam);
    m_bytes += quint64(pk.size());
    if (m_sock.writeDatagram(pk, m_destino, m_porta) != pk.size())
        ++m_falhas;
}

QString EmissorTs::resumo() const
{
    return QStringLiteral("quadros %1 (chave %2) pacotes %3 bytes %4 não enviados %5 | TV: %6")
        .arg(m_quadros).arg(m_chaves).arg(m_pacotes).arg(m_bytes).arg(m_falhas)
        .arg(m_relatoriosTv ? QStringLiteral("%1 relatórios, %2").arg(m_relatoriosTv).arg(m_recepcao) : QStringLiteral("nenhum relatório"));
}

void EmissorTs::lerRtcp()
{
    while (m_rtcp.hasPendingDatagrams()) {
        QByteArray d(int(m_rtcp.pendingDatagramSize()), Qt::Uninitialized);
        QHostAddress de;
        if (m_rtcp.readDatagram(d.data(), d.size(), &de) < 8 || !de.isEqual(m_destino))
            continue;
        const auto *b = reinterpret_cast<const uchar *>(d.constData());
        for (qsizetype i = 0; i + 8 <= d.size();) {
            const qsizetype tam = 4 * (qFromBigEndian<quint16>(b + i + 2) + 1);
            const int blocos = b[i] & 31;
            const int inicio = b[i + 1] == 201 ? 8 : b[i + 1] == 200 ? 28 : 0; // RR ou SR
            if (inicio && blocos && i + inicio + 24 <= d.size()) {
                const uchar *r = b + i + inicio;
                const qint32 perdidos = qint32(qFromBigEndian<quint32>(r + 4) << 8) >> 8;
                m_recepcao = QStringLiteral("perda %1% (total %2), variação %3 ms")
                                 .arg(r[4] * 100 / 256).arg(perdidos).arg(qFromBigEndian<quint32>(r + 12) / 90);
                if (++m_relatoriosTv == 1)
                    Registro::escrever(QStringLiteral("Miracast: a TV confirmou que recebe o vídeo (%1)").arg(m_recepcao));
            } else if (b[i + 1] == 203) {
                Registro::escrever(QStringLiteral("Miracast: a TV mandou RTCP BYE"));
            }
            i += tam;
        }
    }
}

void EmissorTs::enviarRelatorio()
{
    if (!m_pacotes)
        return;
    QByteArray p(28 + 20, char(0));
    auto *b = reinterpret_cast<uchar *>(p.data());
    b[0] = 0x80;
    b[1] = 200; // SR
    qToBigEndian<quint16>(6, b + 2);
    qToBigEndian<quint32>(m_ssrc, b + 4);
    const qint64 ms = QDateTime::currentMSecsSinceEpoch();
    qToBigEndian<quint32>(quint32(ms / 1000 + 2208988800LL), b + 8);
    qToBigEndian<quint32>(quint32((ms % 1000) * 4294967296LL / 1000), b + 12);
    qToBigEndian<quint32>(quint32((EmissorRtp::agoraUs() - m_inicioUs) * 9 / 100), b + 16);
    qToBigEndian<quint32>(quint32(m_pacotes), b + 20);
    qToBigEndian<quint32>(m_octetos, b + 24);
    b[28] = 0x81; // SDES com CNAME, obrigatório junto do SR
    b[29] = 202;
    qToBigEndian<quint16>(4, b + 30);
    qToBigEndian<quint32>(m_ssrc, b + 32);
    b[36] = 1;
    b[37] = 9;
    memcpy(b + 38, "transmiti", 9);
    m_rtcp.writeDatagram(p, m_destino, m_portaRtcpTv);
}

void EmissorTs::video(const QByteArray &annexB, bool chave, qint64 instanteUs)
{
    if (!m_ok || (!chave && !m_chaves)) // a TV não decodifica nada antes do primeiro quadro-chave
        return;
    AVPacket *p = av_packet_alloc();
    if (av_new_packet(p, int(annexB.size())) < 0) {
        av_packet_free(&p);
        return;
    }
    memcpy(p->data, annexB.constData(), size_t(annexB.size()));
    p->stream_index = m_sv->index;
    p->pts = p->dts = (instanteUs - m_inicioUs) * 9 / 100;
    ++m_quadros;
    if (chave) {
        ++m_chaves;
        p->flags |= AV_PKT_FLAG_KEY;
    }
    av_write_frame(m_fmt, p);
    av_packet_free(&p);
    avio_flush(m_io);
}

void EmissorTs::audio(const QByteArray &pcm, qint64 instanteUs)
{
    if (!m_ok || !m_aac)
        return;
    if (m_amostrasAudio == 0)
        m_amostrasAudio = (instanteUs - m_inicioUs) * 48 / 1000; // alinha ao relógio do vídeo
    m_pcm.append(pcm);
    codificarAudio();
}

void EmissorTs::codificarAudio()
{
    const int n = m_aac->frame_size > 0 ? m_aac->frame_size : 1024;
    const int bytes = n * 2 * 2;
    while (m_pcm.size() >= bytes) {
        AVFrame *f = av_frame_alloc();
        f->nb_samples = n;
        f->format = AV_SAMPLE_FMT_FLTP;
        av_channel_layout_copy(&f->ch_layout, &m_aac->ch_layout);
        f->sample_rate = 48000;
        av_frame_get_buffer(f, 0);
        const auto *s = reinterpret_cast<const qint16 *>(m_pcm.constData());
        auto *e = reinterpret_cast<float *>(f->data[0]);
        auto *d = reinterpret_cast<float *>(f->data[1]);
        for (int i = 0; i < n; ++i) {
            e[i] = s[2 * i] / 32768.0f;
            d[i] = s[2 * i + 1] / 32768.0f;
        }
        f->pts = m_amostrasAudio;
        m_amostrasAudio += n;
        m_pcm.remove(0, bytes);
        if (avcodec_send_frame(m_aac, f) >= 0) {
            AVPacket *p = av_packet_alloc();
            while (avcodec_receive_packet(m_aac, p) >= 0) {
                p->stream_index = m_sa->index;
                p->pts = p->dts = p->pts * 90000 / 48000;
                p->duration = p->duration * 90000 / 48000;
                av_write_frame(m_fmt, p);
                av_write_frame(m_fmt, nullptr); // solta já: o FFmpeg juntaria vários quadros de som e eles chegariam atrasados
                av_packet_unref(p);
            }
            av_packet_free(&p);
            avio_flush(m_io);
        }
        av_frame_free(&f);
    }
}

// ============================================================== RTSP
SessaoWfd::SessaoWfd(QObject *parent)
    : QObject(parent)
{
    connect(&m_servidor, &QTcpServer::newConnection, this, &SessaoWfd::aoConectar);
    m_keepalive.setInterval(25000);
    connect(&m_keepalive, &QTimer::timeout, this, [this] {
        enviarPedido(QStringLiteral("GET_PARAMETER"), QStringLiteral("rtsp://localhost/wfd1.0"), {},
                     {{"Session", m_sessao.toLatin1()}});
    });
}

SessaoWfd::~SessaoWfd()
{
    encerrar();
}

bool SessaoWfd::escutar(quint16 porta)
{
    return m_servidor.isListening() || m_servidor.listen(QHostAddress::AnyIPv4, porta);
}

void SessaoWfd::encerrar()
{
    m_keepalive.stop();
    if (m_sock) {
        if (m_etapa == Etapa::Tocando)
            enviarPedido(QStringLiteral("SET_PARAMETER"), QStringLiteral("rtsp://localhost/wfd1.0"), "wfd_trigger_method: TEARDOWN\r\n");
        m_sock->flush();
        m_sock->disconnect(this);
        m_sock->disconnectFromHost();
        m_sock->deleteLater();
    }
    m_servidor.close();
}

QHostAddress SessaoWfd::enderecoTv() const
{
    return m_sock ? m_sock->peerAddress() : QHostAddress();
}

QString SessaoWfd::urlApresentacao() const
{
    return QStringLiteral("rtsp://%1:%2/wfd1.0/streamid=0").arg(m_sock->localAddress().toString()).arg(m_sock->localPort());
}

/** A conexão chegou pelo enlace Wi-Fi Direct? A porta 7236 escuta em todas as interfaces
 *  (o endereço da rede direta só existe depois que ela sobe), então sem esta checagem
 *  qualquer computador da rede de casa poderia se passar pela TV e receber a tela. */
static bool veioDaRedeDireta(const QTcpSocket *s)
{
    const QHostAddress local = s->localAddress();
    if (local.isLoopback())
        return qEnvironmentVariableIsSet("TRANSMITIR_TESTE_MIRACAST"); // tools/tv_miracast_simulada.py
    QString interface;
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces())
        for (const QNetworkAddressEntry &e : i.addressEntries())
            if (e.ip().isEqual(local))
                interface = i.name();
    if (interface.isEmpty())
        return false;
    if (interface.startsWith(QLatin1String("p2p-"))) // nome que o wpa_supplicant dá ao grupo
        return true;
    // Outros nomes: a interface de IP que o NetworkManager deu ao dispositivo Wi-Fi Direct.
    QDBusInterface nm(kNm, kNmCaminho, kNm, QDBusConnection::systemBus());
    QDBusReply<QList<QDBusObjectPath>> r = nm.call(QStringLiteral("GetDevices"));
    for (const QDBusObjectPath &d : r.value())
        if (propriedade(d.path(), QStringLiteral("org.freedesktop.NetworkManager.Device"), QStringLiteral("DeviceType")).toUInt() == kTipoWifiP2p
            && propriedade(d.path(), QStringLiteral("org.freedesktop.NetworkManager.Device"), QStringLiteral("IpInterface")).toString() == interface)
            return true;
    return false;
}

void SessaoWfd::aoConectar()
{
    QTcpSocket *s = m_servidor.nextPendingConnection();
    if (!s)
        return;
    if (!veioDaRedeDireta(s)) {
        Registro::escrever(QStringLiteral("Miracast: RTSP recusado de %1 (não veio pela rede Wi-Fi Direct)").arg(s->peerAddress().toString()));
        s->abort();
        s->deleteLater();
        return;
    }
    if (m_sock) { // só uma TV por vez
        s->close();
        s->deleteLater();
        return;
    }
    m_sock = s;
    m_sock->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(m_sock, &QTcpSocket::readyRead, this, &SessaoWfd::lerDados);
    connect(m_sock, &QTcpSocket::disconnected, this, [this] {
        m_keepalive.stop();
        Q_EMIT encerrada(T("A TV fechou a conexão de controle."), false);
    });
    m_etapa = Etapa::M1;
    Registro::escrever(QStringLiteral("Miracast: a TV abriu o RTSP (%1)").arg(m_sock->peerAddress().toString()));
    enviarPedido(QStringLiteral("OPTIONS"), QStringLiteral("*"), {}, {{"Require", "org.wfa.wfd1.0"}});
}

void SessaoWfd::enviarPedido(const QString &metodo, const QString &uri, const QByteArray &corpo,
                             const QList<QPair<QByteArray, QByteArray>> &extras)
{
    if (!m_sock)
        return;
    const int cseq = m_cseq++;
    m_pendentes.insert(cseq, metodo);
    QByteArray m = metodo.toLatin1() + ' ' + uri.toLatin1() + " RTSP/1.0\r\nCSeq: " + QByteArray::number(cseq) + "\r\n";
    for (const auto &e : extras)
        m += e.first + ": " + e.second + "\r\n";
    if (!corpo.isEmpty())
        m += "Content-Type: text/parameters\r\nContent-Length: " + QByteArray::number(corpo.size()) + "\r\n";
    m += "\r\n" + corpo;
    if (qEnvironmentVariableIsSet("TRANSMITIR_DEBUG"))
        qDebug().noquote() << "RTSP >>" << m;
    m_sock->write(m);
}

void SessaoWfd::responder(int cseq, int codigo, const QList<QPair<QByteArray, QByteArray>> &extras, const QByteArray &corpo)
{
    if (!m_sock)
        return;
    QByteArray m = "RTSP/1.0 " + QByteArray::number(codigo) + (codigo == 200 ? " OK" : " Error") + "\r\nCSeq: " + QByteArray::number(cseq) + "\r\n";
    for (const auto &e : extras)
        m += e.first + ": " + e.second + "\r\n";
    if (!corpo.isEmpty())
        m += "Content-Type: text/parameters\r\nContent-Length: " + QByteArray::number(corpo.size()) + "\r\n";
    m += "\r\n" + corpo;
    if (qEnvironmentVariableIsSet("TRANSMITIR_DEBUG"))
        qDebug().noquote() << "RTSP >>" << m;
    m_sock->write(m);
}

void SessaoWfd::lerDados()
{
    // Mensagens do Wi-Fi Display têm poucas centenas de bytes. Algo muito maior é lixo
    // ou abuso: corta a conexão em vez de acumular memória ou fazer contas que estouram.
    constexpr qsizetype kMaxMensagem = 64 * 1024;
    m_buffer.append(m_sock->readAll());
    for (;;) {
        // Corpo de um pedido que veio sem Content-Length (ex.: wfd_idr_request).
        while (m_buffer.startsWith("wfd_") || m_buffer.startsWith("\r\n")) {
            const qsizetype nl = m_buffer.indexOf("\r\n");
            if (nl < 0) {
                if (m_buffer.size() > kMaxMensagem)
                    return descartarConexao(QStringLiteral("linha RTSP grande demais"));
                return;
            }
            if (nl > 0)
                Registro::escrever(QStringLiteral("Miracast << corpo solto: %1").arg(QString::fromLatin1(m_buffer.left(nl))));
            m_buffer.remove(0, nl + 2);
        }
        const qsizetype fim = m_buffer.indexOf("\r\n\r\n");
        if (fim < 0) {
            if (m_buffer.size() > kMaxMensagem)
                return descartarConexao(QStringLiteral("cabeçalho RTSP grande demais"));
            return;
        }
        const QByteArray cab = m_buffer.left(fim);
        qsizetype tamCorpo = 0;
        static const QRegularExpression reTam(QStringLiteral("(?im)^content-length:\\s*(\\d+)"));
        const auto mt = reTam.match(QString::fromLatin1(cab));
        if (mt.hasMatch()) {
            bool ok = false;
            tamCorpo = mt.captured(1).toLongLong(&ok);
            if (!ok || tamCorpo > kMaxMensagem)
                return descartarConexao(QStringLiteral("Content-Length inválido: %1").arg(mt.captured(1).left(20)));
        }
        if (m_buffer.size() < fim + 4 + tamCorpo)
            return;
        const QByteArray corpo = m_buffer.mid(fim + 4, tamCorpo);
        m_buffer.remove(0, fim + 4 + tamCorpo);
        if (qEnvironmentVariableIsSet("TRANSMITIR_DEBUG"))
            qDebug().noquote() << "RTSP <<" << cab << corpo;
        if (m_etapa != Etapa::Tocando || !cab.startsWith("GET_PARAMETER")) // o "ainda está aí?" da TV só enche o registro
            Registro::escrever(QStringLiteral("Miracast << %1 | %2").arg(m_etapa == Etapa::Tocando ? QString::fromLatin1(cab).simplified() : QString::fromLatin1(cab.left(cab.indexOf('\r'))),
                                                                        QString::fromLatin1(corpo.left(600)).simplified()));
        tratarMensagem(cab, corpo);
    }
}

void SessaoWfd::descartarConexao(const QString &motivo)
{
    Registro::escrever(QStringLiteral("Miracast: conexão RTSP descartada (%1)").arg(motivo));
    m_buffer.clear();
    if (m_sock)
        m_sock->abort(); // emite disconnected: vira "a TV fechou a conexão de controle"
}

static QMap<QString, QString> parametros(const QByteArray &corpo)
{
    QMap<QString, QString> p;
    for (const QByteArray &l : corpo.split('\n')) {
        const QString linha = QString::fromLatin1(l).trimmed();
        const int dp = int(linha.indexOf(QLatin1Char(':')));
        if (dp > 0)
            p.insert(linha.left(dp).trimmed(), linha.mid(dp + 1).trimmed());
        else if (!linha.isEmpty())
            p.insert(linha, QString());
    }
    return p;
}

void SessaoWfd::tratarMensagem(const QByteArray &cabecalho, const QByteArray &corpo)
{
    const QList<QByteArray> linhas = cabecalho.split('\n');
    const QByteArray primeira = linhas.value(0).trimmed();
    QMap<QByteArray, QByteArray> h;
    for (int i = 1; i < linhas.size(); ++i) {
        const int dp = int(linhas[i].indexOf(':'));
        if (dp > 0)
            h.insert(linhas[i].left(dp).trimmed().toLower(), linhas[i].mid(dp + 1).trimmed());
    }
    const int cseq = h.value("cseq").toInt();

    if (primeira.startsWith("RTSP/1.0")) { // resposta a um pedido nosso
        const int codigo = primeira.split(' ').value(1).toInt();
        const QString metodo = m_pendentes.take(cseq);
        if (codigo != 200 && m_etapa != Etapa::Tocando) {
            Q_EMIT encerrada(T("A TV recusou a negociação Miracast (%1 respondeu %2).").arg(metodo).arg(codigo), true);
            return;
        }
        if (metodo == QLatin1String("OPTIONS") && m_etapa == Etapa::M1) {
            m_etapa = Etapa::M2; // agora a TV manda o OPTIONS dela
        } else if (metodo == QLatin1String("GET_PARAMETER") && m_etapa == Etapa::M3) {
            escolherFormato(parametros(corpo));
            Q_EMIT negociada();
            m_etapa = Etapa::M4;
            const QByteArray m4 = "wfd_video_formats: " + m_descritorVideo.toLatin1() + "\r\n"
                                  "wfd_audio_codecs: " + QByteArray(m_aac ? "AAC 00000001 00" : "none") + "\r\n"
                                  "wfd_presentation_URL: " + urlApresentacao().toLatin1() + " none\r\n"
                                  "wfd_client_rtp_ports: RTP/AVP/UDP;unicast " + QByteArray::number(m_portaRtp) + " 0 mode=play\r\n";
            Registro::escrever(QStringLiteral("Miracast >> %1").arg(QString::fromLatin1(m4).simplified()));
            enviarPedido(QStringLiteral("SET_PARAMETER"), QStringLiteral("rtsp://localhost/wfd1.0"), m4);
        } else if (metodo == QLatin1String("SET_PARAMETER") && m_etapa == Etapa::M4) {
            m_etapa = Etapa::M5;
            enviarPedido(QStringLiteral("SET_PARAMETER"), QStringLiteral("rtsp://localhost/wfd1.0"), "wfd_trigger_method: SETUP\r\n");
        } else if (metodo == QLatin1String("SET_PARAMETER") && m_etapa == Etapa::M5) {
            m_etapa = Etapa::Pronta; // a TV manda SETUP e PLAY
        }
        return;
    }

    // Pedido vindo da TV
    const QByteArray metodo = primeira.split(' ').value(0);
    if (metodo == "OPTIONS") {
        responder(cseq, 200, {{"Public", "org.wfa.wfd1.0, SETUP, TEARDOWN, PLAY, PAUSE, GET_PARAMETER, SET_PARAMETER"}});
        if (m_etapa == Etapa::M2 || m_etapa == Etapa::M1) {
            m_etapa = Etapa::M3;
            enviarPedido(QStringLiteral("GET_PARAMETER"), QStringLiteral("rtsp://localhost/wfd1.0"),
                         "wfd_video_formats\r\nwfd_audio_codecs\r\nwfd_client_rtp_ports\r\n");
        }
    } else if (metodo == "SETUP") {
        static const QRegularExpression rePorta(QStringLiteral("client_port=(\\d+)"));
        const auto mt = rePorta.match(QString::fromLatin1(h.value("transport")));
        if (mt.hasMatch())
            m_portaRtp = quint16(mt.captured(1).toUInt());
        m_sessao = QString::number(QRandomGenerator::global()->bounded(10000000u, 99999999u));
        responder(cseq, 200,
                  {{"Session", m_sessao.toLatin1() + ";timeout=30"},
                   {"Transport", "RTP/AVP/UDP;unicast;client_port=" + QByteArray::number(m_portaRtp) + ";server_port=19000-19001"}});
    } else if (metodo == "PLAY") {
        responder(cseq, 200, {{"Session", m_sessao.toLatin1()}});
        if (m_etapa != Etapa::Tocando) {
            m_etapa = Etapa::Tocando;
            m_keepalive.start();
            Q_EMIT tocar();
        }
    } else if (metodo == "PAUSE") {
        responder(cseq, 200, {{"Session", m_sessao.toLatin1()}});
    } else if (metodo == "TEARDOWN") {
        responder(cseq, 200, {{"Session", m_sessao.toLatin1()}});
        m_keepalive.stop();
        Q_EMIT encerrada(T("A transmissão foi encerrada na TV."), true);
    } else if (metodo == "SET_PARAMETER") {
        responder(cseq, 200);
        if (m_etapa == Etapa::Tocando) // na prática é sempre wfd_idr_request
            Q_EMIT pedidoQuadroChave();
    } else if (metodo == "GET_PARAMETER") {
        responder(cseq, 200); // keep-alive da TV
    } else {
        responder(cseq, 501);
    }
}

void SessaoWfd::escolherFormato(const QMap<QString, QString> &p)
{
    // wfd_client_rtp_ports: RTP/AVP/UDP;unicast 1028 0 mode=play
    const QStringList portas = p.value(QStringLiteral("wfd_client_rtp_ports")).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (portas.size() >= 2)
        m_portaRtp = quint16(portas.at(1).toUInt());
    if (!m_portaRtp)
        m_portaRtp = 1028;

    // wfd_audio_codecs: LPCM 00000003 00, AAC 00000001 00
    m_aac = false;
    for (const QString &c : p.value(QStringLiteral("wfd_audio_codecs")).split(QLatin1Char(','))) {
        const QStringList t = c.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (t.size() >= 2 && t[0] == QLatin1String("AAC") && (t[1].toUInt(nullptr, 16) & 0x1))
            m_aac = true;
    }

    // wfd_video_formats: <nativo> <preferido> <codec>[, <codec>...]
    // codec: perfil nível CEA VESA HH latência fatia-min fatia-enc taxa-quadros max-w max-h
    uint perfil = 1, nivel = 1, cea = 1, latencia = 0, fatiaMin = 0, taxa = 0;
    const QStringList partes = p.value(QStringLiteral("wfd_video_formats")).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (partes.size() >= 3) {
        const QString codecs = partes.mid(2).join(QLatin1Char(' '));
        bool primeiro = true;
        for (const QString &c : codecs.split(QLatin1Char(','))) {
            const QStringList t = c.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (t.size() < 9)
                continue;
            const uint pf = t[0].toUInt(nullptr, 16);
            if (!(pf & 0x1)) // queremos Constrained Baseline (o que o codificador entrega)
                continue;
            const uint nv = t[1].toUInt(nullptr, 16);
            if (primeiro || nv > nivel) {
                nivel = nv;
                cea = t[2].toUInt(nullptr, 16);
                latencia = t[5].toUInt(nullptr, 16);
                fatiaMin = t[6].toUInt(nullptr, 16);
                taxa = t[8].toUInt(nullptr, 16) & 0x1;
                primeiro = false;
            }
        }
    }
    // Preferência: 1080p30, 720p30, 720p60, 640x480p60 (obrigatória para todo sink).
    int escolhido = 0;
    for (int bit : {7, 5, 6, 0})
        if (cea & (1u << bit)) {
            escolhido = bit;
            break;
        }
    m_resolucao = QSize(kCea[escolhido].w, kCea[escolhido].h);
    m_fps = kCea[escolhido].fps;
    m_descritorVideo = QString::asprintf("00 00 %02X %02X %08X %08X %08X %02X %04X %04X %02X none none", perfil, nivel, 1u << escolhido, 0u, 0u,
                                         latencia, fatiaMin, 0u, taxa);
}
