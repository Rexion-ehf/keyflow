#include "midiengine.h"

#include "casiotone.h"

#include <alsa/asoundlib.h>

#include <algorithm>
#include <utility>

#include <QFileInfo>

namespace {

int scoreName(const QString &name) {
    const QString upper = name.toUpper();
    int score = 1;
    if (upper.contains(QStringLiteral("CASIO")))
        score += 100;
    if (upper.contains(QStringLiteral("CDP")))
        score += 40;
    if (upper.contains(QStringLiteral("MIDI")))
        score += 10;
    return score;
}

snd_seq_t *seqOf(void *handle) {
    return static_cast<snd_seq_t *>(handle);
}

} // namespace

MidiEngine::MidiEngine(QObject *parent) : QObject(parent) {
    m_watchDebounce.setSingleShot(true);
    m_watchDebounce.setInterval(80);
    connect(&m_watchDebounce, &QTimer::timeout, this, &MidiEngine::tryOpen);
    connect(&m_watch, &QFileSystemWatcher::directoryChanged, this, [this] { m_watchDebounce.start(); });
    connect(&m_watch, &QFileSystemWatcher::fileChanged, this, [this] { m_watchDebounce.start(); });
    tryOpen();
}

MidiEngine::~MidiEngine() {
    closeSequencer();
}

QStringList MidiEngine::availableDevices() const {
    QStringList names;
    for (const Device &device : m_devices)
        names << device.name;
    return names;
}

void MidiEngine::setDeviceIndex(int index) {
    if (index < 0 || index >= m_devices.size() || index == m_deviceIndex)
        return;
    m_userChose = true;
    m_deviceIndex = index;
    connectDevice(m_devices.at(index));
    emit connectionChanged();
}

QString MidiEngine::statusMessage() const {
    if (m_availability == Availability::Missing)
        return tr("ALSA sequencer is not available. Practice on the on-screen keys.");
    if (m_availability == Availability::Failed)
        return tr("Could not open the ALSA sequencer. Practice on the on-screen keys.");
    if (m_connected)
        return tr("Connected to %1").arg(m_deviceName);
    return tr("Waiting for a USB-MIDI keyboard.");
}

void MidiEngine::sendNoteOn(int note, int velocity) {
    sendNoteOn(0, note, velocity);
}

void MidiEngine::sendNoteOff(int note) {
    sendNoteOff(0, note);
}

void MidiEngine::sendNoteOn(int channel, int note, int velocity) {
    output(true, channel, note, velocity);
}

void MidiEngine::sendNoteOff(int channel, int note) {
    output(false, channel, note, 0);
}

void MidiEngine::sendControl(int channel, int cc, int value) {
    MidiOutEvent message;
    message.kind = MidiOutEvent::Control;
    message.channel = qBound(0, channel, 15);
    message.data1 = qBound(0, cc, 127);
    message.data2 = qBound(0, value, 127);
    emitEvent(message);
}

void MidiEngine::sendProgram(int channel, int program) {
    MidiOutEvent message;
    message.kind = MidiOutEvent::Program;
    message.channel = qBound(0, channel, 15);
    message.data1 = qBound(0, program, 127);
    emitEvent(message);
}

void MidiEngine::sendBankAndProgram(int channel, int bankMsb, int bankLsb, int program) {
    sendControl(channel, 0, bankMsb);
    sendControl(channel, 32, bankLsb);
    sendProgram(channel, program);
}

void MidiEngine::sendAllNotesOff(int channel) {
    sendControl(channel, 123, 0);
    sendControl(channel, 120, 0);
}

void MidiEngine::resetKeyboard(int practiceToneIndex) {
    const CasioTone &tone = casioToneAt(practiceToneIndex);
    for (int channel = 0; channel < 16; ++channel) {
        sendAllNotesOff(channel);
        sendControl(channel, 121, 0);
        sendBankAndProgram(channel, 0, kCasioBankLsb, 0);
    }
    // Live playing stays on MIDI channel 1 with the tone the player picked.
    sendBankAndProgram(0, tone.bankMsb, kCasioBankLsb, tone.program);
}

