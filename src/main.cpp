// main.cpp - Transmitir Tela: transmite a tela do KDE Plasma para TVs sem fio.
#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>

#include "transmissao.h"
#include "traducao.h"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("transmitir-tela"));
    app.setApplicationVersion(QStringLiteral(VERSAO));
    app.setDesktopFileName(QStringLiteral("br.alexandre.transmitir-tela"));
    app.setQuitOnLastWindowClosed(false);

    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption oHost(QStringLiteral("transmitir"), T("Transmite direto para o aparelho Cast no endereço indicado."), QStringLiteral("host"));
    QCommandLineOption oEspelhar(QStringLiteral("espelhar"), T("Espelha a tela principal em vez de criar um monitor virtual."));
    QCommandLineOption oSegundos(QStringLiteral("segundos"), T("Encerra depois de N segundos (testes)."), QStringLiteral("n"));
    cli.addOptions({oHost, oEspelhar, oSegundos});
    cli.process(app);

    Transmissao t;
    if (cli.isSet(oHost)) {
        Aparelho a;
        a.host = cli.value(oHost);
        a.id = a.host;
        a.nome = QStringLiteral("Teste");
        OpcoesTransmissao o;
        o.monitorVirtual = !cli.isSet(oEspelhar);
        QObject::connect(&t, &Transmissao::estadoMudou, [&](Transmissao::Estado e) {
            qInfo() << "estado" << e;
            if (e == Transmissao::Estado::Parada)
                app.quit();
        });
        QObject::connect(&t, &Transmissao::erro, [](const QString &m) { qWarning().noquote() << "ERRO:" << m; });
        QObject::connect(&t, &Transmissao::aviso, [](const QString &a, const QString &b) { qInfo().noquote() << "aviso:" << a << b; });
        QTimer resumo;
        QObject::connect(&resumo, &QTimer::timeout, [&] { qInfo().noquote() << t.resumo(); });
        resumo.start(3000);
        if (cli.isSet(oSegundos))
            QTimer::singleShot(cli.value(oSegundos).toInt() * 1000, &app, [&] { t.parar(); });
        t.iniciar(a, o);
        return app.exec();
    }
    return 0;
}
