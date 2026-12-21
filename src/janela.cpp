// janela.cpp - ver janela.h
#include "janela.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include "descoberta.h"
#include "traducao.h"

namespace {
const QString kPaginaProjeto = QStringLiteral("https://github.com/alexandreafz/transmitir-tela");
const QString kPaginaAutor = QStringLiteral("https://github.com/alexandreafz/alexandreafz");

// Comandos do ufw para o Miracast (as portas do arquivo de zona do firewalld do
// gnome-network-displays: data/P2P-WiFi-Display.xml → dhcp, dns e 7236/tcp).
QString comandosUfw()
{
    return QStringLiteral(
        "sudo ufw allow 7236/tcp comment 'Transmitir Tela: Miracast RTSP'\n"
        "sudo ufw allow 67/udp comment 'Transmitir Tela: Miracast DHCP (Wi-Fi Direct)'\n"
        "sudo ufw allow 53/udp comment 'Transmitir Tela: Miracast DNS (Wi-Fi Direct)'\n"
        "sudo ufw allow 19001/udp comment 'Transmitir Tela: Miracast RTCP'\n"
        "sudo ufw reject 9999/tcp comment 'Transmitir Tela: Miracast Samsung, recusar na hora'\n");
}
} // namespace

Janela::Janela(Descoberta *descoberta, Transmissao *transmissao, Preferencias *prefs, QWidget *parent)
    : QWidget(parent)
    , m_descoberta(descoberta)
    , m_transmissao(transmissao)
    , m_prefs(prefs)
{
    setWindowTitle(T("Transmitir Tela"));
    setWindowIcon(QIcon::fromTheme(QStringLiteral("transmitir-tela"), QIcon(QStringLiteral(":/transmitir-tela.svg"))));
    resize(620, 520);

    m_abas = new QTabWidget(this);
    m_abas->addTab(criarAbaTvs(), QIcon::fromTheme(QStringLiteral("video-television")), T("TVs"));
    m_abas->addTab(criarAbaConfig(), QIcon::fromTheme(QStringLiteral("configure")), T("Configurações"));
    m_abas->addTab(criarAbaAjuda(), QIcon::fromTheme(QStringLiteral("help-contents")), T("Ajuda"));
    m_abas->addTab(criarAbaSobre(), QIcon::fromTheme(QStringLiteral("help-about")), T("Sobre"));
    auto *l = new QVBoxLayout(this);
    l->addWidget(m_abas);

    connect(m_descoberta, &Descoberta::mudou, this, &Janela::preencherLista);
    connect(m_transmissao, &Transmissao::estadoMudou, this, &Janela::atualizarEstado);
    carregarConfig();
    preencherLista();
    atualizarEstado();
}

void Janela::mostrar(Aba aba)
{
    m_abas->setCurrentIndex(aba);
    if (isMinimized())
        showNormal();
    show();
    raise();
    activateWindow();
}

void Janela::closeEvent(QCloseEvent *e)
{
    if (m_prefs->fecharParaBandeja) {
        hide();
        e->ignore();
        return;
    }
    qApp->quit();
}

void Janela::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::WindowStateChange && isMinimized() && m_prefs->minimizarParaBandeja)
        QMetaObject::invokeMethod(this, &QWidget::hide, Qt::QueuedConnection);
    QWidget::changeEvent(e);
}

void Janela::capturar(const QString &pasta)
{
    const char *nomes[] = {"tvs", "configuracoes", "ajuda", "sobre"};
    for (int i = 0; i < m_abas->count(); ++i) {
        m_abas->setCurrentIndex(i);
        grab().save(QStringLiteral("%1/janela-%2.png").arg(pasta, QLatin1String(nomes[i])));
    }
    m_abas->setCurrentIndex(0);
}