void MidiEngine::sendTestChord() {
    const int notes[] = {60, 64, 67, 72};
    const int generation = ++m_chordGeneration;
    for (int i = 0; i < 4; ++i) {
        const int note = notes[i];
        QTimer::singleShot(i * 180, this, [this, note, generation] {
            if (generation != m_chordGeneration)
                return;
            sendNoteOn(note, 90);
            QTimer::singleShot(150, this, [this, note, generation] {
                if (generation != m_chordGeneration)
                    return;
                sendNoteOff(note);
            });
        });
    }
}

void MidiEngine::tryOpen() {
    if (m_seq)
        return;
    if (!QFileInfo::exists(QStringLiteral("/dev/snd/seq"))) {
        m_availability = Availability::Missing;
        armWatch();
        emit connectionChanged();
        return;
    }
    snd_seq_t *seq = nullptr;
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_DUPLEX, SND_SEQ_NONBLOCK) < 0 || !seq) {
        m_availability = Availability::Failed;
        armWatch();
        emit connectionChanged();
        return;
    }
    snd_seq_set_client_name(seq, "Keyflow");
    const int port = snd_seq_create_simple_port(seq, "Keyflow",
                                                 SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_READ
                                                     | SND_SEQ_PORT_CAP_SUBS_WRITE,
                                                 SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (port < 0) {
        snd_seq_close(seq);
        m_availability = Availability::Failed;
        armWatch();
        emit connectionChanged();
        return;
    }
    m_seq = seq;
    m_port = port;
    m_clientId = snd_seq_client_id(seq);
    // Announce events are how a keyboard arriving later becomes visible.
    snd_seq_connect_from(seq, m_port, SND_SEQ_CLIENT_SYSTEM, SND_SEQ_PORT_SYSTEM_ANNOUNCE);

    const int count = snd_seq_poll_descriptors_count(seq, POLLIN);
    if (count > 0) {
        QVector<pollfd> fds(count);
        const int filled = snd_seq_poll_descriptors(seq, fds.data(), count, POLLIN);
        for (int i = 0; i < filled; ++i) {
            auto *notifier = new QSocketNotifier(int(fds.at(i).fd), QSocketNotifier::Read, this);
            connect(notifier, &QSocketNotifier::activated, this, [this](QSocketDescriptor, QSocketNotifier::Type) { readPending(); });
            m_notifiers.append(notifier);
        }
    }
    m_availability = Availability::Open;
    const auto watched = m_watch.directories() + m_watch.files();
    if (!watched.isEmpty())
        m_watch.removePaths(watched);
    rescan();
}

void MidiEngine::armWatch() {
    QString path = QStringLiteral("/dev/snd/seq");
    while (path != QStringLiteral("/") && !QFileInfo::exists(path)) {
        const int slash = path.lastIndexOf('/');
        path = slash > 0 ? path.left(slash) : QStringLiteral("/");
    }
    if (!QFileInfo(path).isDir())
        path = QFileInfo(path).absolutePath();
    const QStringList have = m_watch.directories();
    if (have.size() == 1 && have.first() == path)
        return;
    if (!have.isEmpty())
        m_watch.removePaths(have);
    if (!path.isEmpty())
        m_watch.addPath(path);
}

void MidiEngine::closeSequencer() {
    for (QSocketNotifier *notifier : std::as_const(m_notifiers))
        delete notifier;
    m_notifiers.clear();
    if (m_seq) {
        disconnectDevice();
        snd_seq_close(seqOf(m_seq));
        m_seq = nullptr;
    }
    m_clientId = -1;
    m_port = -1;
}

