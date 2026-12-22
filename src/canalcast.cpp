// canalcast.cpp - ver canalcast.h
#include "canalcast.h"
#include "registro.h"

#include <QJsonDocument>
#include <QSslConfiguration>
#include <QtEndian>

#include "traducao.h"

namespace {

void varint(QByteArray &out, quint64 v)
{
    do {
        quint8 b = v & 0x7F;
        v >>= 7;
        out.append(char(b | (v ? 0x80 : 0)));
    } while (v);
}

void campoTexto(QByteArray &out, int numero, const QByteArray &texto)
{
    varint(out, (quint64(numero) << 3) | 2);
    varint(out, texto.size());
    out.append(texto);
}

void campoInteiro(QByteArray &out, int numero, quint64 v)
{
    varint(out, quint64(numero) << 3);
    varint(out, v);
}

bool lerVarint(const QByteArray &d, int &i, quint64 &v)
{
    v = 0;
    for (int s = 0; s < 64 && i < d.size(); s += 7) {
        const quint8 b = quint8(d[i++]);
        v |= quint64(b & 0x7F) << s;
        if (!(b & 0x80))
            return true;
    }
    return false;
}

} // namespace

CanalCast::CanalCast(QObject *parent)
    : QObject(parent)
{
    // Os aparelhos Cast usam certificado autoassinado; como o gnome-network-displays,
    // não validamos a cadeia (a autenticação de aparelho Cast é opcional para o emissor).
    QSslConfiguration cfg = m_sock.sslConfiguration();
    cfg.setPeerVerifyMode(QSslSocket::VerifyNone);
    m_sock.setSslConfiguration(cfg);

    connect(&m_sock, &QSslSocket::encrypted, this, [this] {
        conectarDestino(QStringLiteral("receiver-0"));
        m_batimento.start();
        m_prazo.start();
        Q_EMIT conectado();
    });
    connect(&m_sock, &QSslSocket::readyRead, this, &CanalCast::lerDados);
    connect(&m_sock, &QSslSocket::disconnected, this, [this] {
        m_batimento.stop();
        m_prazo.stop();
        Registro::escrever(QStringLiteral("canal Cast: desconectado"));
        Q_EMIT desconectado();
    });
    connect(&m_sock, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        Registro::escrever(QStringLiteral("canal Cast: erro: %1").arg(m_sock.errorString()));
        Q_EMIT erro(m_sock.errorString());
    });
    connect(&m_sock, &QSslSocket::sslErrors, this, [this](const QList<QSslError> &) {
        m_sock.ignoreSslErrors();
    });

    m_batimento.setInterval(5000);
    connect(&m_batimento, &QTimer::timeout, this, [this] {
        enviar(QStringLiteral("receiver-0"), QString::fromLatin1(Ns::Batimento), {{QStringLiteral("type"), QStringLiteral("PING")}});
    });
    m_prazo.setInterval(20000);
    m_prazo.setSingleShot(true);
    connect(&m_prazo, &QTimer::timeout, this, [this] {
        Registro::escrever(QStringLiteral("canal Cast: 20 s sem resposta (nem PONG)"));
        Q_EMIT erro(T("O aparelho parou de responder."));
        m_sock.abort();
    });
}

CanalCast::~CanalCast()
{
    m_sock.abort();
}

void CanalCast::conectar(const QString &host, quint16 porta)
{
    m_buffer.clear();
    m_sock.connectToHostEncrypted(host, porta);
}

void CanalCast::fechar()
{
    if (m_sock.state() == QAbstractSocket::ConnectedState) {
        m_sock.flush();
        m_sock.disconnectFromHost();
    } else {
        m_sock.abort();
    }
}

bool CanalCast::aberto() const
{
    return m_sock.state() == QAbstractSocket::ConnectedState && m_sock.isEncrypted();
}

void CanalCast::conectarDestino(const QString &destino)
{
    enviar(destino, QString::fromLatin1(Ns::Conexao),
           {{QStringLiteral("type"), QStringLiteral("CONNECT")},
            {QStringLiteral("userAgent"), QStringLiteral("transmitir-tela/" VERSAO)}});
}

