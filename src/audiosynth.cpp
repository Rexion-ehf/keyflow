#include "audiosynth.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QIODevice>
#include <QMediaDevices>
#include <QTimer>

#include <cmath>
#include <limits>

namespace {

constexpr double kAttackSeconds = 0.006;
constexpr double kPi = 3.14159265358979323846;
constexpr double kPartial[4] = {1.0, 0.46, 0.22, 0.10};
constexpr double kPartialDecay[4] = {0.15, 2.1, 3.8, 5.6};
constexpr double kSoftPartial[4] = {1.0, 0.42, 0.18, 0.06};

double midiFrequency(int midi) {
    return 440.0 * std::pow(2.0, (midi - 69) / 12.0);
}

} // namespace

AudioSynth::AudioSynth(QObject *parent) : QObject(parent) {}

AudioSynth::~AudioSynth() {
    if (m_pumpTimer)
        m_pumpTimer->stop();
    if (m_sink)
        m_sink->stop();
}

bool AudioSynth::hardwareBlocked() const {
    if (qEnvironmentVariableIsSet("KEYFLOW_NO_AUDIO"))
        return true;
    return qEnvironmentVariable("QT_QPA_PLATFORM") == QStringLiteral("offscreen");
}

bool AudioSynth::sinkOpen() const {
    QMutexLocker lock(&m_mutex);
    return m_sink != nullptr;
}

void AudioSynth::ensureStarted() {
    if (m_started)
        return;
    m_started = true;
    if (hardwareBlocked())
        return;

    const QAudioDevice output = QMediaDevices::defaultAudioOutput();
    if (output.isNull())
        return;

    // Prefer 16-bit 44100 stereo with an explicit FL/FR channel config so
    // PipeWire maps it to front-left/front-right rather than aux channels.
    QAudioFormat format;
    format.setSampleRate(kRate);
    format.setSampleFormat(QAudioFormat::Int16);
    format.setChannelCount(2);
    format.setChannelConfig(QAudioFormat::ChannelConfigStereo);
    if (!output.isFormatSupported(format)) {
        format.setChannelCount(1);
        format.setChannelConfig(QAudioFormat::ChannelConfigMono);
    }
    if (!output.isFormatSupported(format)) {
        format = output.preferredFormat();
        if (format.sampleFormat() != QAudioFormat::Int16 && format.sampleFormat() != QAudioFormat::Float)
            return;
        if (format.sampleRate() <= 0)
            format.setSampleRate(kRate);
        if (format.channelCount() <= 0)
            format.setChannelCount(2);
    }

    // Push mode avoids pull-mode stalls on Qt's PulseAudio/PipeWire backend
    // where sequential QIODevice::bytesAvailable() == 0 silences the stream.
    auto *sink = new QAudioSink(output, format, this);
    const int bytes = format.bytesForFrames(1024);
    if (bytes > 0)
        sink->setBufferSize(qMax(4096, bytes * 2));
    {
        QMutexLocker lock(&m_mutex);
        m_rate = format.sampleRate();
        m_channels = qBound(1, format.channelCount(), 8);
        m_float = format.sampleFormat() == QAudioFormat::Float;
        m_sink = sink;
    }
    QIODevice *io = sink->start();
    if (!io || sink->error() != QtAudio::NoError) {
        sink->stop();
        QMutexLocker lock(&m_mutex);
        m_sink = nullptr;
        m_sinkIo = nullptr;
        return;
    }
    m_sinkIo = io;
    if (!m_pumpTimer) {
        m_pumpTimer = new QTimer(this);
        m_pumpTimer->setTimerType(Qt::PreciseTimer);
        m_pumpTimer->setInterval(10);
        connect(m_pumpTimer, &QTimer::timeout, this, &AudioSynth::pumpAudio);
    }
    pumpAudio();
    m_pumpTimer->start();
}

void AudioSynth::pumpAudio() {
    if (!m_sink || !m_sinkIo)
        return;
    const qint64 freeBytes = m_sink->bytesFree();
    if (freeBytes <= 0)
        return;
    const qint64 want = qMin(freeBytes, qint64(16384));
    if (m_chunk.size() < want)
        m_chunk.resize(int(want));
    const qint64 written = renderPcm(m_chunk.data(), want);
    if (written > 0)
        m_sinkIo->write(m_chunk.constData(), written);
}

void AudioSynth::noteOn(int midi, int velocity) {
    if (midi < 0 || midi > 127)
        return;
    if (velocity <= 0) {
        noteOff(midi);
        return;
    }
    {
        QMutexLocker lock(&m_mutex);
        trigger(midi, qBound(1, velocity, 127));
    }
    ensureStarted();
    pumpAudio();
}

void AudioSynth::noteOff(int midi) {
    if (midi < 0 || midi > 127)
        return;
    QMutexLocker lock(&m_mutex);
    for (Voice &voice : m_voices) {
        if (voice.midi != midi || !voice.held)
            continue;
        if (m_sustain >= 64) {
            voice.held = false;
            voice.sustained = true;
        } else {
            release(voice);
        }
    }
}

void AudioSynth::allNotesOff() {
    QMutexLocker lock(&m_mutex);
    for (Voice &voice : m_voices)
        voice = Voice();
}