// ------------------------------------------------------------------ TVs
QWidget *Janela::criarAbaTvs()
{
    auto *w = new QWidget;
    auto *l = new QVBoxLayout(w);
    auto *dica = new QLabel(T("TVs e aparelhos encontrados na rede. Escolha um e clique em Transmitir: "
                              "a TV vira uma tela a mais do Plasma, como um monitor ligado por cabo HDMI."));
    dica->setWordWrap(true);
    l->addWidget(dica);

    m_lista = new QListWidget;
    m_lista->setIconSize(QSize(32, 32));
    connect(m_lista, &QListWidget::itemDoubleClicked, this, [this] { m_botaoTransmitir->click(); });
    connect(m_lista, &QListWidget::currentRowChanged, this, &Janela::atualizarEstado);
    l->addWidget(m_lista, 1);

    m_estado = new QLabel;
    m_estado->setWordWrap(true);
    l->addWidget(m_estado);

    auto *b = new QHBoxLayout;
    auto *procurar = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), T("Procurar TVs Miracast"));
    procurar->setToolTip(T("Procura TVs Samsung, LG e outras com Miracast pelo Wi-Fi Direct (por 1 minuto)."));
    connect(procurar, &QPushButton::clicked, m_descoberta, &Descoberta::buscarMiracast);
    m_botaoProcurar = procurar;
    b->addWidget(procurar);
    auto *telas = new QPushButton(QIcon::fromTheme(QStringLiteral("preferences-desktop-display")), T("Configurar telas…"));
    connect(telas, &QPushButton::clicked, this, [] {
        QProcess::startDetached(QStringLiteral("systemsettings"), {QStringLiteral("kcm_kscreen")});
    });
    b->addWidget(telas);
    b->addStretch();
    m_botaoParar = new QPushButton(QIcon::fromTheme(QStringLiteral("media-playback-stop")), T("Parar"));
    connect(m_botaoParar, &QPushButton::clicked, this, &Janela::pararPedido);
    b->addWidget(m_botaoParar);
    m_botaoTransmitir = new QPushButton(QIcon::fromTheme(QStringLiteral("media-playback-start")), T("Transmitir"));
    m_botaoTransmitir->setDefault(true);
    connect(m_botaoTransmitir, &QPushButton::clicked, this, [this] {
        const int i = m_lista->currentRow();
        const auto lista = m_descoberta->aparelhos();
        if (i >= 0 && i < lista.size())
            Q_EMIT transmitirPara(lista.at(i));
    });
    b->addWidget(m_botaoTransmitir);
    l->addLayout(b);
    return w;
}

void Janela::preencherLista()
{
    const QString atual = m_lista->currentItem() ? m_lista->currentItem()->data(Qt::UserRole).toString() : m_prefs->ultimaTvId;
    m_lista->clear();
    for (const Aparelho &a : m_descoberta->aparelhos()) {
        const QString protocolo = a.tipo == Aparelho::Tipo::Cast ? QStringLiteral("Google Cast") : QStringLiteral("Miracast");
        QString detalhe = protocolo;
        if (!a.modelo.isEmpty() && a.modelo != a.nome)
            detalhe += QStringLiteral(" · ") + a.modelo;
        if (a.tipo == Aparelho::Tipo::Cast)
            detalhe += QStringLiteral(" · ") + a.host;
        auto *it = new QListWidgetItem(QIcon::fromTheme(QStringLiteral("video-television")), a.nome + QLatin1Char('\n') + detalhe);
        it->setData(Qt::UserRole, a.id);
        m_lista->addItem(it);
        if (a.id == atual)
            m_lista->setCurrentItem(it);
    }
    if (!m_lista->currentItem() && m_lista->count())
        m_lista->setCurrentRow(0);
    if (!m_lista->count()) {
        auto *it = new QListWidgetItem(T("Procurando… (a TV precisa estar ligada e na mesma rede)"));
        it->setFlags(Qt::NoItemFlags);
        m_lista->addItem(it);
    }
    atualizarEstado();
}

void Janela::atualizarEstado()
{
    const auto e = m_transmissao->estado();
    m_estado->setText(m_transmissao->resumo());
    const bool temTv = m_lista->currentItem() && (m_lista->currentItem()->flags() & Qt::ItemIsEnabled);
    m_botaoTransmitir->setEnabled(temTv);
    m_botaoParar->setEnabled(e != Transmissao::Estado::Parada);
    m_botaoProcurar->setEnabled(m_descoberta->miracastDisponivel());
}