void MidiEngine::rescan() {
    auto *seq = seqOf(m_seq);
    if (!seq)
        return;
    snd_seq_client_info_t *clientInfo = nullptr;
    snd_seq_port_info_t *portInfo = nullptr;
    snd_seq_client_info_alloca(&clientInfo);
    snd_seq_port_info_alloca(&portInfo);
    snd_seq_client_info_set_client(clientInfo, -1);

    QList<Device> found;
    while (snd_seq_query_next_client(seq, clientInfo) >= 0) {
        const int client = snd_seq_client_info_get_client(clientInfo);
        if (client == SND_SEQ_CLIENT_SYSTEM || client == m_clientId)
            continue;
        const QString clientName = QString::fromLocal8Bit(snd_seq_client_info_get_name(clientInfo));
        if (clientName.contains(QStringLiteral("Midi Through"), Qt::CaseInsensitive)
            || clientName.compare(QStringLiteral("Keyflow"), Qt::CaseInsensitive) == 0
            || clientName.startsWith(QStringLiteral("PipeWire"), Qt::CaseInsensitive))
            continue;
        Device device;
        device.client = client;
        device.name = clientName;
        snd_seq_port_info_set_client(portInfo, client);
        snd_seq_port_info_set_port(portInfo, -1);
        while (snd_seq_query_next_port(seq, portInfo) >= 0) {
            const unsigned caps = snd_seq_port_info_get_capability(portInfo);
            const bool readable = (caps & SND_SEQ_PORT_CAP_READ) && (caps & SND_SEQ_PORT_CAP_SUBS_READ);
            const bool writable = (caps & SND_SEQ_PORT_CAP_WRITE) && (caps & SND_SEQ_PORT_CAP_SUBS_WRITE);
            if (!readable && !writable)
                continue;
            const int port = snd_seq_port_info_get_port(portInfo);
            const QString portName = QString::fromLocal8Bit(snd_seq_port_info_get_name(portInfo));
            if (readable && device.readPort < 0)
                device.readPort = port;
            if (writable && device.writePort < 0)
                device.writePort = port;
            device.score = std::max(device.score, scoreName(clientName + " " + portName));
            if (!portName.isEmpty() && portName != clientName && device.name == clientName)
                device.name = clientName + " " + portName;
        }
        if (device.readPort >= 0 || device.writePort >= 0)
            found.append(device);
    }
    std::sort(found.begin(), found.end(), [](const Device &a, const Device &b) { return a.score > b.score; });

    int keep = -1;
    if (m_connectedClient >= 0) {
        for (int i = 0; i < found.size(); ++i) {
            if (found.at(i).client == m_connectedClient && found.at(i).readPort == m_connectedRead
                && found.at(i).writePort == m_connectedWrite)
                keep = i;
        }
    }
    m_devices = found;
    if (keep >= 0) {
        m_deviceIndex = keep;
        m_deviceName = found.at(keep).name;
        m_connected = true;
    } else if (!found.isEmpty()) {
        m_userChose = false;
        m_deviceIndex = 0;
        connectDevice(found.first());
    } else {
        disconnectDevice();
        m_deviceIndex = -1;
        m_connected = false;
        m_deviceName.clear();
    }
    emit connectionChanged();
}

void MidiEngine::connectDevice(const Device &device) {
    auto *seq = seqOf(m_seq);
    if (!seq)
        return;
    disconnectDevice();
    if (device.readPort >= 0)
        snd_seq_connect_from(seq, m_port, device.client, device.readPort);
    if (device.writePort >= 0)
        snd_seq_connect_to(seq, m_port, device.client, device.writePort);
    m_connectedClient = device.client;
    m_connectedRead = device.readPort;
    m_connectedWrite = device.writePort;
    m_deviceName = device.name;
    m_connected = true;
}