void AudioSynth::setSustain(int value) {
    QMutexLocker lock(&m_mutex);
    value = qBound(0, value, 127);
    const bool wasDown = m_sustain >= 64;
    m_sustain = value;
    if (!wasDown || m_sustain >= 64)
        return;
    for (Voice &voice : m_voices) {
        if (voice.sustained && !voice.held)
            release(voice);
    }
}

void AudioSynth::setSoft(bool down) {
    QMutexLocker lock(&m_mutex);
    m_soft = down;
}

int AudioSynth::activeVoiceCount() const {
    QMutexLocker lock(&m_mutex);
    int count = 0;
    for (const Voice &voice : m_voices) {
        if (voice.held || voice.sustained)
            ++count;
    }
    return count;
}

void AudioSynth::trigger(int midi, int velocity) {
    Voice *slot = nullptr;
    for (Voice &voice : m_voices) {
        if (voice.midi == midi && (voice.held || voice.sustained || voice.audible)) {
            slot = &voice;
            break;
        }
    }
    if (!slot)
        slot = allocate();
    slot->midi = midi;
    slot->freq = midiFrequency(midi);
    slot->velocity = std::pow(velocity / 127.0, 0.85);
    for (double &phase : slot->phase)
        phase = 0;
    slot->age = 0;
    slot->releaseAge = -1;
    slot->held = true;
    slot->sustained = false;
    slot->audible = true;
}

AudioSynth::Voice *AudioSynth::allocate() {
    Voice *oldest = nullptr;
    for (Voice &voice : m_voices) {
        if (!voice.held && !voice.sustained && !voice.audible)
            return &voice;
        if (!oldest || voice.age > oldest->age)
            oldest = &voice;
    }
    for (Voice &voice : m_voices) {
        if (!voice.held && !voice.sustained)
            return &voice;
    }
    return oldest ? oldest : &m_voices[0];
}

void AudioSynth::release(Voice &voice) {
    voice.held = false;
    voice.sustained = false;
    if (m_sink) {
        voice.audible = true;
        if (voice.releaseAge < 0)
            voice.releaseAge = 0;
        return;
    }
    voice.audible = false;
    voice.releaseAge = -1;
    voice.midi = -1;
}

double AudioSynth::mixSample() {
    const double dt = 1.0 / qMax(1, m_rate);
    double mix = 0;
    for (Voice &voice : m_voices) {
        if (!voice.audible)
            continue;
        voice.age += dt;
        const double attack = voice.age < kAttackSeconds ? voice.age / kAttackSeconds : 1.0;
        // Higher notes die sooner. Upper partials die sooner than the fundamental.
        const double body = 0.62 + qMax(0.0, (voice.midi - 48) * 0.02);
        double env = attack * std::exp(-body * voice.age);
        if (voice.releaseAge >= 0) {
            voice.releaseAge += dt;
            env *= std::exp(-14.0 * voice.releaseAge);
        }
        if (env < 0.0008 && !voice.held && !voice.sustained) {
            voice.audible = false;
            voice.midi = -1;
            continue;
        }
        double sample = 0;
        for (int partial = 0; partial < 4; ++partial) {
            const double n = partial + 1.0;
            const double inharmonic = std::sqrt(1.0 + 0.00035 * n * n);
            const double freq = voice.freq * n * inharmonic;
            voice.phase[partial] = std::fmod(voice.phase[partial] + 2.0 * kPi * freq * dt, 2.0 * kPi);
            double gain = kPartial[partial] * std::exp(-kPartialDecay[partial] * voice.age);
            if (m_soft)
                gain *= kSoftPartial[partial];
            sample += gain * std::sin(voice.phase[partial]);
        }
        double amp = voice.velocity * env;
        if (m_soft)
            amp *= 0.58;
        mix += sample * amp;
    }
    if (!std::isfinite(mix))
        return 0;
    // Soft clip so a handful of notes cannot square off against the rails.
    return std::tanh(mix * 0.42);
}

qint64 AudioSynth::renderPcm(char *data, qint64 maxSize) {
    if (!data || maxSize <= 0)
        return 0;
    QMutexLocker lock(&m_mutex);
    const int channels = qBound(1, m_channels, 8);
    const int sampleBytes = m_float ? int(sizeof(float)) : int(sizeof(qint16));
    const int frameBytes = channels * sampleBytes;
    if (frameBytes <= 0 || maxSize < frameBytes)
        return 0;
    const int frames = int(qMin(maxSize / frameBytes, qint64(std::numeric_limits<int>::max())));
    char *cursor = data;
    for (int frame = 0; frame < frames; ++frame) {
        const double sample = mixSample();
        if (m_float) {
            const float value = float(sample);
            auto *out = reinterpret_cast<float *>(cursor);
            for (int channel = 0; channel < channels; ++channel)
                out[channel] = value;
        } else {
            const int clipped = qBound(-32767, int(std::lrint(sample * 32767.0)), 32767);
            auto *out = reinterpret_cast<qint16 *>(cursor);
            const auto value = qint16(clipped);
            for (int channel = 0; channel < channels; ++channel)
                out[channel] = value;
        }
        cursor += frameBytes;
    }
    return qint64(frames) * frameBytes;
}
