// descoberta.h - encontra TVs na rede.
//  * Google Cast (Chromecast, Android TV, Google TV): DNS-SD _googlecast._tcp via
//    KDNSSD (Avahi), como o nd-cc-provider do gnome-network-displays.
//  * Miracast (Samsung, LG e outras): pares Wi-Fi Direct anunciados pelo
//    NetworkManager com WFD IEs de "sink" (ver miracast.h).
#pragma once

#include <QList>
#include <QObject>
#include <QTimer>
#include <kdnssd/remoteservice.h>

#include "transmissao.h"

namespace KDNSSD {
class ServiceBrowser;
}
class DescobertaMiracast;

class Descoberta : public QObject {
    Q_OBJECT
public:
    explicit Descoberta(QObject *parent = nullptr);
    ~Descoberta() override;

    void iniciar();
    QList<Aparelho> aparelhos() const { return m_aparelhos; }
    /** Procura Miracast de novo (a busca Wi-Fi Direct tem prazo). */
    void buscarMiracast();
    bool miracastDisponivel() const;

Q_SIGNALS:
    void mudou();

private:
    void aoServico(KDNSSD::RemoteService::Ptr s);
    void aoServicoRemovido(KDNSSD::RemoteService::Ptr s);
    void atualizar(const Aparelho &a);
    void remover(Aparelho::Tipo tipo, const QString &id);

    KDNSSD::ServiceBrowser *m_cast = nullptr;
    DescobertaMiracast *m_miracast = nullptr;
    QList<Aparelho> m_aparelhos;
};
