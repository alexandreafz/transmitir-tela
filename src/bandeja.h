// bandeja.h - ícone na bandeja do Plasma (KStatusNotifierItem) e cérebro do programa.
//
// Segue o padrão dos apps de bandeja (pb-qt, nchat-qt): ícone simbólico discreto na
// cor do tema (margem de 9%), menu "Ícone da bandeja" (simbólico/claro/escuro/logo/
// arquivo), bolinha discreta quando está transmitindo, e o submenu "Janela"
// (fechar/minimizar para a bandeja, iniciar oculto, iniciar com o sistema).
#pragma once

#include <QObject>
#include <QPointer>

#include "configuracoes.h"
#include "transmissao.h"

class KStatusNotifierItem;
class QMenu;
class QAction;
class Descoberta;
class Janela;

class Bandeja : public QObject {
    Q_OBJECT
public:
    explicit Bandeja(QObject *parent = nullptr);
    ~Bandeja() override;

    void iniciar(bool mostrarJanela);
    void transmitir(const Aparelho &a);
    void mostrarJanela();
    void capturar(const QString &pasta);

protected:
    bool eventFilter(QObject *obj, QEvent *e) override;

private:
    void montarMenu();
    void atualizarMenuTvs();
    void redesenhar();
    QPixmap desenharBase(int lado) const;
    void escolherIcone(const QString &tipo);
    void notificar(const QString &evento, const QString &titulo, const QString &texto);
    void tentarUltima();

    Preferencias m_prefs;
    Descoberta *m_descoberta = nullptr;
    Transmissao *m_transmissao = nullptr;
    KStatusNotifierItem *m_sni = nullptr;
    QMenu *m_menu = nullptr;
    QMenu *m_menuTvs = nullptr;
    QAction *m_acaoEstado = nullptr;
    QAction *m_acaoParar = nullptr;
    QAction *m_acaoIconeArquivo = nullptr;
    QPointer<Janela> m_janela;
    bool m_ultimaTentada = false;
};