// ------------------------------------------------------------------ Configurações
QWidget *Janela::criarAbaConfig()
{
    auto *w = new QWidget;
    auto *l = new QVBoxLayout(w);

    auto *gTela = new QGroupBox(T("Tela"));
    auto *fTela = new QFormLayout(gTela);
    m_modoVirtual = new QRadioButton(T("Tela nova (como um monitor ligado por HDMI)"));
    m_modoVirtual->setToolTip(T("A TV aparece em Configurações do sistema → Telas: dá para posicionar, estender ou espelhar, "
                                "e o Plasma guarda o arranjo."));
    m_modoEspelho = new QRadioButton(T("Espelhar a tela:"));
    m_telaEspelho = new QComboBox;
    for (QScreen *s : QGuiApplication::screens())
        m_telaEspelho->addItem(QStringLiteral("%1 (%2×%3)").arg(s->name()).arg(s->size().width()).arg(s->size().height()), s->name());
    auto *linhaEsp = new QHBoxLayout;
    linhaEsp->addWidget(m_modoEspelho);
    linhaEsp->addWidget(m_telaEspelho, 1);
    fTela->addRow(m_modoVirtual);
    fTela->addRow(linhaEsp);
    m_resolucao = new QComboBox;
    for (const QSize &s : {QSize(1280, 720), QSize(1920, 1080), QSize(2560, 1440), QSize(3840, 2160)})
        m_resolucao->addItem(QStringLiteral("%1 × %2").arg(s.width()).arg(s.height()), s);
    fTela->addRow(T("Resolução da tela nova:"), m_resolucao);
    m_escala = new QComboBox;
    for (int p : {100, 125, 150, 175, 200})
        m_escala->addItem(QStringLiteral("%1%").arg(p), p / 100.0);
    fTela->addRow(T("Escala:"), m_escala);
    l->addWidget(gTela);

    auto *gVideo = new QGroupBox(T("Vídeo"));
    auto *fVideo = new QFormLayout(gVideo);
    m_fps = new QComboBox;
    m_fps->addItem(QStringLiteral("30"), 30);
    m_fps->addItem(QStringLiteral("60"), 60);
    fVideo->addRow(T("Quadros por segundo:"), m_fps);
    m_qualidade = new QSlider(Qt::Horizontal);
    m_qualidade->setRange(10, 100);
    fVideo->addRow(T("Qualidade:"), m_qualidade);
    m_bitrate = new QSpinBox;
    m_bitrate->setRange(1, 50);
    m_bitrate->setSuffix(QStringLiteral(" Mbit/s"));
    fVideo->addRow(T("Taxa máxima (Cast):"), m_bitrate);
    m_atraso = new QSpinBox;
    m_atraso->setRange(40, 1000);
    m_atraso->setSingleStep(10);
    m_atraso->setSuffix(QStringLiteral(" ms"));
    m_atraso->setToolTip(T("Folga que a TV guarda antes de mostrar. Menos = responde mais rápido; mais = aguenta melhor um Wi-Fi ruim."));
    fVideo->addRow(T("Atraso na TV (Cast):"), m_atraso);
    l->addWidget(gVideo);

    auto *gSom = new QGroupBox(T("Som e estabilidade"));
    auto *vSom = new QVBoxLayout(gSom);
    m_audio = new QCheckBox(T("Enviar o som para a TV (cria a saída de som \"TV: …\")"));
    m_audioPadrao = new QCheckBox(T("Usar a TV como saída de som padrão enquanto transmite"));
    m_impedir = new QCheckBox(T("Impedir descanso de tela, bloqueio e suspensão enquanto transmite"));
    m_reconectar = new QCheckBox(T("Reconectar sozinho se a conexão cair"));
    m_conectarUltima = new QCheckBox(T("Ao iniciar, transmitir para a última TV usada assim que ela aparecer"));
    for (QCheckBox *c : {m_audio, m_audioPadrao, m_impedir, m_reconectar, m_conectarUltima})
        vSom->addWidget(c);
    l->addWidget(gSom);
    auto *nota = new QLabel(T("As mudanças valem na próxima transmissão."));
    nota->setEnabled(false);
    l->addWidget(nota);
    l->addStretch();

    auto salvar = [this] {
        if (!m_carregando)
            salvarConfig();
    };
    for (QComboBox *c : {m_telaEspelho, m_resolucao, m_escala, m_fps})
        connect(c, &QComboBox::currentIndexChanged, this, salvar);
    for (QAbstractButton *c : std::initializer_list<QAbstractButton *>{m_modoVirtual, m_modoEspelho, m_audio, m_audioPadrao, m_impedir, m_reconectar, m_conectarUltima})
        connect(c, &QAbstractButton::toggled, this, salvar);
    connect(m_qualidade, &QSlider::valueChanged, this, salvar);
    connect(m_bitrate, &QSpinBox::valueChanged, this, salvar);
    connect(m_atraso, &QSpinBox::valueChanged, this, salvar);
    connect(m_audio, &QCheckBox::toggled, m_audioPadrao, &QWidget::setEnabled);
    return w;
}

