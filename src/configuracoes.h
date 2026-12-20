// configuracoes.h - preferências gravadas em ~/.config/transmitir-tela/transmitir-tela.conf
#pragma once

#include <QString>

#include "transmissao.h"

struct Preferencias {
    OpcoesTransmissao opcoes;
    // janela e bandeja (padrão dos apps de bandeja)
    bool fecharParaBandeja = true;
    bool minimizarParaBandeja = false;
    bool iniciarOculto = true;
    QString iconeTipo = QStringLiteral("simbolico"); // simbolico | claro | escuro | logo | arquivo
    QString iconeArquivo;
    // última TV usada (para conectar ao iniciar)
    QString ultimaTvId;
    QString ultimaTvNome;
    bool conectarUltimaAoIniciar = false;

    static Preferencias carregar();
    void salvar() const;
};

/** ~/.config/autostart/br.alexandre.transmitir-tela.desktop */
QString arquivoAutostart();
bool autostartLigado();
bool ligarAutostart(bool ligar);
