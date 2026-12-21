// bandeja.cpp - ver bandeja.h
#include "bandeja.h"

#include <KNotification>
#include <KStatusNotifierItem>
#include <QActionGroup>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QSvgRenderer>
#include <QTimer>

#include "descoberta.h"
#include "janela.h"
#include "traducao.h"

namespace {
const QStringList kTiposIcone = {QStringLiteral("simbolico"), QStringLiteral("claro"), QStringLiteral("escuro"), QStringLiteral("logo")};
}

Bandeja::Bandeja(QObject *parent)
    : QObject(parent)
    , m_prefs(Preferencias::carregar())
{
    m_descoberta = new Descoberta(this);
    m_transmissao = new Transmissao(this);

    m_sni = new KStatusNotifierItem(QStringLiteral("transmitir-tela"), this);
    m_sni->setTitle(T("Transmitir Tela"));
    m_sni->setCategory(KStatusNotifierItem::Hardware);
    m_sni->setStatus(KStatusNotifierItem::Active);
    m_sni->setStandardActionsEnabled(false);
    connect(m_sni, &KStatusNotifierItem::activateRequested, this, [this](bool, const QPoint &) {
        if (m_janela && m_janela->isVisible() && m_janela->isActiveWindow())
            m_janela->hide();
        else if (m_janela)
            m_janela->mostrar();
    });

    connect(m_transmissao, &Transmissao::estadoMudou, this, [this](Transmissao::Estado e) {
        redesenhar();
        atualizarMenuTvs();
        if (e == Transmissao::Estado::Transmitindo && m_transmissao->aparelho().id != m_prefs.ultimaTvId) {
            m_prefs.ultimaTvId = m_transmissao->aparelho().id;
            m_prefs.ultimaTvNome = m_transmissao->aparelho().nome;
            m_prefs.salvar();
        }
        if (e == Transmissao::Estado::Transmitindo)
            notificar(QStringLiteral("transmitindo"), T("Transmitindo"), T("A tela está indo para %1.").arg(m_transmissao->aparelho().nome));
    });
    connect(m_transmissao, &Transmissao::aviso, this, [this](const QString &t, const QString &x) { notificar(QStringLiteral("aviso"), t, x); });
    connect(m_transmissao, &Transmissao::erro, this, [this](const QString &x) { notificar(QStringLiteral("erro"), T("Transmitir Tela"), x); });
    connect(m_descoberta, &Descoberta::mudou, this, [this] {
        atualizarMenuTvs();
        tentarUltima();
    });

    // A dica da bandeja mostra quadros/reenvios/atraso enquanto transmite.
    auto *dica = new QTimer(this);
    connect(dica, &QTimer::timeout, this, [this] {
        if (m_transmissao->estado() != Transmissao::Estado::Parada)
            redesenhar();
    });
    dica->start(2000);

    qApp->installEventFilter(this); // troca de tema → redesenha o simbólico
}

Bandeja::~Bandeja()
{
    m_transmissao->pararPor(QStringLiteral("programa fechado"));
    delete m_janela;
}

void Bandeja::iniciar(bool mostrarJanela)
{
    m_janela = new Janela(m_descoberta, m_transmissao, &m_prefs);
    connect(m_janela, &Janela::transmitirPara, this, &Bandeja::transmitir);
    connect(m_janela, &Janela::pararPedido, m_transmissao, [this] { m_transmissao->pararPor(QStringLiteral("botão Parar da janela")); });
    montarMenu();
    redesenhar();
    m_descoberta->iniciar();
    if (mostrarJanela)
        m_janela->mostrar();
}

void Bandeja::transmitir(const Aparelho &a)
{
    if (m_transmissao->estado() != Transmissao::Estado::Parada && m_transmissao->aparelho() == a) {
        m_transmissao->pararPor(QStringLiteral("TV já em uso clicada de novo (Transmitir ou menu)"));
        return;
    }
    m_transmissao->iniciar(a, m_prefs.opcoes);
}

void Bandeja::mostrarJanela()
{
    if (m_janela)
        m_janela->mostrar();
}

