// miracast.h - Miracast (Wi-Fi Display) para TVs Samsung, LG e outras sem Google Cast.
//
// Baseado no gnome-network-displays (GPL-3.0): nd-wfd-p2p-provider.c, nd-wfd-p2p-sink.c,
// wfd/wfd-client.c, wfd/wfd-params.c, wfd/wfd-video-codec.c e wfd-media-factory.c.
//
//  1. DescobertaMiracast: o NetworkManager procura pares Wi-Fi Direct (StartFind);
//     os que anunciam WFD IE de "sink" são TVs/receptores Miracast.
//  2. ConexaoMiracast: cria a conexão wifi-p2p no NetworkManager anunciando nossos
//     WFD IEs de "source" com o servidor RTSP na porta 7236.
//  3. SessaoWfd: a TV conecta no RTSP 7236 e fazemos a negociação M1..M7
//     (OPTIONS, GET_PARAMETER, SET_PARAMETER, SETUP, PLAY) e o keep-alive M16.
//  4. EmissorTs: H.264 (Constrained Baseline) [+ AAC] em MPEG-TS, 7 pacotes TS por
//     pacote RTP (payload 33), para a porta UDP que a TV indicou.
#pragma once

#include <QDBusObjectPath>
#include <QHostAddress>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QTcpServer>
#include <QTimer>
#include <QUdpSocket>

#include "transmissao.h"

// ---------------------------------------------------------------- descoberta
class DescobertaMiracast : public QObject {
    Q_OBJECT
public:
    explicit DescobertaMiracast(QObject *parent = nullptr);
    void iniciar();
    void buscar();
    bool disponivel() const { return !m_dispositivo.isEmpty(); }
    QString dispositivo() const { return m_dispositivo; }

Q_SIGNALS:
    void encontrado(const Aparelho &a);
    void perdido(const QString &id);

private:
    void varrer();

    QString m_dispositivo; // caminho D-Bus do dispositivo wifi-p2p do NetworkManager
    QTimer m_varredura;
    QTimer m_renovarBusca;
    QStringList m_conhecidos;
};

// ---------------------------------------------------------------- enlace P2P
class ConexaoMiracast : public QObject {
    Q_OBJECT
public:
    explicit ConexaoMiracast(QObject *parent = nullptr);
    ~ConexaoMiracast() override;
    /** `mac`: endereço Wi-Fi Direct da TV. O caminho D-Bus do par muda a cada busca,
     *  então é procurado de novo na hora de conectar. */
    void conectar(const QString &mac);
    void desconectar();
    /** Frequência (MHz) do Wi-Fi normal em uso, 0 se não houver. */
    static int frequenciaWifi();

public Q_SLOTS:
    void aoEstadoDbus(uint estado, uint motivo) { aoEstado(estado, motivo); }

Q_SIGNALS:
    void conectada();
    void falhou(const QString &motivo);
    void caiu();

private:
    void aoEstado(uint estado, uint motivo);

    void procurarPar();
    void ativar(const QString &par);
    void pedirRedeDaTv();
    /** A tentativa falhou: decide se a próxima deve inverter quem cria a rede direta. */
    void inverterQuemCria(const char *motivo);

    QString m_mac;
    QString m_dispositivo;
    uint m_estadoDispositivo = 0;
    int m_tentativasPar = 0;
    QTimer m_procura;
    QTimer m_acompanhar;
    QString m_ativa;
    bool m_pediuRede = false;     // já pediu para a TV criar a rede nesta tentativa
    bool m_tvCria = false;        // e a TV aceitou o pedido
    bool m_conectada = false;
    QTimer m_prazo;
};

// ---------------------------------------------------------------- MPEG-TS/RTP
struct AVFormatContext;
struct AVIOContext;
struct AVStream;
struct AVCodecContext;

