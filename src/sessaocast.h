// sessaocast.h - negociação do espelhamento Cast Streaming com um aparelho Cast.
//
// Fluxo (o mesmo do Chrome ao espelhar uma aba/tela):
//   1. canal TLS 8009, CONNECT em receiver-0
//   2. LAUNCH do app "Chrome Mirroring" (0F5096E8), que vem em todo aparelho
//      com Google Cast (Chromecast, Android TV, Google TV)
//   3. CONNECT no transportId do app, OFFER no espaço urn:x-cast:com.google.cast.webrtc
//   4. ANSWER: porta UDP do receptor e SSRC dele; daí em diante o vídeo vai por RTP
//      (ver emissorrtp.h)
// Referência: openscreen/cast/streaming/public/{offer,answer}_messages.cc (BSD).
#pragma once

#include <QByteArray>
#include <QObject>
#include <QSize>
#include <QString>

#include "canalcast.h"

struct FluxoCast {
    int indice = 0;
    quint32 ssrc = 0;          // nosso
    quint32 ssrcReceptor = 0;  // do aparelho (vem no ANSWER)
    quint8 tipoPayload = 96;   // 96 vídeo / 127 áudio: exigência de alguns Android TV
    int relogio = 90000;       // Hz do carimbo RTP
    QByteArray chaveAes;       // 16 bytes
    QByteArray mascaraIv;      // 16 bytes
    bool aceito = false;
};

struct ParametrosCast {
    QSize resolucao{1920, 1080};
    int quadrosPorSegundo = 30;
    int bitrateMaximo = 8'000'000;
    int atrasoMs = 60; // atraso de reprodução pedido ao receptor
    bool audio = false;
};

class SessaoCast : public QObject {
    Q_OBJECT
public:
    explicit SessaoCast(QObject *parent = nullptr);
    ~SessaoCast() override;

    void iniciar(const QString &host, quint16 porta, const ParametrosCast &p);
    void encerrar();

    QString host() const { return m_host; }
    const FluxoCast &video() const { return m_video; }
    const FluxoCast &audio() const { return m_audio; }
    quint16 portaUdp() const { return m_portaUdp; }
    /** Tamanho da tela do aparelho informado no ANSWER (pode vir vazio). */
    QSize telaReceptor() const { return m_telaReceptor; }

Q_SIGNALS:
    void pronta();
    /** A TV está perguntando ao usuário se aceita a transmissão. */
    void aguardandoAceite();                       // ANSWER aceito: pode mandar RTP
    void falhou(const QString &motivo);
    /** A sessão acabou. `naTv`: fechada no aparelho (voltar, outro app, outro emissor);
     *  senão a conexão caiu (rede) e vale tentar reconectar. */
    void encerrada(bool naTv);

private:
    void aoMensagem(const QString &origem, const QString &ns, const QJsonObject &json);
    void enviarOferta();

    CanalCast m_canal;
    ParametrosCast m_param;
    QString m_host;
    QString m_transporte;
    QString m_idSessao;
    FluxoCast m_video;
    FluxoCast m_audio;
    quint16 m_portaUdp = 0;
    QSize m_telaReceptor;
    int m_pedido = 1;
    int m_seq = 1;
    bool m_ativa = false;
    bool m_encerrando = false;
};
