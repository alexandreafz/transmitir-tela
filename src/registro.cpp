// SPDX-License-Identifier: GPL-3.0-or-later
#include "registro.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <cstdio>

namespace Registro {

QString caminho()
{
    QString base = qEnvironmentVariable("XDG_STATE_HOME");
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.local/state");
    return base + QStringLiteral("/transmitir-tela/registro.log");
}

void escrever(const QString &linha)
{
    const QString texto = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz ")) + linha;
    std::fprintf(stderr, "transmitir-tela: %s\n", qPrintable(linha));

    const QString arq = caminho();
    QFile f(arq);
    if (f.size() > 1024 * 1024) {
        QFile::remove(arq + QStringLiteral(".1"));
        QFile::rename(arq, arq + QStringLiteral(".1"));
    }
    QDir().mkpath(QFileInfo(arq).path());
    if (f.open(QIODevice::Append | QIODevice::Text))
        f.write(texto.toUtf8() + '\n');
}

} // namespace Registro