void Janela::carregarConfig()
{
    m_carregando = true;
    const OpcoesTransmissao &o = m_prefs->opcoes;
    m_modoVirtual->setChecked(o.monitorVirtual);
    m_modoEspelho->setChecked(!o.monitorVirtual);
    m_telaEspelho->setCurrentIndex(qMax(0, m_telaEspelho->findData(o.telaEspelhada)));
    m_resolucao->setCurrentIndex(qMax(0, m_resolucao->findData(o.resolucao)));
    m_escala->setCurrentIndex(qMax(0, m_escala->findData(o.escala)));
    m_fps->setCurrentIndex(qMax(0, m_fps->findData(o.quadrosPorSegundo)));
    m_qualidade->setValue(o.qualidade);
    m_bitrate->setValue(o.bitrateMaximo / 1'000'000);
    m_atraso->setValue(o.atrasoMs);
    m_audio->setChecked(o.audio);
    m_audioPadrao->setChecked(o.audioPadrao);
    m_audioPadrao->setEnabled(o.audio);
    m_impedir->setChecked(o.impedirSuspensao);
    m_reconectar->setChecked(o.reconectar);
    m_conectarUltima->setChecked(m_prefs->conectarUltimaAoIniciar);
    m_carregando = false;
}

void Janela::salvarConfig()
{
    OpcoesTransmissao &o = m_prefs->opcoes;
    o.monitorVirtual = m_modoVirtual->isChecked();
    o.telaEspelhada = m_telaEspelho->currentData().toString();
    o.resolucao = m_resolucao->currentData().toSize();
    o.escala = m_escala->currentData().toReal();
    o.quadrosPorSegundo = m_fps->currentData().toInt();
    o.qualidade = m_qualidade->value();
    o.bitrateMaximo = m_bitrate->value() * 1'000'000;
    o.atrasoMs = m_atraso->value();
    o.audio = m_audio->isChecked();
    o.audioPadrao = m_audioPadrao->isChecked();
    o.impedirSuspensao = m_impedir->isChecked();
    o.reconectar = m_reconectar->isChecked();
    m_prefs->conectarUltimaAoIniciar = m_conectarUltima->isChecked();
    m_prefs->salvar();
    Q_EMIT prefsMudaram();
}

