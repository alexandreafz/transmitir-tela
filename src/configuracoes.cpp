// configuracoes.cpp - ver configuracoes.h
#include "configuracoes.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace {
QSettings abrir()
{
    return QSettings(QStringLiteral("transmitir-tela"), QStringLiteral("transmitir-tela"));
}
} // namespace

Preferencias Preferencias::carregar()
{
    QSettings s = abrir();
    Preferencias p;
    OpcoesTransmissao &o = p.opcoes;
    o.monitorVirtual = s.value(QStringLiteral("tela/virtual"), o.monitorVirtual).toBool();
    o.telaEspelhada = s.value(QStringLiteral("tela/espelhada")).toString();
    o.resolucao = s.value(QStringLiteral("tela/resolucao"), o.resolucao).toSize();
    o.escala = s.value(QStringLiteral("tela/escala"), o.escala).toReal();
    o.quadrosPorSegundo = s.value(QStringLiteral("video/fps"), o.quadrosPorSegundo).toInt();
    // 0.1.0 gravava os padrões antigos (30 qps, 150 ms) mesmo sem o usuário mexer.
    if (s.value(QStringLiteral("versaoConfig")).toInt() < 2) {
        s.remove(QStringLiteral("video/fps"));
        s.remove(QStringLiteral("video/atraso"));
        o.quadrosPorSegundo = OpcoesTransmissao().quadrosPorSegundo;
    }
    o.qualidade = s.value(QStringLiteral("video/qualidade"), o.qualidade).toInt();
    o.bitrateMaximo = s.value(QStringLiteral("video/bitrate"), o.bitrateMaximo).toInt();
    o.atrasoMs = s.value(QStringLiteral("video/atraso"), o.atrasoMs).toInt();
    o.audio = s.value(QStringLiteral("som/enviar"), o.audio).toBool();
    o.audioPadrao = s.value(QStringLiteral("som/padrao"), o.audioPadrao).toBool();
    o.impedirSuspensao = s.value(QStringLiteral("estabilidade/impedirSuspensao"), o.impedirSuspensao).toBool();
    o.reconectar = s.value(QStringLiteral("estabilidade/reconectar"), o.reconectar).toBool();
    p.fecharParaBandeja = s.value(QStringLiteral("janela/fecharParaBandeja"), p.fecharParaBandeja).toBool();
    p.minimizarParaBandeja = s.value(QStringLiteral("janela/minimizarParaBandeja"), p.minimizarParaBandeja).toBool();
    p.iniciarOculto = s.value(QStringLiteral("janela/iniciarOculto"), p.iniciarOculto).toBool();
    p.iconeTipo = s.value(QStringLiteral("icone/tipo"), p.iconeTipo).toString();
    p.iconeArquivo = s.value(QStringLiteral("icone/arquivo")).toString();
    p.ultimaTvId = s.value(QStringLiteral("ultima/id")).toString();
    p.ultimaTvNome = s.value(QStringLiteral("ultima/nome")).toString();
    p.conectarUltimaAoIniciar = s.value(QStringLiteral("ultima/conectarAoIniciar"), p.conectarUltimaAoIniciar).toBool();
    return p;
}

void Preferencias::salvar() const
{
    QSettings s = abrir();
    const OpcoesTransmissao &o = opcoes;
    s.setValue(QStringLiteral("versaoConfig"), 2);
    s.setValue(QStringLiteral("tela/virtual"), o.monitorVirtual);
    s.setValue(QStringLiteral("tela/espelhada"), o.telaEspelhada);
    s.setValue(QStringLiteral("tela/resolucao"), o.resolucao);
    s.setValue(QStringLiteral("tela/escala"), o.escala);
    s.setValue(QStringLiteral("video/fps"), o.quadrosPorSegundo);
    s.setValue(QStringLiteral("video/qualidade"), o.qualidade);
    s.setValue(QStringLiteral("video/bitrate"), o.bitrateMaximo);
    s.setValue(QStringLiteral("video/atraso"), o.atrasoMs);
    s.setValue(QStringLiteral("som/enviar"), o.audio);
    s.setValue(QStringLiteral("som/padrao"), o.audioPadrao);
    s.setValue(QStringLiteral("estabilidade/impedirSuspensao"), o.impedirSuspensao);
    s.setValue(QStringLiteral("estabilidade/reconectar"), o.reconectar);
    s.setValue(QStringLiteral("janela/fecharParaBandeja"), fecharParaBandeja);
    s.setValue(QStringLiteral("janela/minimizarParaBandeja"), minimizarParaBandeja);
    s.setValue(QStringLiteral("janela/iniciarOculto"), iniciarOculto);
    s.setValue(QStringLiteral("icone/tipo"), iconeTipo);
    s.setValue(QStringLiteral("icone/arquivo"), iconeArquivo);
    s.setValue(QStringLiteral("ultima/id"), ultimaTvId);
    s.setValue(QStringLiteral("ultima/nome"), ultimaTvNome);
    s.setValue(QStringLiteral("ultima/conectarAoIniciar"), conectarUltimaAoIniciar);
}

QString arquivoAutostart()
{
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QStringLiteral("/autostart/br.alexandre.transmitir-tela.desktop");
}

bool autostartLigado()
{
    return QFile::exists(arquivoAutostart());
}

bool ligarAutostart(bool ligar)
{
    const QString arq = arquivoAutostart();
    if (!ligar)
        return QFile::remove(arq) || !QFile::exists(arq);
    QDir().mkpath(QFileInfo(arq).absolutePath());
    QFile f(arq);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write("[Desktop Entry]\n"
            "Type=Application\n"
            "Name=Cast Screen\n"
            "Name[pt_BR]=Transmitir Tela\n"
            "Exec=" + QCoreApplication::applicationFilePath().toUtf8() + "\n"
            "Icon=transmitir-tela\n"
            "Terminal=false\n"
            "X-KDE-Wayland-Interfaces=zkde_screencast_unstable_v1\n"
            "X-GNOME-Autostart-enabled=true\n");
    return true;
}