void Bandeja::capturar(const QString &pasta)
{
    QDir().mkpath(pasta);
    m_janela->capturar(pasta);
    redesenhar();
    const QIcon ic = m_sni->overlayIconPixmap().isNull() ? QIcon(desenharBase(64)) : m_sni->overlayIconPixmap();
    ic.pixmap(64, 64).save(pasta + QStringLiteral("/bandeja.png"));
    m_menu->adjustSize();
    m_menu->grab().save(pasta + QStringLiteral("/menu.png"));
}

void Bandeja::tentarUltima()
{
    if (m_ultimaTentada || !m_prefs.conectarUltimaAoIniciar || m_prefs.ultimaTvId.isEmpty())
        return;
    for (const Aparelho &a : m_descoberta->aparelhos())
        if (a.id == m_prefs.ultimaTvId) {
            m_ultimaTentada = true;
            if (m_transmissao->estado() == Transmissao::Estado::Parada)
                transmitir(a);
            return;
        }
}

// ------------------------------------------------------------------ menu
void Bandeja::montarMenu()
{
    m_menu = new QMenu;
    m_acaoEstado = m_menu->addAction(T("Nada sendo transmitido"));
    m_acaoEstado->setEnabled(false);
    m_menu->addSeparator();
    m_menuTvs = m_menu->addMenu(QIcon::fromTheme(QStringLiteral("video-television")), T("Transmitir para"));
    m_acaoParar = m_menu->addAction(QIcon::fromTheme(QStringLiteral("media-playback-stop")), T("Parar transmissão"), m_transmissao, [this] { m_transmissao->pararPor(QStringLiteral("Parar transmissão, no menu da bandeja")); });
    m_menu->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), T("Procurar TVs Miracast"), m_descoberta, &Descoberta::buscarMiracast);
    m_menu->addSeparator();
    m_menu->addAction(QIcon::fromTheme(QStringLiteral("window-new")), T("Abrir"), this, [this] { m_janela->mostrar(); });
    m_menu->addAction(QIcon::fromTheme(QStringLiteral("configure")), T("Configurações…"), this, [this] { m_janela->mostrar(Janela::AbaConfig); });
    m_menu->addAction(QIcon::fromTheme(QStringLiteral("preferences-desktop-display")), T("Configurar telas…"), this, [] {
        QProcess::startDetached(QStringLiteral("systemsettings"), {QStringLiteral("kcm_kscreen")});
    });

    // Ícone da bandeja
    QMenu *menuIcone = m_menu->addMenu(QIcon::fromTheme(QStringLiteral("preferences-desktop-icons")), T("Ícone da bandeja"));
    auto *grupo = new QActionGroup(this);
    const QList<QPair<QString, QString>> tipos = {
        {QStringLiteral("simbolico"), T("Simbólico (cor do tema)")},
        {QStringLiteral("claro"), T("Simbólico claro (painel escuro)")},
        {QStringLiteral("escuro"), T("Simbólico escuro (painel claro)")},
        {QStringLiteral("logo"), T("Logo colorido")},
    };
    for (const auto &[tipo, nome] : tipos) {
        QAction *a = menuIcone->addAction(nome);
        a->setCheckable(true);
        a->setChecked(m_prefs.iconeTipo == tipo);
        grupo->addAction(a);
        connect(a, &QAction::triggered, this, [this, tipo] { escolherIcone(tipo); });
    }
    menuIcone->addSeparator();
    m_acaoIconeArquivo = menuIcone->addAction(T("Escolher arquivo…"));
    m_acaoIconeArquivo->setCheckable(true);
    m_acaoIconeArquivo->setChecked(m_prefs.iconeTipo == QLatin1String("arquivo"));
    if (!m_prefs.iconeArquivo.isEmpty())
        m_acaoIconeArquivo->setToolTip(m_prefs.iconeArquivo);
    grupo->addAction(m_acaoIconeArquivo);
    connect(m_acaoIconeArquivo, &QAction::triggered, this, [this] { escolherIcone(QStringLiteral("arquivo")); });
    menuIcone->setToolTipsVisible(true);

    // Janela
    QMenu *menuJanela = m_menu->addMenu(QIcon::fromTheme(QStringLiteral("window")), T("Janela"));
    auto alternar = [this, menuJanela](const QString &texto, bool Preferencias::*campo) {
        QAction *a = menuJanela->addAction(texto);
        a->setCheckable(true);
        a->setChecked(m_prefs.*campo);
        connect(a, &QAction::toggled, this, [this, campo](bool v) {
            m_prefs.*campo = v;
            m_prefs.salvar();
        });
    };
    alternar(T("Fechar para a bandeja"), &Preferencias::fecharParaBandeja);
    alternar(T("Minimizar para a bandeja"), &Preferencias::minimizarParaBandeja);
    alternar(T("Iniciar oculto na bandeja"), &Preferencias::iniciarOculto);
    QAction *autostart = menuJanela->addAction(T("Iniciar com o sistema"));
    autostart->setCheckable(true);
    autostart->setChecked(autostartLigado());
    connect(autostart, &QAction::toggled, this, [autostart](bool v) {
        if (!ligarAutostart(v)) {
            QMessageBox::warning(nullptr, T("Transmitir Tela"), T("Não foi possível criar %1").arg(arquivoAutostart()));
            const QSignalBlocker b(autostart);
            autostart->setChecked(!v);
        }
    });

    m_menu->addSeparator();
    m_menu->addAction(QIcon::fromTheme(QStringLiteral("help-contents")), T("Ajuda (inclui o firewall)…"), this, [this] { m_janela->mostrar(Janela::AbaAjuda); });
    m_menu->addAction(QIcon::fromTheme(QStringLiteral("help-about")), T("Sobre"), this, [this] { m_janela->mostrar(Janela::AbaSobre); });
    m_menu->addAction(QIcon::fromTheme(QStringLiteral("application-exit")), T("Sair"), qApp, &QApplication::quit);

    m_sni->setContextMenu(m_menu);
    atualizarMenuTvs();
}

