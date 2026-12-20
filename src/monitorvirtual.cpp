// monitorvirtual.cpp - ver monitorvirtual.h
#include "monitorvirtual.h"

#include <QGuiApplication>
#include <QScreen>
#include <QWaylandClientExtensionTemplate>

#include "qwayland-zkde-screencast-unstable-v1.h"
#include "traducao.h"

class ScreencastPrivado : public QWaylandClientExtensionTemplate<ScreencastPrivado>, public QtWayland::zkde_screencast_unstable_v1
{
public:
    ScreencastPrivado()
        : QWaylandClientExtensionTemplate<ScreencastPrivado>(4)
    {
        initialize();
    }
    ~ScreencastPrivado() override
    {
        if (isActive())
            destroy();
    }
};

class FluxoTelaPrivado : public QtWayland::zkde_screencast_stream_unstable_v1
{
public:
    explicit FluxoTelaPrivado(MonitorVirtual *dono)
        : m_dono(dono)
    {
    }
    ~FluxoTelaPrivado() override
    {
        if (isInitialized())
            close();
    }

protected:
    void zkde_screencast_stream_unstable_v1_created(uint32_t no) override
    {
        m_dono->m_no = no;
        Q_EMIT m_dono->pronto(no);
    }
    void zkde_screencast_stream_unstable_v1_failed(const QString &erro) override
    {
        Q_EMIT m_dono->falhou(erro);
    }
    void zkde_screencast_stream_unstable_v1_closed() override
    {
        Q_EMIT m_dono->fechado();
    }

private:
    MonitorVirtual *m_dono;
};

MonitorVirtual::MonitorVirtual(QObject *parent)
    : QObject(parent)
    , m_sc(std::make_unique<ScreencastPrivado>())
{
}

MonitorVirtual::~MonitorVirtual()
{
    parar();
}

bool MonitorVirtual::disponivel() const
{
    return m_sc && m_sc->isActive();
}

void MonitorVirtual::criarVirtual(const QString &nome, const QString &descricao, const QSize &tamanho, qreal escala)
{
    parar();
    if (!disponivel()) {
        Q_EMIT falhou(T("O KWin não liberou a criação de telas virtuais (precisa do Plasma em Wayland e do programa instalado)."));
        return;
    }
    m_fluxo = std::make_unique<FluxoTelaPrivado>(this);
    const auto ponteiro = QtWayland::zkde_screencast_unstable_v1::pointer_embedded;
    if (m_sc->QtWayland::zkde_screencast_unstable_v1::version() >= 4)
        m_fluxo->init(m_sc->stream_virtual_output_with_description(nome, descricao, tamanho.width(), tamanho.height(),
                                                                   wl_fixed_from_double(escala), ponteiro));
    else
        m_fluxo->init(m_sc->stream_virtual_output(nome, tamanho.width(), tamanho.height(), wl_fixed_from_double(escala), ponteiro));
}

void MonitorVirtual::espelhar(QScreen *tela)
{
    parar();
    if (!disponivel() || !tela) {
        Q_EMIT falhou(T("O KWin não liberou a captura de tela."));
        return;
    }
    auto *wl = tela->nativeInterface<QNativeInterface::QWaylandScreen>();
    if (!wl || !wl->output()) {
        Q_EMIT falhou(T("Não foi possível identificar a tela escolhida."));
        return;
    }
    m_fluxo = std::make_unique<FluxoTelaPrivado>(this);
    m_fluxo->init(m_sc->stream_output(wl->output(), QtWayland::zkde_screencast_unstable_v1::pointer_embedded));
}

void MonitorVirtual::parar()
{
    m_fluxo.reset(); // close() avisa o KWin, que remove a tela virtual
    m_no = 0;
}