void CanalCast::enviar(const QString &destino, const QString &ns, const QJsonObject &json)
{
    if (!aberto())
        return;
    QByteArray msg;
    campoInteiro(msg, 1, 0); // protocol_version = CASTV2_1_0
    campoTexto(msg, 2, origem().toUtf8());
    campoTexto(msg, 3, destino.toUtf8());
    campoTexto(msg, 4, ns.toUtf8());
    campoInteiro(msg, 5, 0); // payload_type = STRING
    campoTexto(msg, 6, QJsonDocument(json).toJson(QJsonDocument::Compact));

    QByteArray quadro(4, Qt::Uninitialized);
    qToBigEndian<quint32>(msg.size(), quadro.data());
    quadro.append(msg);
    m_sock.write(quadro);

    if (qEnvironmentVariableIsSet("TRANSMITIR_DEBUG") && ns != QLatin1String(Ns::Batimento))
        qDebug().noquote() << ">>" << destino << ns << QJsonDocument(json).toJson(QJsonDocument::Compact);
}

void CanalCast::lerDados()
{
    m_buffer.append(m_sock.readAll());
    while (m_buffer.size() >= 4) {
        const quint32 tam = qFromBigEndian<quint32>(m_buffer.constData());
        if (tam > 1024 * 1024) { // nada legítimo chega perto disso
            Q_EMIT erro(T("Resposta inválida do aparelho."));
            m_sock.abort();
            return;
        }
        if (m_buffer.size() < int(4 + tam))
            return;
        tratar(m_buffer.mid(4, tam));
        m_buffer.remove(0, 4 + tam);
    }
}

void CanalCast::tratar(const QByteArray &d)
{
    m_prazo.start(); // qualquer mensagem prova que o aparelho está vivo
    QString origem, ns;
    QByteArray carga;
    int i = 0;
    while (i < d.size()) {
        quint64 chave;
        if (!lerVarint(d, i, chave))
            return;
        const int numero = int(chave >> 3);
        const int tipo = int(chave & 7);
        if (tipo == 0) {
            quint64 v;
            if (!lerVarint(d, i, v))
                return;
        } else if (tipo == 2) {
            quint64 tam;
            // Comparar sem sinal: um tamanho enorme viraria negativo e faria `i` voltar (laço sem fim).
            if (!lerVarint(d, i, tam) || tam > quint64(d.size() - i))
                return;
            const QByteArray valor = d.mid(i, int(tam));
            i += int(tam);
            if (numero == 2)
                origem = QString::fromUtf8(valor);
            else if (numero == 4)
                ns = QString::fromUtf8(valor);
            else if (numero == 6)
                carga = valor;
        } else {
            return; // tipo que a CastMessage não usa
        }
    }

    const QJsonObject json = QJsonDocument::fromJson(carga).object();
    if (ns == QLatin1String(Ns::Batimento)) {
        if (json.value(QStringLiteral("type")).toString() == QLatin1String("PING"))
            enviar(origem, ns, {{QStringLiteral("type"), QStringLiteral("PONG")}});
        return;
    }
    if (qEnvironmentVariableIsSet("TRANSMITIR_DEBUG"))
        qDebug().noquote() << "<<" << origem << ns << carga.left(800);
    Registro::escrever(QStringLiteral("TV disse: %1 %2").arg(ns.section(u'.', -1), json.value(QStringLiteral("type")).toString()));
    // O estado do receptor e o fechamento dizem por que a TV encerrou (outro app, tempo, usuário...).
    const QString tipoMsg = json.value(QStringLiteral("type")).toString();
    if (tipoMsg == QLatin1String("RECEIVER_STATUS") || tipoMsg == QLatin1String("CLOSE"))
        Registro::escrever(QStringLiteral("  detalhe: %1").arg(QString::fromUtf8(carga.left(900))));
    else if (tipoMsg == QLatin1String("ANSWER")) // o que o receptor aceitou (formato, limites)
        Registro::escrever(QStringLiteral("  detalhe: %1").arg(QString::fromUtf8(carga.left(3000))));
    Q_EMIT mensagem(origem, ns, json);
}
