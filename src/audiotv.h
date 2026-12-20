// audiotv.h - saída de som "TV: <nome>" no PipeWire, como a de um monitor HDMI.
//
// Criamos um nó PipeWire com media.class=Audio/Sink: ele aparece no applet de volume
// do Plasma e em Configurações → Som; o que os programas tocarem nele chega aqui
// (PCM s16 48 kHz estéreo) e vai para a TV junto com a imagem. Opcionalmente vira a
// saída padrão enquanto a transmissão durar (e a anterior volta no fim).
#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

struct pw_thread_loop;
struct pw_stream;
struct AVCodecContext;

class AudioTv : public QObject {
    Q_OBJECT
public:
    explicit AudioTv(QObject *parent = nullptr);
    ~AudioTv() override;

    bool criar(const QString &descricao, bool tornarPadrao);
    void destruir();

Q_SIGNALS:
    /** PCM s16 intercalado, 48 kHz, 2 canais. Emitido na thread principal. */
    void pcm(const QByteArray &dados, qint64 instanteUs);

private:
    static void aoProcessar(void *dados);
    void restaurarPadrao();

    pw_thread_loop *m_laco = nullptr;
    pw_stream *m_fluxo = nullptr;
    void *m_ouvinte = nullptr; // spa_hook
    QString m_padraoAnterior;
    bool m_mudouPadrao = false;
};

/** Opus 48 kHz estéreo em quadros de 10 ms (para o Cast). */
class CodificadorOpus {
public:
    CodificadorOpus();
    ~CodificadorOpus();
    bool ok() const { return m_ctx != nullptr; }
    /** Acumula PCM e devolve os pacotes Opus prontos (com o instante de cada um). */
    QList<QPair<QByteArray, qint64>> codificar(const QByteArray &pcm, qint64 instanteUs);

private:
    AVCodecContext *m_ctx = nullptr;
    QByteArray m_pendente;
    qint64 m_instantePendente = 0;
};
