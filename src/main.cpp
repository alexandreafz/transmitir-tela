// main.cpp - Transmitir Tela: transmite a tela do KDE Plasma para TVs sem fio
// (Google Cast e Miracast), com a TV aparecendo como um monitor a mais.
//
// Copyright (C) 2026 Alexandre Ferreira (https://github.com/alexandreafz/alexandreafz)
// SPDX-License-Identifier: GPL-3.0-or-later
#include <KAboutData>
#include <KCrash>
#include <KDBusService>
#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QTimer>

#include "bandeja.h"
#include <cstdio>
#include <QGuiApplication>
#include <QElapsedTimer>
#include "monitorvirtual.h"
#include "codificador.h"
#include "configuracoes.h"
#include "traducao.h"
#include "transmissao.h"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);

    KAboutData sobre(QStringLiteral("transmitir-tela"), T("Transmitir Tela"), QStringLiteral(VERSAO),
                     T("Transmite a tela do KDE Plasma para TVs sem fio (Google Cast e Miracast)."), KAboutLicense::GPL_V3,
                     QStringLiteral("© 2026 Alexandre Ferreira"), QString(), QStringLiteral("https://github.com/alexandreafz/transmitir-tela"));
    sobre.addAuthor(QStringLiteral("Alexandre Ferreira"), QString(), QString(), QStringLiteral("https://github.com/alexandreafz/alexandreafz"));
    sobre.setDesktopFileName(QStringLiteral("br.alexandre.transmitir-tela"));
    KAboutData::setApplicationData(sobre);
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("transmitir-tela"), QIcon(QStringLiteral(":/transmitir-tela.svg"))));
    KCrash::initialize();

    QCommandLineParser cli;
    cli.setApplicationDescription(sobre.shortDescription());
    QCommandLineOption oJanela({QStringLiteral("janela"), QStringLiteral("window")}, T("Abre a janela (mesmo com \"iniciar oculto\")."));
    QCommandLineOption oHost({QStringLiteral("transmitir"), QStringLiteral("cast")}, T("Transmite direto para o aparelho Google Cast no endereço indicado, sem bandeja."),
                             QStringLiteral("ip"));
    QCommandLineOption oEspelhar({QStringLiteral("espelhar"), QStringLiteral("mirror")}, T("Com --transmitir: espelha a tela principal em vez de criar uma tela nova."));
    QCommandLineOption oSegundos({QStringLiteral("segundos"), QStringLiteral("seconds")}, T("Com --transmitir: encerra depois de N segundos."), QStringLiteral("n"));
    QCommandLineOption oAtraso({QStringLiteral("atraso"), QStringLiteral("delay")}, T("Com --transmitir: atraso de reprodução pedido à TV, em ms."), QStringLiteral("ms"));
    QCommandLineOption oFps({QStringLiteral("qps"), QStringLiteral("fps")}, T("Com --transmitir: quadros por segundo."), QStringLiteral("n"));
    cli.addOptions({oJanela, oHost, oEspelhar, oSegundos, oAtraso, oFps});
    sobre.setupCommandLine(&cli);
    cli.process(app);
    sobre.processCommandLine(&cli);

    // Modo de linha de comando (testes e atalhos): sem bandeja.
    if (cli.isSet(oHost)) {
        auto *t = new Transmissao(&app);
        Aparelho a;
        a.host = cli.value(oHost);
        a.id = a.host;
        a.nome = a.host;
        OpcoesTransmissao o = Preferencias::carregar().opcoes;
        o.monitorVirtual = !cli.isSet(oEspelhar);
        if (cli.isSet(oAtraso))
            o.atrasoMs = cli.value(oAtraso).toInt();
        if (cli.isSet(oFps))
            o.quadrosPorSegundo = cli.value(oFps).toInt();
        QObject::connect(t, &Transmissao::estadoMudou, &app, [&app, t](Transmissao::Estado e) {
            qInfo().noquote() << t->resumo().section(QLatin1Char('\n'), 0, 0);
            if (e == Transmissao::Estado::Parada)
                app.quit();
        });
        QObject::connect(t, &Transmissao::erro, [](const QString &m) { qWarning().noquote() << T("Erro:") << m; });
        QObject::connect(t, &Transmissao::aviso, [](const QString &a, const QString &b) { qInfo().noquote() << a << b; });
        auto *resumo = new QTimer(&app);
        QObject::connect(resumo, &QTimer::timeout, [t] { qInfo().noquote() << t->resumo().replace(QLatin1Char('\n'), QStringLiteral(" — ")); });
        resumo->start(3000);
        if (cli.isSet(oSegundos))
            QTimer::singleShot(cli.value(oSegundos).toInt() * 1000, t, &Transmissao::parar);
        t->iniciar(a, o);
        return app.exec();
    }

    // TRANSMITIR_TESTE_MIRACAST=segundos: espera a TV simulada (tools/tv_miracast_simulada.py)
    // na porta 7236, sem Wi-Fi Direct.
    if (qEnvironmentVariableIsSet("TRANSMITIR_TESTE_MIRACAST")) {
        auto *t = new Transmissao(&app);
        Aparelho a;
        a.tipo = Aparelho::Tipo::Miracast;
        a.nome = QStringLiteral("Teste");
        OpcoesTransmissao o;
        o.audioPadrao = false;
        o.reconectar = qEnvironmentVariableIsSet("TRANSMITIR_TESTE_RECONECTAR");
        QTimer::singleShot(qEnvironmentVariableIntValue("TRANSMITIR_TESTE_MIRACAST") * 1000, &app, [t] {
            t->parar();
            QTimer::singleShot(300, qApp, &QCoreApplication::quit);
        });
        t->iniciar(a, o);
        return app.exec();
    }

    // TRANSMITIR_TESTE_CODIFICADOR=segundos: espelha a tela principal (sem TV) e mede
    // de quanto em quanto tempo o codificador gera quadros-chave. Diagnóstico.
    if (qEnvironmentVariableIsSet("TRANSMITIR_TESTE_CODIFICADOR")) {
        const int seg = qEnvironmentVariableIntValue("TRANSMITIR_TESTE_CODIFICADOR");
        auto *mon = new MonitorVirtual(&app);
        auto *cod = new Codificador(&app);
        auto *relogio = new QElapsedTimer;
        relogio->start();
        auto *n = new int(0);
        auto *bytes = new qint64(0);
        QObject::connect(mon, &MonitorVirtual::pronto, &app, [cod](uint no) { cod->iniciar(no, 60, 70); });
        QObject::connect(mon, &MonitorVirtual::falhou, &app, [](const QString &m) { qWarning().noquote() << m; qApp->exit(1); });
        QObject::connect(cod, &Codificador::quadro, &app, [relogio, n, bytes](const QByteArray &q, bool chave) {
            ++*n;
            *bytes += q.size();
            if (chave)
                std::printf("chave em %.2f s (quadro %d, %lld bytes)\n", relogio->elapsed() / 1000.0, *n, qlonglong(q.size()));
        });
        QTimer::singleShot(seg * 1000, &app, [n, bytes, seg] {
            std::printf("total: %d quadros, %.1f Mbit/s\n", *n, *bytes * 8.0 / seg / 1e6);
            std::fflush(stdout);
            qApp->quit();
        });
        mon->espelhar(QGuiApplication::primaryScreen());
        return app.exec();
    }

    // Uma instância só: abrir de novo mostra a janela da que já está rodando.
    KDBusService servico(KDBusService::Unique);
    Bandeja bandeja;
    QObject::connect(&servico, &KDBusService::activateRequested, &bandeja, [&bandeja](const QStringList &, const QString &) {
        bandeja.mostrarJanela();
    });
    const Preferencias p = Preferencias::carregar();
    bandeja.iniciar(cli.isSet(oJanela) || !p.iniciarOculto);

    // TRANSMITIR_CAPTURA=pasta: grava a janela (cada aba) e o ícone em PNG e sai.
    // Serve para as capturas do README e para testar a interface sem mexer na sessão.
    const QString captura = qEnvironmentVariable("TRANSMITIR_CAPTURA");
    if (!captura.isEmpty())
        QTimer::singleShot(2500, &app, [&bandeja, captura] {
            bandeja.capturar(captura);
            qApp->quit();
        });
    return app.exec();
}
