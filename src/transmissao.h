// transmissao.h - junta tela (monitor virtual ou espelho) + codificador + aparelho.
//
// Para a transmissão não cair:
//  * enquanto transmite, impede descanso de tela, bloqueio e suspensão
//    (org.freedesktop.ScreenSaver e org.freedesktop.PowerManagement.Inhibit);
//  * se a conexão com o aparelho cair (Wi-Fi oscilou, TV não respondeu), reconecta
//    sozinha mantendo o monitor virtual — o layout de telas não muda;
//  * se o receptor parar de confirmar os quadros, considera a conexão perdida e
//    reconecta;
//  * pacotes perdidos são reenviados quando o receptor pede (ver emissorrtp.h).
#pragma once

#include <QHostAddress>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QTimer>
#include <memory>

#include "sessaocast.h"

class MonitorVirtual;
class Codificador;
class EmissorRtp;

struct Aparelho {
    enum class Tipo { Cast, Miracast };
    Tipo tipo = Tipo::Cast;
    QString id;        // identificador estável (id do Cast ou MAC do Miracast)
    QString nome;      // nome amigável ("Sala", "MIBOX4"...)
    QString modelo;
    QString host;
    quint16 porta = 8009;
    bool operator==(const Aparelho &o) const { return tipo == o.tipo && id == o.id; }
};

struct OpcoesTransmissao {
    bool monitorVirtual = true;  // false = espelhar uma tela existente
    QString telaEspelhada;       // nome do QScreen (modo espelho)
    QSize resolucao{1920, 1080};
    qreal escala = 1.0;
    int quadrosPorSegundo = 30;
    int qualidade = 70;          // 0-100
    int bitrateMaximo = 10'000'000;
    int atrasoMs = 150;
    bool impedirSuspensao = true;
    bool reconectar = true;
};

class Transmissao : public QObject {
    Q_OBJECT
public:
    enum class Estado { Parada, Conectando, Transmitindo, Reconectando };
    Q_ENUM(Estado)

    explicit Transmissao(QObject *parent = nullptr);
    ~Transmissao() override;

    void iniciar(const Aparelho &a, const OpcoesTransmissao &o);
    void parar();

    Estado estado() const { return m_estado; }
    Aparelho aparelho() const { return m_aparelho; }
    QString resumo() const; // texto curto para dica da bandeja

    /** Nome da saída do KWin para o aparelho (o KScreen guarda o layout por ele). */
    static QString nomeSaida(const Aparelho &a);

Q_SIGNALS:
    void estadoMudou(Transmissao::Estado e);
    void aviso(const QString &titulo, const QString &texto);
    void erro(const QString &texto);

private:
    void mudar(Estado e);
    void conectarAparelho();
    void aoSessaoPronta();
    void aoSessaoCaiu(const QString &motivo, bool podeReconectar);
    void comecarCodificar();
    void inibir(bool sim);
    void vigiar();

    Estado m_estado = Estado::Parada;
    Aparelho m_aparelho;
    OpcoesTransmissao m_opcoes;
    std::unique_ptr<MonitorVirtual> m_monitor;
    std::unique_ptr<Codificador> m_codificador;
    std::unique_ptr<SessaoCast> m_sessao;
    std::unique_ptr<EmissorRtp> m_emissor;
    int m_fluxoVideo = -1;
    uint m_no = 0;
    int m_tentativas = 0;
    QTimer m_reconexao;
    QTimer m_vigia;
    quint64 m_ultimasConfirmacoes = 0;
    quint64 m_quadrosAntes = 0;
    int m_segundosSemConfirmacao = 0;
    uint m_cookieTela = 0;
    uint m_cookieEnergia = 0;
};