void MidiEngine::disconnectDevice() {
    auto *seq = seqOf(m_seq);
    if (!seq || m_connectedClient < 0)
        return;
    if (m_connectedRead >= 0)
        snd_seq_disconnect_from(seq, m_port, m_connectedClient, m_connectedRead);
    if (m_connectedWrite >= 0)
        snd_seq_disconnect_to(seq, m_port, m_connectedClient, m_connectedWrite);
    m_connectedClient = -1;
    m_connectedRead = -1;
    m_connectedWrite = -1;
    m_connected = false;
}

void MidiEngine::readPending() {
    auto *seq = seqOf(m_seq);
    if (!seq)
        return;
    snd_seq_event_t *event = nullptr;
    int guard = 0;
    while (guard++ < 1000) {
        const int rc = snd_seq_event_input(seq, &event);
        if (rc < 0 || !event)
            break;
        if (event->source.client == SND_SEQ_CLIENT_SYSTEM) {
            switch (event->type) {
            case SND_SEQ_EVENT_CLIENT_START:
            case SND_SEQ_EVENT_CLIENT_EXIT:
            case SND_SEQ_EVENT_CLIENT_CHANGE:
            case SND_SEQ_EVENT_PORT_START:
            case SND_SEQ_EVENT_PORT_EXIT:
            case SND_SEQ_EVENT_PORT_CHANGE:
                rescan();
                break;
            default:
                break;
            }
            continue;
        }
        if (event->source.client == m_clientId)
            continue;
        if (event->type == SND_SEQ_EVENT_NOTEON && event->data.note.velocity > 0)
            emit noteOnReceived(event->data.note.note, event->data.note.velocity);
        else if (event->type == SND_SEQ_EVENT_NOTEOFF || (event->type == SND_SEQ_EVENT_NOTEON && event->data.note.velocity == 0))
            emit noteOffReceived(event->data.note.note);
        else if (event->type == SND_SEQ_EVENT_CONTROLLER) {
            const int cc = int(event->data.control.param);
            const int value = int(event->data.control.value);
            if (cc == 64)
                emit sustainChanged(value >= 64);
            // SP-34: right sustain (half-pedal), middle sostenuto, left soft.
            if (cc == 64 || cc == 66 || cc == 67)
                emit pedalChanged(cc, value);
        }
    }
}

bool MidiEngine::emitEvent(const MidiOutEvent &message) {
    m_outgoing.append(message);
    if (m_outgoing.size() > 4000)
        m_outgoing.remove(0, m_outgoing.size() - 4000);
    auto *seq = seqOf(m_seq);
    if (!seq || !m_connected)
        return false;
    snd_seq_event_t event;
    snd_seq_ev_clear(&event);
    snd_seq_ev_set_source(&event, m_port);
    snd_seq_ev_set_subs(&event);
    snd_seq_ev_set_direct(&event);
    const int channel = qBound(0, message.channel, 15);
    switch (message.kind) {
    case MidiOutEvent::NoteOn:
        snd_seq_ev_set_noteon(&event, channel, qBound(0, message.data1, 127), qBound(0, message.data2, 127));
        break;
    case MidiOutEvent::NoteOff:
        snd_seq_ev_set_noteoff(&event, channel, qBound(0, message.data1, 127), 0);
        break;
    case MidiOutEvent::Control:
        snd_seq_ev_set_controller(&event, channel, qBound(0, message.data1, 127), qBound(0, message.data2, 127));
        break;
    case MidiOutEvent::Program:
        snd_seq_ev_set_pgmchange(&event, channel, qBound(0, message.data1, 127));
        break;
    }
    if (snd_seq_event_output(seq, &event) < 0)
        return false;
    snd_seq_drain_output(seq);
    return true;
}

bool MidiEngine::output(bool noteOn, int channel, int note, int velocity) {
    MidiOutEvent message;
    message.kind = noteOn ? MidiOutEvent::NoteOn : MidiOutEvent::NoteOff;
    message.channel = qBound(0, channel, 15);
    message.data1 = qBound(0, note, 127);
    message.data2 = qBound(0, velocity, 127);
    return emitEvent(message);
}
