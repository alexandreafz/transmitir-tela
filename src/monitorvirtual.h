// monitorvirtual.h - pede ao KWin uma tela para transmitir, via protocolo Wayland
// zkde_screencast_unstable_v1 (o mesmo do krfb-virtualmonitor e do Spectacle).
//
//  * Monitor virtual: o KWin cria uma saída nova, que aparece em Configurações do
//    sistema → Telas como um monitor ligado por cabo (dá para posicionar, estender,
//    espelhar, mudar escala; o KScreen guarda o layout pelo nome da saída).
//  * Espelhar: transmite uma tela já existente.
// Em ambos os casos o KWin devolve um nó PipeWire com a imagem.
//
// O KWin só libera esse protocolo para programas cujo .desktop instalado declare
// X-KDE-Wayland-Interfaces=zkde_screencast_unstable_v1 (ver packaging/).
#pragma once

#include <QObject>
#include <QSize>
#include <memory>

class QScreen;
class ScreencastPrivado;
class FluxoTelaPrivado;

class MonitorVirtual : public QObject {
    Q_OBJECT
public:
    explicit MonitorVirtual(QObject *parent = nullptr);
    ~MonitorVirtual() override;

    /** O compositor oferece o protocolo (Plasma em Wayland, programa autorizado)? */
    bool disponivel() const;

    /** Cria um monitor virtual. `nome` identifica a saída (o layout fica salvo por ele). */
    void criarVirtual(const QString &nome, const QString &descricao, const QSize &tamanho, qreal escala);
    /** Transmite uma tela existente (modo espelho). */
    void espelhar(QScreen *tela);
    void parar();

    uint noPipeWire() const { return m_no; }

Q_SIGNALS:
    void pronto(uint noPipeWire);
    void falhou(const QString &motivo);
    void fechado();

private:
    friend class FluxoTelaPrivado;
    std::unique_ptr<ScreencastPrivado> m_sc;
    std::unique_ptr<FluxoTelaPrivado> m_fluxo;
    uint m_no = 0;
};
