// janela.h - janela principal: TVs encontradas, configurações, ajuda (inclusive firewall) e sobre.
#pragma once

#include <QWidget>

#include "configuracoes.h"
#include "transmissao.h"

class QListWidget;
class QPushButton;
class QLabel;
class QTabWidget;
class QComboBox;
class QSpinBox;
class QSlider;
class QCheckBox;
class QRadioButton;
class Descoberta;

class Janela : public QWidget {
    Q_OBJECT
public:
    Janela(Descoberta *descoberta, Transmissao *transmissao, Preferencias *prefs, QWidget *parent = nullptr);

    enum Aba { AbaTvs, AbaConfig, AbaAjuda, AbaSobre };
    void mostrar(Aba aba = AbaTvs);
    void atualizarEstado();
    /** Grava cada aba como PNG em `pasta` (capturas do README). */
    void capturar(const QString &pasta);

Q_SIGNALS:
    void transmitirPara(const Aparelho &a);
    void pararPedido();
    void prefsMudaram();

protected:
    void closeEvent(QCloseEvent *e) override;
    void changeEvent(QEvent *e) override;

private:
    QWidget *criarAbaTvs();
    QWidget *criarAbaConfig();
    QWidget *criarAbaAjuda();
    QWidget *criarAbaSobre();
    void preencherLista();
    void carregarConfig();
    void salvarConfig();

    Descoberta *m_descoberta;
    Transmissao *m_transmissao;
    Preferencias *m_prefs;
    QTabWidget *m_abas = nullptr;
    QListWidget *m_lista = nullptr;
    QPushButton *m_botaoTransmitir = nullptr;
    QPushButton *m_botaoParar = nullptr;
    QPushButton *m_botaoProcurar = nullptr;
    QLabel *m_estado = nullptr;
    // configurações
    QRadioButton *m_modoVirtual = nullptr;
    QRadioButton *m_modoEspelho = nullptr;
    QComboBox *m_telaEspelho = nullptr;
    QComboBox *m_resolucao = nullptr;
    QComboBox *m_escala = nullptr;
    QComboBox *m_fps = nullptr;
    QSlider *m_qualidade = nullptr;
    QSpinBox *m_bitrate = nullptr;
    QSpinBox *m_atraso = nullptr;
    QCheckBox *m_audio = nullptr;
    QCheckBox *m_audioPadrao = nullptr;
    QCheckBox *m_impedir = nullptr;
    QCheckBox *m_reconectar = nullptr;
    QCheckBox *m_conectarUltima = nullptr;
    bool m_carregando = false;
};
