// codificadortv.h - codificador do Miracast: captura o nó PipeWire da tela e gera H.264
// Constrained Baseline com o libx264, em cadência fixa. As TVs Miracast esperam quadros
// contínuos (também com a tela parada), quadro-chave frequente e atendimento ao pedido
// wfd_idr_request; o PipeWireEncodedStream (codificador.h) não permite controlar isso.
#pragma once

#include <QObject>
#include <QSize>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

class PipeWireSourceStream;
struct PipeWireFrame;
struct AVFrame;
struct SwsContext;

class CodificadorTv : public QObject {
    Q_OBJECT
public:
    explicit CodificadorTv(QObject *parent = nullptr);
    ~CodificadorTv() override;

    /** `saida`: resolução negociada com a TV; a imagem é ajustada a ela com faixas pretas. */
    void iniciar(uint noPipeWire, const QSize &saida, int quadrosPorSegundo, int bitrateMaximo);
    void parar();
    /** O próximo quadro será chave. */
    void pedirQuadroChave() { m_chave = true; }

Q_SIGNALS:
    /** `instanteUs`: hora prevista do quadro (EmissorRtp::agoraUs), sem a variação do agendador. */
    void quadro(const QByteArray &annexB, bool chave, qint64 instanteUs);
    void erro(const QString &mensagem);

private:
    void receber(const PipeWireFrame &f);
    void trabalhar(int fps, int bitrate);

    std::unique_ptr<PipeWireSourceStream> m_fluxo;
    SwsContext *m_sws = nullptr;
    QSize m_saida;
    std::mutex m_trava;
    std::condition_variable m_acorda;
    AVFrame *m_ultimo = nullptr; // último quadro da tela, já em YUV (protegido por m_trava)
    bool m_fim = false;          // idem
    std::atomic<bool> m_chave{false};
    std::thread m_thread;
};
