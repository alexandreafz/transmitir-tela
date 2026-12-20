// canalcast.h - canal de controle Cast (CASTV2): TLS na porta 8009 do aparelho,
// mensagens protobuf CastMessage com JSON dentro.
//
// Baseado no conhecimento de gnome-network-displays (src/cc/cc-comm.c e cc-ctrl.c,
// GPL-3.0) e do openscreen (cast/common/channel, BSD). O protobuf é montado à mão:
// a CastMessage tem só campos simples e assim evitamos depender do libprotobuf.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QSslSocket>
#include <QTimer>

namespace Ns {
inline constexpr char Conexao[] = "urn:x-cast:com.google.cast.tp.connection";
inline constexpr char Batimento[] = "urn:x-cast:com.google.cast.tp.heartbeat";
inline constexpr char Receptor[] = "urn:x-cast:com.google.cast.receiver";
inline constexpr char Webrtc[] = "urn:x-cast:com.google.cast.webrtc";
} // namespace Ns

class CanalCast : public QObject {
    Q_OBJECT
public:
    explicit CanalCast(QObject *parent = nullptr);
    ~CanalCast() override;

    void conectar(const QString &host, quint16 porta);
    void fechar();
    bool aberto() const;

    /** Envia `json` ao destino `destino` no espaço de nomes `ns`. */
    void enviar(const QString &destino, const QString &ns, const QJsonObject &json);
    /** Abre a "conexão virtual" com um destino (receiver-0 ou o transportId do app). */
    void conectarDestino(const QString &destino);

    static QString origem() { return QStringLiteral("sender-transmitir"); }

Q_SIGNALS:
    void conectado();
    void desconectado();
    void erro(const QString &mensagem);
    void mensagem(const QString &origem, const QString &ns, const QJsonObject &json);

private:
    void lerDados();
    void tratar(const QByteArray &protobuf);

    QSslSocket m_sock;
    QByteArray m_buffer;
    QTimer m_batimento;
    QTimer m_prazo; // derruba a conexão se o aparelho parar de responder
};