void Bandeja::atualizarMenuTvs()
{
    if (!m_menuTvs)
        return;
    m_menuTvs->clear();
    const bool ativa = m_transmissao->estado() != Transmissao::Estado::Parada;
    for (const Aparelho &a : m_descoberta->aparelhos()) {
        const QString protocolo = a.tipo == Aparelho::Tipo::Cast ? QStringLiteral("Cast") : QStringLiteral("Miracast");
        QAction *ac = m_menuTvs->addAction(QIcon::fromTheme(QStringLiteral("video-television")), QStringLiteral("%1 (%2)").arg(a.nome, protocolo));
        ac->setCheckable(true);
        ac->setChecked(ativa && m_transmissao->aparelho() == a);
        connect(ac, &QAction::triggered, this, [this, a] { transmitir(a); });
    }
    if (m_menuTvs->isEmpty())
        m_menuTvs->addAction(T("Procurando TVs…"))->setEnabled(false);
    m_acaoParar->setEnabled(ativa);
}

// ------------------------------------------------------------------ ícone
QPixmap Bandeja::desenharBase(int lado) const
{
    QPixmap px(lado, lado);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const qreal margem = lado * 0.09;
    const QRectF area(margem, margem, lado - 2 * margem, lado - 2 * margem);

    if (m_prefs.iconeTipo == QLatin1String("arquivo") && !m_prefs.iconeArquivo.isEmpty()) {
        const QIcon ic(m_prefs.iconeArquivo);
        if (!ic.isNull()) {
            const QPixmap img = ic.pixmap(256, 256);
            const QSizeF tam = QSizeF(img.size()).scaled(area.size(), Qt::KeepAspectRatio);
            p.drawPixmap(QRectF(area.center() - QPointF(tam.width() / 2, tam.height() / 2), tam), img, img.rect());
            return px;
        }
    }
    if (m_prefs.iconeTipo == QLatin1String("logo")) {
        QSvgRenderer svg(QStringLiteral(":/transmitir-tela.svg"));
        svg.render(&p, area);
        return px;
    }
    QColor cor = qApp->palette().color(QPalette::WindowText);
    if (m_prefs.iconeTipo == QLatin1String("claro"))
        cor = QColor(QStringLiteral("#fcfcfc"));
    else if (m_prefs.iconeTipo == QLatin1String("escuro"))
        cor = QColor(QStringLiteral("#232629"));
    QFile f(QStringLiteral(":/bandeja.svg"));
    f.open(QIODevice::ReadOnly);
    QByteArray dados = f.readAll();
    dados.replace("#232629", cor.name().toLatin1());
    QSvgRenderer svg(dados);
    svg.render(&p, area);
    return px;
}

