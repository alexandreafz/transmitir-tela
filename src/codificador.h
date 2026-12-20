// codificador.h - transforma o nó PipeWire da tela em quadros H.264 (Annex-B),
// usando o KPipeWire (a mesma biblioteca do KRdp e do Spectacle). Ele escolhe sozinho
// o melhor codificador disponível (VA-API na GPU, ou libx264/openh264 no processador).
#pragma once

#include <QObject>
#include <QSize>
#include <QTimer>
#include <memory>

class PipeWireEncodedStream;

class Codificador : public QObject {
    Q_OBJECT
public:
    explicit Codificador(QObject *parent = nullptr);
    ~Codificador() override;

    /** `baseline`: H.264 Constrained Baseline (exigido pelo Miracast); senão Main. */
    void iniciar(uint noPipeWire, int quadrosPorSegundo, int qualidade, bool baseline = false);
    void parar();
    /**
     * A TV pediu um quadro-chave. O KPipeWire não tem pedido direto e já gera um a cada
     * 100 quadros; reiniciar o codificador sob carga da GPU pode travar as threads do
     * KPipeWire, então só reinicia se não sair quadro-chave há mais de 5 s.
     */
    void pedirQuadroChave();
    /** Reinicia já, sem o limite de tempo (nova sessão com o aparelho). */
    void reiniciar();
    bool ativo() const;
    QSize tamanho() const { return m_tamanho; }
    QString nomeCodificador() const;

Q_SIGNALS:
    void quadro(const QByteArray &annexB, bool chave);
    void tamanhoMudou(const QSize &tamanho);
    void erro(const QString &mensagem);

private:
    void criar();

    std::unique_ptr<PipeWireEncodedStream> m_fluxo;
    uint m_no = 0;
    int m_fps = 30;
    int m_qualidade = 70;
    bool m_baseline = false;
    QSize m_tamanho;
    bool m_esperandoChave = true;
    qint64 m_ultimoPedidoMs = 0;
    qint64 m_ultimaChaveMs = 0;     // último quadro-chave entregue
    qint64 m_ultimoPacoteMs = 0;    // último quadro entregue
    int m_pacotesNoSegundo = 0;     // quadros entregues no último segundo do vigia
    int m_segundosParado = 0;
    int m_travamentos = 0;
    QTimer m_vigia;
    void vigiar();
    static void instalarDetector();
};
