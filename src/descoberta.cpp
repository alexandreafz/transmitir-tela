// descoberta.cpp - ver descoberta.h
#include "descoberta.h"

#include <QHostInfo>
#include <kdnssd/servicebrowser.h>

#include "miracast.h"

Descoberta::Descoberta(QObject *parent)
    : QObject(parent)
{
}

Descoberta::~Descoberta() = default;

void Descoberta::iniciar()
{
    if (!m_cast) {
        m_cast = new KDNSSD::ServiceBrowser(QStringLiteral("_googlecast._tcp"), true);
        m_cast->setParent(this);
        connect(m_cast, &KDNSSD::ServiceBrowser::serviceAdded, this, &Descoberta::aoServico);
        connect(m_cast, &KDNSSD::ServiceBrowser::serviceRemoved, this, &Descoberta::aoServicoRemovido);
        m_cast->startBrowse();
    }
    if (!m_miracast) {
        m_miracast = new DescobertaMiracast(this);
        connect(m_miracast, &DescobertaMiracast::encontrado, this, &Descoberta::atualizar);
        connect(m_miracast, &DescobertaMiracast::perdido, this, [this](const QString &id) { remover(Aparelho::Tipo::Miracast, id); });
        m_miracast->iniciar();
    }
}

void Descoberta::buscarMiracast()
{
    if (m_miracast)
        m_miracast->buscar();
}

bool Descoberta::miracastDisponivel() const
{
    return m_miracast && m_miracast->disponivel();
}

void Descoberta::aoServico(KDNSSD::RemoteService::Ptr s)
{
    const auto txt = s->textData();
    Aparelho a;
    a.tipo = Aparelho::Tipo::Cast;
    a.id = QString::fromUtf8(txt.value(QStringLiteral("id")));
    if (a.id.isEmpty())
        a.id = s->serviceName();
    a.nome = QString::fromUtf8(txt.value(QStringLiteral("fn")));
    if (a.nome.isEmpty())
        a.nome = s->serviceName();
    a.modelo = QString::fromUtf8(txt.value(QStringLiteral("md")));
    a.porta = quint16(s->port());
    const QString nomeHost = s->hostName();

    // Grupos de alto-falantes ("Google Cast Group") e caixas de som não têm tela.
    // O campo "ca" (capacidades) tem o bit 0x01 para vídeo.
    const int capacidades = txt.value(QStringLiteral("ca")).toInt();
    if (capacidades && !(capacidades & 0x01))
        return;

    QHostInfo::lookupHost(nomeHost, this, [this, a, nomeHost](const QHostInfo &info) mutable {
        for (const QHostAddress &ip : info.addresses())
            if (ip.protocol() == QAbstractSocket::IPv4Protocol) {
                a.host = ip.toString();
                break;
            }
        if (a.host.isEmpty()) {
            const QHostAddress ip = KDNSSD::ServiceBrowser::resolveHostName(nomeHost);
            if (ip.isNull())
                return;
            a.host = ip.toString();
        }
        atualizar(a);
    });
}

void Descoberta::aoServicoRemovido(KDNSSD::RemoteService::Ptr s)
{
    const QString id = QString::fromUtf8(s->textData().value(QStringLiteral("id")));
    remover(Aparelho::Tipo::Cast, id.isEmpty() ? s->serviceName() : id);
}

void Descoberta::atualizar(const Aparelho &a)
{
    for (Aparelho &x : m_aparelhos)
        if (x == a) {
            x = a;
            Q_EMIT mudou();
            return;
        }
    m_aparelhos.append(a);
    std::sort(m_aparelhos.begin(), m_aparelhos.end(), [](const Aparelho &x, const Aparelho &y) {
        return x.nome.localeAwareCompare(y.nome) < 0;
    });
    Q_EMIT mudou();
}

void Descoberta::remover(Aparelho::Tipo tipo, const QString &id)
{
    const auto n = m_aparelhos.removeIf([&](const Aparelho &a) { return a.tipo == tipo && a.id == id; });
    if (n)
        Q_EMIT mudou();
}
