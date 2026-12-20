// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QString>

/**
 * Registro de eventos da transmissão, para descobrir por que ela caiu ou
 * travou: ~/.local/state/transmitir-tela/registro.log (até ~1 MB, o anterior
 * fica em registro.log.1). Também vai para a saída de erro (journal).
 */
namespace Registro {
void escrever(const QString &linha);
QString caminho();
}
