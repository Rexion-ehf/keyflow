#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QSocketNotifier>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

// ALSA sequencer client. Subscribes to the system announce port so a USB-MIDI
// keyboard is connected when it appears, and reads events from the sequencer's
// poll descriptor. With no /dev/snd/seq (a container, a test) it stays quiet.
class MidiEngine : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected NOTIFY connectionChanged)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY connectionChanged)
    Q_PROPERTY(QStringList availableDevices READ availableDevices NOTIFY connectionChanged)
    Q_PROPERTY(int deviceIndex READ deviceIndex WRITE setDeviceIndex NOTIFY connectionChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY connectionChanged)

public:
    explicit MidiEngine(QObject *parent = nullptr);
    ~MidiEngine() override;

    bool connected() const { return m_connected; }
    QString deviceName() const { return m_deviceName; }
    QStringList availableDevices() const;
    int deviceIndex() const { return m_deviceIndex; }
    void setDeviceIndex(int index);
    QString statusMessage() const;

    Q_INVOKABLE void sendNoteOn(int note, int velocity = 96);
    Q_INVOKABLE void sendNoteOff(int note);
    Q_INVOKABLE void sendTestChord();

signals:
    void connectionChanged();
    void noteOnReceived(int note, int velocity);
    void noteOffReceived(int note);
    // Damper threshold, kept so older listeners still see the pedal as up or down.
    void sustainChanged(bool down);
    // CC 64 sustain, CC 66 sostenuto, CC 67 soft. Value is the raw 0..127 position.
    void pedalChanged(int cc, int value);

private:
    struct Device {
        int client = -1;
        int readPort = -1;
        int writePort = -1;
        QString name;
        int score = 0;
    };

    enum class Availability { Missing, Failed, Open };

    void tryOpen();
    void armWatch();
    void closeSequencer();
    void rescan();
    void connectDevice(const Device &device);
    void disconnectDevice();
    void readPending();
    bool output(bool noteOn, int note, int velocity);

    void *m_seq = nullptr;
    int m_clientId = -1;
    int m_port = -1;
    QList<QSocketNotifier *> m_notifiers;
    QList<Device> m_devices;
    int m_deviceIndex = -1;
    int m_connectedClient = -1;
    int m_connectedRead = -1;
    int m_connectedWrite = -1;
    QString m_deviceName;
    bool m_connected = false;
    bool m_userChose = false;
    Availability m_availability = Availability::Missing;
    int m_chordGeneration = 0;
    QFileSystemWatcher m_watch;
    QTimer m_watchDebounce;
};