// ------------------------------------------------------------------ Ajuda
QWidget *Janela::criarAbaAjuda()
{
    auto *w = new QWidget;
    auto *l = new QVBoxLayout(w);
    auto *texto = new QTextBrowser;
    texto->setOpenExternalLinks(true);
    texto->setHtml(T(
        "<h3>Como usar</h3>"
        "<ol>"
        "<li>Ligue a TV (ou o aparelho ligado nela) na mesma rede Wi-Fi do computador.</li>"
        "<li>Na aba <b>TVs</b>, escolha a TV e clique em <b>Transmitir</b> (ou use o menu do ícone na bandeja).</li>"
        "<li>Com <b>Tela nova</b>, a TV aparece em <i>Configurações do sistema → Telas</i> como um monitor ligado por HDMI: "
        "arraste para o lado certo, escolha <i>Estender</i> ou <i>Espelhar</i>, mude escala e resolução. "
        "O Plasma lembra o arranjo na próxima vez.</li>"
        "<li>O som vai junto: aparece a saída <b>TV: …</b> no controle de volume.</li>"
        "</ol>"
        "<h3>Que TVs funcionam</h3>"
        "<ul>"
        "<li><b>Google Cast</b>: Chromecast, TVs e aparelhos com Android TV ou Google TV (Mi Box, Sony, TCL, Philips…).</li>"
        "<li><b>Miracast</b>: TVs Samsung (Espelhamento de tela/Smart View), LG (Screen Share) e outras. "
        "Precisa de Wi-Fi Direct no computador. Ligue o espelhamento na TV antes, se ela pedir.</li>"
        "</ul>"
        "<h3>Para a transmissão não cair</h3>"
        "<ul>"
        "<li>Enquanto transmite, o computador não entra em descanso de tela, bloqueio ou suspensão.</li>"
        "<li>Se a conexão cair, o programa reconecta sozinho, mantendo a tela e o arranjo.</li>"
        "<li>Pacotes de vídeo perdidos no Wi-Fi são reenviados quando a TV pede.</li>"
        "<li>Dica: use o Wi-Fi de 5 GHz e deixe o roteador perto da TV.</li>"
        "</ul>"
        "<h3>Para diminuir o atraso</h3>"
        "<ul>"
        "<li>Ligue o <b>Modo jogo</b> (Game mode) na TV: ele desliga o processamento de imagem, que atrasa de 50 a 150 ms.</li>"
        "<li>Use 60 quadros por segundo e o menor <i>Atraso na TV</i> que não engasgue (40 a 80 ms).</li>"
        "<li>Desligue a economia de energia do Wi-Fi do computador: <code>sudo iw dev &lt;placa&gt; set power_save off</code> (vale até reiniciar). "
        "Para sempre: <code>nmcli connection modify &lt;rede&gt; 802-11-wireless.powersave 2</code> e reconecte.</li>"
        "<li>Ligue a TV no roteador por cabo, se der.</li>"
        "</ul>"
        "<h3>Firewall (ufw): o que liberar</h3>"
        "<p><b>Google Cast: nada.</b> É o computador que abre as conexões com a TV (TCP 8009 e UDP); "
        "as respostas voltam pela mesma conexão, que o ufw já deixa passar. "
        "A descoberta usa mDNS (UDP 5353), que as regras padrão do ufw já permitem. "
        "Se a TV não aparecer na lista mesmo ligada, rode: <code>sudo ufw allow 5353/udp</code></p>"
        "<p><b>Miracast: precisa liberar.</b></p><ul>"
        "<li><b>7236/tcp</b>: a TV conecta no computador para negociar o vídeo. Sem ela não funciona.</li>"
        "<li><b>19001/udp</b>: a TV avisa se está recebendo bem o vídeo.</li>"
        "<li><b>67/udp e 53/udp</b>: endereço e nomes da rede direta. Só são usadas quando é o computador que cria a rede; normalmente quem cria é a TV.</li>"
        "<li><b>9999/tcp</b>: esta é <i>recusada</i>, não liberada. TVs Samsung tentam essa porta, que o programa não usa; assim recebem a resposta na hora.</li></ul>"
        "<p>Os comandos estão abaixo; o botão <i>Liberar agora</i> roda todos (pede a senha de administrador).</p>"));
    l->addWidget(texto, 1);

    auto *cmds = new QPlainTextEdit(comandosUfw());
    cmds->setReadOnly(true);
    cmds->setLineWrapMode(QPlainTextEdit::NoWrap);
    cmds->setMaximumHeight(cmds->fontMetrics().height() * 7);
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    cmds->setFont(mono);
    l->addWidget(cmds);

    auto *b = new QHBoxLayout;
    b->addStretch();
    auto *copiar = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-copy")), T("Copiar comandos"));
    connect(copiar, &QPushButton::clicked, this, [] { QApplication::clipboard()->setText(comandosUfw()); });
    b->addWidget(copiar);
    auto *aplicar = new QPushButton(QIcon::fromTheme(QStringLiteral("security-high")), T("Liberar agora"));
    connect(aplicar, &QPushButton::clicked, this, [this] {
        QString script = comandosUfw();
        script.replace(QStringLiteral("sudo "), QString());
        auto *p = new QProcess(this);
        connect(p, &QProcess::finished, this, [this, p](int codigo) {
            p->deleteLater();
            if (codigo == 0)
                QMessageBox::information(this, T("Firewall"), T("Regras do Miracast liberadas no ufw."));
            else
                QMessageBox::warning(this, T("Firewall"), T("Não foi possível liberar (senha cancelada ou ufw ausente).\n%1")
                                                              .arg(QString::fromUtf8(p->readAllStandardError())));
        });
        p->start(QStringLiteral("pkexec"), {QStringLiteral("sh"), QStringLiteral("-c"), script});
    });
    b->addWidget(aplicar);
    l->addLayout(b);
    return w;
}

// ------------------------------------------------------------------ Sobre
QWidget *Janela::criarAbaSobre()
{
    auto *w = new QWidget;
    auto *l = new QVBoxLayout(w);
    auto *icone = new QLabel;
    icone->setPixmap(QIcon(QStringLiteral(":/transmitir-tela.svg")).pixmap(96, 96));
    icone->setAlignment(Qt::AlignCenter);
    l->addWidget(icone);
    auto *t = new QLabel(T("<h2>Transmitir Tela %1</h2>"
                           "<p>Transmite a tela do KDE Plasma para TVs sem fio (Google Cast e Miracast).</p>"
                           "<p>Autor: <a href=\"%2\">Alexandre Ferreira</a><br>"
                           "Licença: GNU GPL versão 3 ou posterior<br>"
                           "Página do projeto: <a href=\"%3\">%3</a></p>"
                           "<p><small>Baseado no conhecimento do gnome-network-displays (GPL-3.0) e do openscreen do Chromium (BSD).</small></p>")
                             .arg(QStringLiteral(VERSAO), kPaginaAutor, kPaginaProjeto));
    t->setAlignment(Qt::AlignCenter);
    t->setWordWrap(true);
    t->setOpenExternalLinks(true);
    t->setTextFormat(Qt::RichText);
    l->addWidget(t);
    l->addStretch();
    return w;
}