class EmissorTs : public QObject {
    Q_OBJECT
public:
    EmissorTs(const QHostAddress &destino, quint16 porta, const QSize &tamanho, bool aac, QObject *parent = nullptr);
    ~EmissorTs() override;
    bool ok() const { return m_ok; }
    QString resumo() const; // contadores para o registro
    void video(const QByteArray &annexB, bool chave, qint64 instanteUs);
    /** PCM s16 intercalado, 48 kHz estéreo. */
    void audio(const QByteArray &pcm, qint64 instanteUs);

private:
    static int escrever(void *opaco, const uint8_t *buf, int tam);
    void enviarRtp(const uint8_t *dados, int tam);
    void codificarAudio();

    void lerRtcp();
    void enviarRelatorio();

    QUdpSocket m_sock;
    QUdpSocket m_rtcp;            // 19001: a TV manda aqui o relatório de recepção
    QTimer m_relatorio;           // relatório do emissor (RTCP SR), como manda o RFC 3550
    quint16 m_portaRtcpTv = 0;
    int m_relatoriosTv = 0;
    QString m_recepcao;
    quint32 m_octetos = 0;
    QHostAddress m_destino;
    quint16 m_porta;
    AVFormatContext *m_fmt = nullptr;
    AVIOContext *m_io = nullptr;
    AVStream *m_sv = nullptr;
    AVStream *m_sa = nullptr;
    AVCodecContext *m_aac = nullptr;
    QByteArray m_pcm;
    qint64 m_inicioUs = 0;
    qint64 m_amostrasAudio = 0;
    quint16 m_seq = 0;
    quint32 m_ssrc = 0;
    quint64 m_quadros = 0, m_chaves = 0, m_pacotes = 0, m_bytes = 0, m_falhas = 0;
    bool m_ok = false;
    bool m_cabecalho = false;
};

// ---------------------------------------------------------------- RTSP (fonte)
class SessaoWfd : public QObject {
    Q_OBJECT
public:
    explicit SessaoWfd(QObject *parent = nullptr);
    ~SessaoWfd() override;
    bool escutar(quint16 porta = 7236);
    void encerrar();

    QSize resolucao() const { return m_resolucao; }
    int quadrosPorSegundo() const { return m_fps; }
    bool aac() const { return m_aac; }
    QHostAddress enderecoTv() const;
    quint16 portaRtp() const { return m_portaRtp; }

Q_SIGNALS:
    /** Negociação feita; já dá para criar a tela com `resolucao()`. */
    void negociada();
    /** A TV mandou PLAY: começar a enviar. */
    void tocar();
    void pedidoQuadroChave();
    /** `naTv`: encerrada pela TV (TEARDOWN); senão a conexão de controle caiu. */
    void encerrada(const QString &motivo, bool naTv);

private:
    void aoConectar();
    void lerDados();
    void descartarConexao(const QString &motivo);
    void tratarMensagem(const QByteArray &cabecalho, const QByteArray &corpo);
    void enviarPedido(const QString &metodo, const QString &uri, const QByteArray &corpo = {},
                      const QList<QPair<QByteArray, QByteArray>> &extras = {});
    void responder(int cseq, int codigo, const QList<QPair<QByteArray, QByteArray>> &extras = {}, const QByteArray &corpo = {});
    void escolherFormato(const QMap<QString, QString> &params);
    QString urlApresentacao() const;

    enum class Etapa { M1, M2, M3, M4, M5, Pronta, Tocando };
    QTcpServer m_servidor;
    QPointer<QTcpSocket> m_sock;
    QByteArray m_buffer;
    Etapa m_etapa = Etapa::M1;
    int m_cseq = 1;
    QMap<int, QString> m_pendentes; // CSeq -> método que enviamos
    QString m_sessao;
    QTimer m_keepalive;
    QSize m_resolucao{1920, 1080};
    int m_fps = 30;
    bool m_aac = false;
    QString m_descritorVideo;
    quint16 m_portaRtp = 0;
};
