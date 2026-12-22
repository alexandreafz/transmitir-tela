// transmissao.h - junta tela (monitor virtual ou espelho) + codificador + som + aparelho.
//
// Dois protocolos com o mesmo caminho de imagem:
//  * Google Cast (Chromecast, Android TV/Google TV): ver sessaocast.h e emissorrtp.h
//  * Miracast (Samsung, LG...): ver miracast.h
//
// Para a transmissão não cair:
//  * enquanto transmite, impede descanso de tela, bloqueio e suspensão
//    (org.freedesktop.ScreenSaver e org.freedesktop.PowerManagement.Inhibit);
//  * se a conexão com o aparelho cair (Wi-Fi oscilou, TV não respondeu), reconecta
//    sozinha mantendo o monitor virtual — o layout de telas não muda;
//  * se o receptor Cast parar de confirmar os quadros, considera a conexão perdida e
//    reconecta;
//  * pacotes perdidos são reenviados quando o receptor pede (ver emissorrtp.h).
#pragma once

#include "emissorrtp.h"

#include <QHostAddress>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QTimer>
#include <memory>

class MonitorVirtual;
class Codificador;
class SessaoCast;
class AudioTv;
class CodificadorOpus;
class CodificadorTv;
class ConexaoMiracast;
class SessaoWfd;
class EmissorTs;

struct Aparelho {
    enum class Tipo { Cast, Miracast };
    Tipo tipo = Tipo::Cast;
    QString id;        // identificador estável (id do Cast ou MAC do Miracast)
    QString nome;      // nome amigável ("Sala", "MIBOX4"...)
    QString modelo;
    QString host;      // IP (Cast) ou caminho D-Bus do par Wi-Fi Direct (Miracast)
    quint16 porta = 8009;
    bool operator==(const Aparelho &o) const { return tipo == o.tipo && id == o.id; }
};

struct OpcoesTransmissao {
    bool monitorVirtual = true;  // false = espelhar uma tela existente
    QString telaEspelhada;       // nome do QScreen (modo espelho)
    QSize resolucao{1920, 1080};
    qreal escala = 1.0;
    int quadrosPorSegundo = 60;
    int qualidade = 70;          // 0-100
    int bitrateMaximo = 10'000'000;
    int atrasoMs = 60;  // folga de reprodução na TV (o Mi Box aceita até 40)
    bool audio = true;           // criar a saída de som "TV: ..."
    bool audioPadrao = true;     // e torná-la a saída padrão enquanto transmite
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
    /** Igual a parar(), anotando no registro quem pediu. */
    void pararPor(const QString &motivo);

    Estado estado() const { return m_estado; }
    Aparelho aparelho() const { return m_aparelho; }
    QString resumo() const; // texto curto para a dica da bandeja

    /** Nome da saída do KWin para o aparelho (o KScreen guarda o layout por ele). */
    static QString nomeSaida(const Aparelho &a);

Q_SIGNALS:
    void estadoMudou(Transmissao::Estado e);
    void aviso(const QString &titulo, const QString &texto);
    void erro(const QString &texto);

private:
    void mudar(Estado e);
    void criarTela(const QSize &pixels);
    void conectarAparelho();
    void conectarCast();
    void conectarMiracast();
    void aoCastPronto();
    void aoMiracastTocar();
    void comecouTransmitir();
    void aoSessaoCaiu(const QString &motivo, bool podeReconectar);
    void desmontarSessao();
    void comecarCodificar();
    void aoAudio(const QByteArray &pcm, qint64 instanteUs);
    void inibir(bool sim);
    void vigiar();
    void preencherSilencio();
    void enviarPcm(const QByteArray &pcm, qint64 instanteUs);
    QString resumoEstatisticas();
    static QString wifi();
    QSize tamanhoEspelho() const;
    int qpsCast() const;

    Estado m_estado = Estado::Parada;
    Aparelho m_aparelho;
    OpcoesTransmissao m_opcoes;
    std::unique_ptr<MonitorVirtual> m_monitor;
    std::unique_ptr<Codificador> m_codificador;
    std::unique_ptr<AudioTv> m_audio;
    std::unique_ptr<CodificadorOpus> m_opus;
    // Cast
    std::unique_ptr<SessaoCast> m_sessao;
    std::unique_ptr<EmissorRtp> m_emissor;
    int m_fluxoVideo = -1;
    int m_fluxoAudio = -1;
    // Miracast
    std::unique_ptr<ConexaoMiracast> m_p2p;
    std::unique_ptr<SessaoWfd> m_wfd;
    std::unique_ptr<EmissorTs> m_ts;
    std::unique_ptr<CodificadorTv> m_codificadorTv;

    uint m_no = 0;
    QSize m_tamanhoTela;
    int m_tentativas = 0;
    QTimer m_reconexao;
    QTimer m_vigia;
    QTimer m_silencio;            // completa o som com silêncio quando nada toca
    qint64 m_audioAteUs = 0;      // até onde a faixa de som já foi preenchida
    quint64 m_ultimasConfirmacoes = 0;
    quint64 m_quadrosAntes = 0;
    int m_segundosSemConfirmacao = 0;
    int m_segundosRegistro = 0;
    QString m_motivoParada;
    int m_quedasCurtas = 0;       // Miracast: sessões seguidas que duraram menos de 1 min
    qint64 m_inicioSessaoUs = 0;
    EmissorRtp::Estatisticas m_regAnt;
    uint m_cookieTela = 0;
    uint m_cookieEnergia = 0;
};
