#pragma once

#include <QMutex>
#include <QObject>

#include <array>

class QAudioSink;
class QIODevice;
class QTimer;

// Warm polyphonic piano. The platform audio device is opened on the first
// note, never in the constructor, so launching the app does not wait on it.
// Offscreen runs and KEYFLOW_NO_AUDIO keep the same voice state and stay silent.
class AudioSynth : public QObject {
    Q_OBJECT

public:
    explicit AudioSynth(QObject *parent = nullptr);
    ~AudioSynth() override;

    void noteOn(int midi, int velocity);
    void noteOff(int midi);
    void allNotesOff();
    void setSustain(int value);
    void setSoft(bool down);
    int activeVoiceCount() const;
    // Render PCM bytes directly (used by push-mode audio feed and unit tests).
    qint64 renderPcm(char *data, qint64 maxSize);

    // True after the first note that asked the synth to start. Stays false
    // through construction, pedals, and note-offs, which is what the tests lock.
    bool started() const { return m_started; }
    // True only when a hardware sink was actually opened.
    bool sinkOpen() const;

private:
    static constexpr int kVoices = 32;
    static constexpr int kRate = 44100;

    struct Voice {
        int midi = -1;
        double freq = 0;
        double velocity = 0;
        double phase[4] = {};
        double age = 0;
        double releaseAge = -1;
        bool held = false;
        bool sustained = false;
        bool audible = false;
    };

    bool hardwareBlocked() const;
    void ensureStarted();
    void pumpAudio();
    void trigger(int midi, int velocity);
    Voice *allocate();
    void release(Voice &voice);
    double mixSample();

    mutable QMutex m_mutex;
    std::array<Voice, kVoices> m_voices{};
    QAudioSink *m_sink = nullptr;
    QIODevice *m_sinkIo = nullptr;
    QTimer *m_pumpTimer = nullptr;
    QByteArray m_chunk;
    int m_sustain = 0;
    int m_rate = kRate;
    int m_channels = 2;
    bool m_soft = false;
    bool m_float = false;
    bool m_started = false;
};