void Bandeja::redesenhar()
{
    const auto e = m_transmissao->estado();
    const int lado = 64;
    QPixmap px(lado, lado);
    px.fill(Qt::transparent);
    {
        QPainter p(&px);
        p.setRenderHint(QPainter::Antialiasing);
        p.drawPixmap(0, 0, desenharBase(lado));
        if (e != Transmissao::Estado::Parada) {
            // bolinha discreta no canto inferior direito: vermelha = no ar, laranja = (re)conectando
            const qreal d = 24;
            const QRectF r(lado - d - 1, lado - d - 1, d, d);
            p.setPen(QPen(qApp->palette().color(QPalette::Window), 2));
            p.setBrush(QColor(e == Transmissao::Estado::Transmitindo ? QStringLiteral("#e53935") : QStringLiteral("#f67400")));
            p.drawEllipse(r);
        }
    }
    m_sni->setIconByPixmap(QIcon(px));
    const QString resumo = m_transmissao->resumo();
    m_sni->setToolTip(QIcon(px), T("Transmitir Tela"), resumo);
    if (m_acaoEstado)
        m_acaoEstado->setText(resumo.section(QLatin1Char('\n'), 0, 0));
    if (m_janela)
        m_janela->atualizarEstado();
}

void Bandeja::escolherIcone(const QString &tipo)
{
    if (tipo == QLatin1String("arquivo")) {
        const QString arq = QFileDialog::getOpenFileName(
            nullptr, T("Ícone da bandeja"),
            m_prefs.iconeArquivo.isEmpty() ? QDir::homePath() : QFileInfo(m_prefs.iconeArquivo).absolutePath(),
            T("Imagens (*.svg *.svgz *.png *.jpg *.jpeg *.ico *.xpm *.bmp *.webp)"));
        if (arq.isEmpty() || QIcon(arq).isNull()) {
            // cancelou ou imagem inválida: volta a marcar a opção que estava
            const auto acoes = m_acaoIconeArquivo->actionGroup()->actions();
            const int i = int(kTiposIcone.indexOf(m_prefs.iconeTipo));
            if (i >= 0)
                acoes.at(i)->setChecked(true);
            else
                m_acaoIconeArquivo->setChecked(true);
            if (!arq.isEmpty())
                QMessageBox::warning(nullptr, T("Transmitir Tela"), T("Não foi possível abrir a imagem %1").arg(arq));
            return;
        }
        m_prefs.iconeArquivo = arq;
        m_acaoIconeArquivo->setToolTip(arq);
    }
    m_prefs.iconeTipo = tipo;
    m_prefs.salvar();
    redesenhar();
}

bool Bandeja::eventFilter(QObject *obj, QEvent *e)
{
    if (obj == qApp && e->type() == QEvent::ApplicationPaletteChange && m_prefs.iconeTipo == QLatin1String("simbolico"))
        QTimer::singleShot(0, this, &Bandeja::redesenhar);
    return QObject::eventFilter(obj, e);
}

void Bandeja::notificar(const QString &evento, const QString &titulo, const QString &texto)
{
    auto *n = new KNotification(evento);
    n->setComponentName(QStringLiteral("transmitir-tela"));
    n->setTitle(titulo);
    n->setText(texto);
    n->setIconName(QStringLiteral("transmitir-tela"));
    n->sendEvent();
}
