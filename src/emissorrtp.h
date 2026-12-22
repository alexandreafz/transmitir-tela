// emissorrtp.h - envio dos quadros por RTP no perfil "cast" (Cast Streaming).
//
// Cada quadro codificado é cifrado com AES-128-CTR (nonce = máscara IV xor frame_id),
// fatiado em pacotes RTP com o cabeçalho Cast (quadro-chave, frame_id, packet_id,
// max_packet_id, quadro de referência) e enviado à porta UDP que o receptor indicou no
// ANSWER. A mesma porta devolve RTCP: confirmações/perdas (PSFB "CAST") e pedidos de
// quadro-chave (PLI). Pacotes perdidos são reenviados; quadros-chave pedidos viram sinal.
// Referência: openscreen/cast/streaming/impl/{rtp_packetizer,frame_crypto,
// sender_report_builder,compound_rtcp_parser}.cc (BSD).
#pragma once

#include <QElapsedTimer>
#include <QHostAddress>
#include <QMap>
#include <QObject>
#include <QTimer>
#include <QUdpSocket>
#include <array>
#include <deque>
#include <vector>

#include "sessaocast.h"

class EmissorRtp : public QObject {
    Q_OBJECT
public:
    EmissorRtp(const QHostAddress &host, quint16 porta, QObject *parent = nullptr);
    ~EmissorRtp() override;

    /** Registra um fluxo (vídeo ou áudio) e devolve o número dele. */
    int adicionarFluxo(const FluxoCast &f);
    /** `dados` já codificado (H.264 Annex-B ou Opus). `instanteUs`: relógio monotônico. */
    void enviarQuadro(int fluxo, const QByteArray &dados, bool chave, qint64 instanteUs);
    /** Taxa máxima de envio (bits/s) para espaçar as rajadas no Wi-Fi. */
    void setTaxaEnvio(qint64 bitsPorSegundo);

    struct Estatisticas {
        quint64 quadros = 0, pacotes = 0, reenvios = 0, confirmacoes = 0, pedidosChave = 0;
        int atrasoReceptorMs = 0;
    };
    Estatisticas estatisticas() const { return m_est; }
    /** Por fluxo: o que saiu e o que o receptor relatou desde a última chamada (diagnóstico). */
    QString diagnostico();

    /** Relógio comum (µs) para os carimbos de tempo de todos os fluxos. */
    static qint64 agoraUs();

Q_SIGNALS:
    void pedidoQuadroChave(int fluxo);

private:
    struct QuadroEnviado {
        quint32 id = 0;
        bool valido = false;
        std::vector<QByteArray> pacotes;
        std::vector<qint64> ultimoEnvioUs;
    };
    struct Fluxo {
        FluxoCast info;
        void *aes = nullptr; // EVP_CIPHER_CTX*
        quint16 seq = 0;
        quint32 proximoId = 0;
        quint32 ultimoRtp = 0;
        quint32 pacotesEnviados = 0, octetosEnviados = 0;
        bool temRtp = false;
        // diagnóstico (zerados a cada diagnostico())
        quint64 dQuadros = 0, dChaves = 0, dBytes = 0, dMaiorQuadro = 0;
        quint64 dRetornos = 0, dPerdasQuadro = 0, dPerdasPacote = 0, dPli = 0;
        int ultimoCheckpoint = -1;   // último quadro (8 bits) que o receptor diz ter completo
        std::array<QuadroEnviado, 256> historico;
    };

    QByteArray cifrar(Fluxo &f, quint32 frameId, const QByteArray &dados);
    void enfileirar(const QByteArray &pacote);
    void drenar();
    void lerRtcp();
    void tratarRtcp(const QByteArray &d);
    void enviarRelatorios();
    quint32 rtpDe(const Fluxo &f, qint64 instanteUs) const;

    QUdpSocket m_sock;
    QHostAddress m_host;
    quint16 m_porta;
    std::vector<Fluxo> m_fluxos;
    std::deque<QByteArray> m_fila;
    QTimer m_ritmo;
    QTimer m_relatorio;
    qint64 m_bytesPorMs = 6000; // ~48 Mbit/s
    qint64 m_ultimoDreno = 0;
    qint64 m_credito = 0;
    qint64 m_inicioUs = 0;
    Estatisticas m_est;
    QMap<int, quint64> m_rtcpTipos; // tipos de RTCP recebidos (diagnóstico)
};
