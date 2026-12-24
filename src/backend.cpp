#include "backend.h"

#include "portalfilepicker.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTime>
#include <QUrl>
#include <QWindow>

#include <signal.h>
#include <sys/types.h>

namespace {

QString noteName(int midi) {
    static const char *names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    if (midi < 0 || midi > 127)
        return QString::number(midi);
    return QString::fromLatin1(names[midi % 12]) + QString::number(midi / 12 - 1);
}

QVariantList intsToList(const QVector<int> &notes) {
    QVariantList list;
    for (int note : notes)
        list.append(note);
    return list;
}

QString cleanStem(const QString &fileName) {
    QString stem = QFileInfo(fileName).completeBaseName();
    stem.replace(QLatin1Char('_'), QLatin1Char(' '));
    stem.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return stem.trimmed();
}

// A manifest path is either beside the .mid files ("foo.mid") or relative to
// the folder that contains that directory ("midi/foo.mid").
QString resolveMidiFile(const QDir &midiDir, const QString &file) {
    if (file.isEmpty())
        return {};
    const QFileInfo given(file);
    QStringList candidates;
    if (given.isAbsolute())
        candidates << file;
    else {
        candidates << midiDir.absoluteFilePath(file);
        candidates << QDir(midiDir.absolutePath() + QStringLiteral("/..")).absoluteFilePath(file);
    }
    for (const QString &candidate : candidates) {
        const QFileInfo info(candidate);
        if (info.isFile())
            return info.canonicalFilePath();
    }
    return {};
}

int computerMidi(int key) {
    switch (key) {
    case Qt::Key_A: return 60;
    case Qt::Key_W: return 61;
    case Qt::Key_S: return 62;
    case Qt::Key_E: return 63;
    case Qt::Key_D: return 64;
    case Qt::Key_F: return 65;
    case Qt::Key_T: return 66;
    case Qt::Key_G: return 67;
    case Qt::Key_Y: return 68;
    case Qt::Key_H: return 69;
    case Qt::Key_U: return 70;
    case Qt::Key_J: return 71;
    case Qt::Key_K: return 72;
    case Qt::Key_O: return 73;
    case Qt::Key_L: return 74;
    case Qt::Key_P: return 75;
    case Qt::Key_Semicolon: return 76;
    default: return -1;
    }
}

} // namespace

Backend::Backend(FilePicker *picker, QObject *parent)
    : QObject(parent), m_picker(picker ? picker : new PortalFilePicker(this)), m_midi(this) {
    m_timer.setInterval(16);
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &Backend::onTick);
    m_flashTimer.setSingleShot(true);
    connect(&m_flashTimer, &QTimer::timeout, this, [this] {
        m_flash.clear();
        m_flashKind.clear();
        emit feedbackChanged();
    });
    m_recordTick.setInterval(1000);
    connect(&m_recordTick, &QTimer::timeout, this, [this] {
        ++m_recordingSeconds;
        emit recordingChanged();
    });
    m_audio2midi.setStandardInputFile(QProcess::nullDevice());
    m_pwRecord.setStandardInputFile(QProcess::nullDevice());
    m_pactl.setStandardInputFile(QProcess::nullDevice());
    connect(&m_audio2midi, &QProcess::finished, this, &Backend::onAudio2MidiFinished);
    connect(&m_audio2midi, &QProcess::errorOccurred, this, &Backend::onAudio2MidiError);
    connect(&m_pwRecord, &QProcess::finished, this, &Backend::onPwRecordFinished);
    connect(&m_pwRecord, &QProcess::errorOccurred, this, &Backend::onPwRecordError);
    connect(&m_pactl, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (!m_awaitingSink)
            return;
        m_awaitingSink = false;
        QString target;
        if (code == 0 && status == QProcess::NormalExit) {
            const QString sink = QString::fromUtf8(m_pactl.readAllStandardOutput()).trimmed();
            if (!sink.isEmpty())
                target = sink + QStringLiteral(".monitor");
        }
        spawnPwRecord(m_pwRecordBin, target);
    });
    connect(&m_pactl, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (!m_awaitingSink)
            return;
        if (error != QProcess::FailedToStart)
            return;
        m_awaitingSink = false;
        spawnPwRecord(m_pwRecordBin, {});
    });
    if (qApp)
        qApp->installEventFilter(this);

    connect(&m_midi, &MidiEngine::noteOnReceived, this, [this](int note, int velocity) {
        ingest(note, velocity, true, QStringLiteral("device"), m_midi.deviceName());
        if (m_outputMode == OutputMode::PcSpeakers || m_outputMode == OutputMode::Both)
            m_synth.noteOn(note, velocity);
    });
    connect(&m_midi, &MidiEngine::noteOffReceived, this, [this](int note) {
        ingest(note, 0, false, QStringLiteral("device"), m_midi.deviceName());
        if (m_outputMode == OutputMode::PcSpeakers || m_outputMode == OutputMode::Both)
            m_synth.noteOff(note);
    });
    connect(&m_midi, &MidiEngine::pedalChanged, this, [this](int cc, int value) {
        applyPedal(cc, value, QStringLiteral("device"), m_midi.deviceName());
    });
    m_midiWasConnected = m_midi.connected();
    connect(&m_midi, &MidiEngine::connectionChanged, this, [this] {
        const bool wasPc = pcAudioFor(m_midiWasConnected);
        const bool wasMidi = midiAudioFor(m_midiWasConnected);
        m_midiWasConnected = m_midi.connected();
        emit midiChanged();
        finishOutputChange(wasPc, wasMidi);
    });
    connect(m_picker, &FilePicker::openSelected, this, [this](const QUrl &url) {
        m_portalError.clear();
        const QString path = url.toLocalFile();
        if (path.isEmpty()) {
            m_readFailed = true;
            m_loadPath = url.toString();
            emit statusChanged();
            return;
        }
        loadMidiFile(path);
    });
    connect(m_picker, &FilePicker::failed, this, [this](const QString &message) {
        m_portalError = message;
        emit statusChanged();
    });

    const QVector<MidiSong> songs = MidiFile::builtInSongs();
    for (int i = 0; i < songs.size(); ++i) {
        Entry entry;
        entry.song = songs.at(i);
        entry.builtIn = i;
        entry.loaded = true;
        m_entries.append(entry);
    }
    scanLibrary();
    rebuildPlaylists();
    applySong();
    nextDrill();
}

Backend::~Backend() {
    silenceDemo();
    m_synth.allNotesOff();
    m_audio2midi.disconnect();
    m_pwRecord.disconnect();
    m_pactl.disconnect();
    if (m_audio2midi.state() != QProcess::NotRunning) {
        m_audio2midi.kill();
        m_audio2midi.waitForFinished(1000);
    }
    if (m_pwRecord.state() != QProcess::NotRunning) {
        m_pwRecord.kill();
        m_pwRecord.waitForFinished(1000);
    }
    if (m_pactl.state() != QProcess::NotRunning) {
        m_pactl.kill();
        m_pactl.waitForFinished(1000);
    }
    if (qApp)
        qApp->removeEventFilter(this);
}

void Backend::setView(int view) {
    view = qBound(0, view, 2);
    if (view == m_view)
        return;
    m_view = view;
    emit viewChanged();
    updateTargets();
}

QString Backend::titleFor(const Entry &entry) const {
    switch (entry.builtIn) {
    case 0: return tr("Ode to Joy (Two Hands)");
    case 1: return tr("Für Elise (Opening Theme)");
    case 2: return tr("Twinkle Twinkle (Warmup)");
    case 3: return tr("C Major Two-Hand Scale");
    case 4: return tr("Canon in D (Arpeggio)");
    default: return entry.song.title;
    }
}

QString Backend::groupFor(const Entry &entry) const {
    if (entry.builtIn >= 0)
        return tr("Built-in");
    return entry.group;
}

QStringList Backend::songTitles() const {
    QStringList titles;
    for (const Entry &entry : m_entries)
        titles << titleFor(entry);
    return titles;
}

void Backend::setSongIndex(int index) {
    if (index < 0 || index >= m_entries.size() || index == m_songIndex)
        return;
    m_songIndex = index;
    ensureLoaded(index);
    applySong();
    emit songsChanged();
}

QString Backend::songTitle() const {
    if (m_songIndex < 0 || m_songIndex >= m_entries.size())
        return {};
    return titleFor(m_entries.at(m_songIndex));
}

QString Backend::songGroup() const {
    if (m_songIndex < 0 || m_songIndex >= m_entries.size())
        return {};
    return groupFor(m_entries.at(m_songIndex));
}

QStringList Backend::playlistNames() const {
    QStringList names;
    names << tr("Single Song");
    for (const Playlist &pl : m_playlists) {
        const QString label = pl.builtInAll ? tr("All Songs") : pl.name;
        names << QStringLiteral("%1 (%2)").arg(label).arg(pl.songIndices.size());
    }
    return names;
}

QString Backend::playlistPositionLabel() const {
    if (!playlistActive())
        return {};
    return QStringLiteral("%1 / %2").arg(m_playlistPos + 1).arg(m_playlistOrder.size());
}

void Backend::rebuildPlaylists() {
    QString keepName;
    bool keepAll = false;
    if (m_playlistIndex > 0 && m_playlistIndex - 1 < m_playlists.size()) {
        keepName = m_playlists.at(m_playlistIndex - 1).name;
        keepAll = m_playlists.at(m_playlistIndex - 1).builtInAll;
    }

    QMap<QString, QVector<int>> byGroup;
    QStringList groupOrder;
    QVector<int> allIndices;
    for (int i = 0; i < m_entries.size(); ++i) {
        allIndices.append(i);
        const QString grp = groupFor(m_entries.at(i));
        if (!byGroup.contains(grp))
            groupOrder << grp;
        byGroup[grp].append(i);
    }

    auto rankGroup = [](const QString &g) -> int {
        if (g.contains(QLatin1String("Christmas"), Qt::CaseInsensitive))
            return 0;
        if (g.contains(QLatin1String("Iceland"), Qt::CaseInsensitive))
            return 1;
        if (g.contains(QLatin1String("Modern"), Qt::CaseInsensitive))
            return 2;
        if (g.contains(QLatin1String("Movies"), Qt::CaseInsensitive))
            return 3;
        if (g.contains(QLatin1String("Vocaloid"), Qt::CaseInsensitive) || g.contains(QLatin1String("Miku"), Qt::CaseInsensitive))
            return 4;
        if (g.contains(QLatin1String("Dune"), Qt::CaseInsensitive))
            return 5;
        if (g.contains(QLatin1String("Commander Keen"), Qt::CaseInsensitive))
            return 6;
        if (g.contains(QLatin1String("Amstrad"), Qt::CaseInsensitive))
            return 7;
        if (g.contains(QLatin1String("Classical"), Qt::CaseInsensitive))
            return 8;
        return 20;
    };
    std::stable_sort(groupOrder.begin(), groupOrder.end(), [&](const QString &a, const QString &b) {
        const int ra = rankGroup(a);
        const int rb = rankGroup(b);
        return ra != rb ? ra < rb : a.localeAwareCompare(b) < 0;
    });

    m_playlists.clear();
    for (const QString &g : std::as_const(groupOrder)) {
        Playlist pl;
        pl.name = g;
        pl.songIndices = byGroup.value(g);
        m_playlists.append(pl);
    }
    if (!allIndices.isEmpty()) {
        Playlist allPl;
        allPl.name = QStringLiteral("All Songs");
        allPl.songIndices = allIndices;
        allPl.builtInAll = true;
        m_playlists.append(allPl);
    }

    int nextIdx = 0;
    if (keepAll) {
        for (int i = 0; i < m_playlists.size(); ++i) {
            if (m_playlists.at(i).builtInAll) {
                nextIdx = i + 1;
                break;
            }
        }
    } else if (!keepName.isEmpty()) {
        for (int i = 0; i < m_playlists.size(); ++i) {
            if (m_playlists.at(i).name == keepName) {
                nextIdx = i + 1;
                break;
            }
        }
    }
    m_playlistIndex = nextIdx;
    buildPlaylistOrder();
    emit playlistChanged();
}

void Backend::buildPlaylistOrder() {
    m_playlistOrder.clear();
    m_playlistPos = 0;
    if (m_playlistIndex <= 0 || m_playlistIndex - 1 >= m_playlists.size())
        return;
    m_playlistOrder = m_playlists.at(m_playlistIndex - 1).songIndices;
    if (m_shuffleEnabled && m_playlistOrder.size() > 1) {
        auto *rng = QRandomGenerator::global();
        for (int i = m_playlistOrder.size() - 1; i > 0; --i) {
            const int j = rng->bounded(i + 1);
            std::swap(m_playlistOrder[i], m_playlistOrder[j]);
        }
    }
    const int cur = m_playlistOrder.indexOf(m_songIndex);
    if (cur >= 0)
        m_playlistPos = cur;
}

void Backend::setPlaylistIndex(int index) {
    index = qBound(0, index, m_playlists.size());
    if (index == m_playlistIndex)
        return;
    const bool keepRunning = m_playing;
    m_playlistIndex = index;
    if (m_playlistIndex > 0)
        m_loopEnabled = true;
    buildPlaylistOrder();
    if (playlistActive()) {
        m_playlistPos = 0;
        const int target = m_playlistOrder.first();
        m_songIndex = target;
        ensureLoaded(target);
        applySong();
        emit songsChanged();
        if (keepRunning)
            setPlaying(true);
    }
    emit playlistChanged();
}

void Backend::setLoopEnabled(bool on) {
    if (m_loopEnabled == on)
        return;
    m_loopEnabled = on;
    emit playlistChanged();
}

void Backend::setShuffleEnabled(bool on) {
    if (m_shuffleEnabled == on)
        return;
    m_shuffleEnabled = on;
    buildPlaylistOrder();
    emit playlistChanged();
}

void Backend::toggleLoop() {
    setLoopEnabled(!m_loopEnabled);
}

void Backend::toggleShuffle() {
    setShuffleEnabled(!m_shuffleEnabled);
}

void Backend::stepPlaylist(int delta, bool keepRunning) {
    if (!playlistActive()) {
        if (m_loopEnabled) {
            restart();
            if (keepRunning)
                setPlaying(true);
        } else {
            setPlaying(false);
        }
        return;
    }
    int next = m_playlistPos + delta;
    if (next >= m_playlistOrder.size()) {
        if (!m_loopEnabled) {
            setPlaying(false);
            return;
        }
        if (m_shuffleEnabled && m_playlistOrder.size() > 1) {
            auto *rng = QRandomGenerator::global();
            for (int i = m_playlistOrder.size() - 1; i > 0; --i) {
                const int j = rng->bounded(i + 1);
                std::swap(m_playlistOrder[i], m_playlistOrder[j]);
            }
        }
        next = 0;
    } else if (next < 0) {
        next = m_loopEnabled ? (m_playlistOrder.size() - 1) : 0;
    }
    m_playlistPos = next;
    const int target = m_playlistOrder.at(m_playlistPos);
    m_songIndex = target;
    ensureLoaded(target);
    applySong();
    emit songsChanged();
    emit playlistChanged();
    if (keepRunning)
        setPlaying(true);
}

void Backend::nextTrack() {
    stepPlaylist(1, m_playing || m_demoMode);
}

void Backend::previousTrack() {
    stepPlaylist(-1, m_playing || m_demoMode);
}

bool Backend::startPlaylistByName(const QString &query, bool autoDemoPlay) {
    const QString needle = query.trimmed();
    if (needle.isEmpty())
        return false;
    int match = -1;
    for (int i = 0; i < m_playlists.size(); ++i) {
        const QString label = m_playlists.at(i).builtInAll ? tr("All Songs") : m_playlists.at(i).name;
        if (label.compare(needle, Qt::CaseInsensitive) == 0
            || m_playlists.at(i).name.compare(needle, Qt::CaseInsensitive) == 0) {
            match = i + 1;
            break;
        }
    }
    if (match < 0) {
        for (int i = 0; i < m_playlists.size(); ++i) {
            const QString label = m_playlists.at(i).builtInAll ? tr("All Songs") : m_playlists.at(i).name;
            if (label.contains(needle, Qt::CaseInsensitive)
                || m_playlists.at(i).name.contains(needle, Qt::CaseInsensitive)) {
                match = i + 1;
                break;
            }
        }
    }
    if (match < 0)
        return false;
    m_playlistIndex = match;
    m_loopEnabled = true;
    buildPlaylistOrder();
    if (!m_playlistOrder.isEmpty()) {
        m_playlistPos = 0;
        m_songIndex = m_playlistOrder.first();
        ensureLoaded(m_songIndex);
        applySong();
        emit songsChanged();
    }
    emit playlistChanged();
    if (autoDemoPlay) {
        setView(0);
        setDemoMode(true);
        setPlaying(true);
    }
    return true;
}

QVariantList Backend::filteredSongs() const {
    const QStringList terms = m_songFilter.toLower().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    struct Row {
        int index = 0;
        QString title;
        QString group;
    };
    QVector<Row> matches;
    matches.reserve(m_entries.size());
    for (int i = 0; i < m_entries.size(); ++i) {
        const QString title = titleFor(m_entries.at(i));
        const QString group = groupFor(m_entries.at(i));
        if (!terms.isEmpty()) {
            const QString hay = (title + QLatin1Char(' ') + group).toLower();
            bool matchesFilter = true;
            for (const QString &term : terms) {
                if (!hay.contains(term)) {
                    matchesFilter = false;
                    break;
                }
            }
            if (!matchesFilter)
                continue;
        }
        matches.append({i, title, group});
    }

    // ListView sections fragment when the same group appears twice. Keep the
    // first-seen group order, and the original order inside each group.
    QStringList groupOrder;
    QHash<QString, QVector<Row>> buckets;
    for (const Row &row : matches) {
        if (!buckets.contains(row.group))
            groupOrder.append(row.group);
        buckets[row.group].append(row);
    }
    QVariantList list;
    list.reserve(matches.size());
    for (const QString &group : groupOrder) {
        for (const Row &row : buckets.value(group)) {
            QVariantMap map;
            map.insert(QStringLiteral("index"), row.index);
            map.insert(QStringLiteral("title"), row.title);
            map.insert(QStringLiteral("group"), row.group);
            list.append(map);
        }
    }
    return list;
}

void Backend::setDifficulty(int difficulty) {
    difficulty = qBound(0, difficulty, 3);
    if (difficulty == m_difficulty)
        return;
    m_difficulty = difficulty;
    applySong();
    emit songsChanged();
    emit difficultyChanged();
}

void Backend::setSongFilter(const QString &filter) {
    if (filter == m_songFilter)
        return;
    m_songFilter = filter;
    emit songFilterChanged();
}

void Backend::setPlaying(bool on) {
    if (m_playing == on)
        return;
    m_playing = on;
    if (on) {
        m_clock.restart();
        refreshWaiting();
        if (m_demoMode)
            autoplayDemo();
        if (!m_waiting)
            m_timer.start();
    } else {
        m_timer.stop();
        if (m_waiting) {
            m_waiting = false;
            m_waitingLabel.clear();
            emit waitingChanged();
        }
    }
    emit playingChanged();
    updateTargets();
}

void Backend::togglePlaying() {
    setPlaying(!m_playing);
}

void Backend::setTempoScale(double scale) {
    scale = qBound(0.4, scale, 1.5);
    if (qAbs(scale - m_tempoScale) < 0.0001)
        return;
    m_tempoScale = scale;
    emit tempoScaleChanged();
}

void Backend::setWaitMode(bool on) {
    if (m_waitMode == on)
        return;
    m_waitMode = on;
    if (!on) {
        if (m_waiting) {
            m_waiting = false;
            m_waitingLabel.clear();
        }
        if (m_playing) {
            m_clock.restart();
            m_timer.start();
        }
    } else if (m_playing && !m_demoMode) {
        const double gate = nextGate();
        if (gate >= 0 && m_songTime > gate) {
            m_songTime = gate;
            emit songTimeChanged();
        }
        refreshWaiting();
    }
    emit waitingChanged();
    updateTargets();
}

void Backend::toggleWaitMode() {
    setWaitMode(!m_waitMode);
}

void Backend::setDemoMode(bool on) {
    if (m_demoMode == on)
        return;
    m_demoMode = on;
    if (!on)
        silenceDemo();
    refreshWaiting();
    if (on && m_playing)
        autoplayDemo();
    emit demoModeChanged();
    updateTargets();
}

void Backend::toggleDemoMode() {
    setDemoMode(!m_demoMode);
}

void Backend::restart() {
    silenceDemo();
    for (PlayNote &note : m_notes)
        note.state = 0;
    m_songTime = 0;
    m_hits = 0;
    m_wrong = 0;
    m_streak = 0;
    m_mark = Mark::None;
    m_playedMidi = -1;
    m_expected.clear();
    m_flash.clear();
    m_flashKind.clear();
    emit songTimeChanged();
    emit statsChanged();
    emit feedbackChanged();
    emit activeNotesChanged();
    if (m_playing) {
        m_clock.restart();
        refreshWaiting();
        if (m_demoMode)
            autoplayDemo();
    } else if (m_waiting) {
        m_waiting = false;
        m_waitingLabel.clear();
        emit waitingChanged();
    }
    updateTargets();
}

double Backend::accuracyPercent() const {
    const int total = m_hits + m_wrong;
    if (total <= 0)
        return 100;
    return 100.0 * m_hits / double(total);
}

QString Backend::lastFeedback() const {
    switch (m_mark) {
    case Mark::Perfect: return tr("PERFECT!");
    case Mark::Good: return tr("GOOD");
    case Mark::Early: return tr("EARLY");
    case Mark::Late: return tr("LATE");
    case Mark::Miss: return tr("MISS");
    case Mark::Wrong: return tr("WRONG NOTE");
    case Mark::None: return {};
    }
    return {};
}

QString Backend::lastFeedbackKind() const {
    switch (m_mark) {
    case Mark::Perfect:
    case Mark::Good: return QStringLiteral("good");
    case Mark::Early:
    case Mark::Late: return QStringLiteral("warn");
    case Mark::Miss:
    case Mark::Wrong: return QStringLiteral("bad");
    case Mark::None: return {};
    }
    return {};
}

QString Backend::lastFeedbackDetail() const {
    if (m_mark != Mark::Wrong || m_playedMidi < 0)
        return {};
    const QString played = noteName(m_playedMidi);
    if (m_expected.isEmpty())
        return tr("Played %1").arg(played);
    QStringList expected;
    for (int midi : m_expected)
        expected << noteName(midi);
    return tr("Played %1 · expected %2").arg(played, expected.join(QStringLiteral(" + ")));
}

QVariantList Backend::flashNotes() const {
    return intsToList(m_flash);
}

QVariantList Backend::pressedNotes() const {
    return intsToList(m_pressed);
}

QVariantList Backend::previewNotes() const {
    return intsToList(m_preview);
}

QVariantList Backend::activeNotes() const {
    QVariantList list;
    for (const PlayNote &note : m_notes) {
        QVariantMap map;
        map.insert(QStringLiteral("midi"), note.midi);
        map.insert(QStringLiteral("startMs"), note.startMs);
        map.insert(QStringLiteral("durationMs"), note.durationMs);
        map.insert(QStringLiteral("hand"), note.rightHand ? QStringLiteral("right") : QStringLiteral("left"));
        map.insert(QStringLiteral("state"), note.state == 1 ? QStringLiteral("hit") : note.state == 2 ? QStringLiteral("miss") : QStringLiteral("upcoming"));
        map.insert(QStringLiteral("name"), noteName(note.midi));
        map.insert(QStringLiteral("id"), note.id);
        list.append(map);
    }
    return list;
}

QVariantList Backend::targetNotes() const {
    return intsToList(m_targets);
}

void Backend::setKeyboardRange(int range) {
    range = qBound(0, range, 2);
    if (range == m_range)
        return;
    m_range = range;
    emit keyboardRangeChanged();
}

int Backend::rangeStart() const {
    if (m_range == 1)
        return 36;
    if (m_range == 2)
        return 21;
    return 48;
}

int Backend::rangeEnd() const {
    if (m_range == 1)
        return 96;
    if (m_range == 2)
        return 108;
    return 83;
}

void Backend::setDrillMode(const QString &mode) {
    if (mode != QLatin1String("notes") && mode != QLatin1String("chords") && mode != QLatin1String("scales")
        && mode != QLatin1String("intervals"))
        return;
    if (mode == m_drillMode)
        return;
    m_drillMode = mode;
    nextDrill();
}

QString Backend::drillTitle() const {
    if (m_drillMode == QLatin1String("chords"))
        return tr("Chord Builder");
    if (m_drillMode == QLatin1String("scales"))
        return tr("Scale Trainer");
    if (m_drillMode == QLatin1String("intervals"))
        return tr("Interval Trainer");
    return tr("Note Sight-Reading");
}

QString Backend::chordName(int id) const {
    switch (id) {
    case 0: return tr("C Major");
    case 1: return tr("D Minor");
    case 2: return tr("E Minor");
    case 3: return tr("F Major");
    case 4: return tr("G Major");
    case 5: return tr("A Minor");
    case 6: return tr("G7");
    case 7: return tr("Cmaj7");
    default: return {};
    }
}

QString Backend::scaleName(int id) const {
    switch (id) {
    case 0: return tr("C Major");
    case 1: return tr("G Major");
    case 2: return tr("A Natural Minor");
    case 3: return tr("C Blues");
    default: return {};
    }
}

QString Backend::intervalName(int id) const {
    switch (id) {
    case 0: return tr("Major 3rd");
    case 1: return tr("Perfect 4th");
    case 2: return tr("Perfect 5th");
    case 3: return tr("Minor 3rd");
    case 4: return tr("Octave");
    default: return {};
    }
}

QString Backend::drillPrompt() const {
    if (m_drillMode == QLatin1String("chords"))
        return tr("Play %1").arg(chordName(m_chordId));
    if (m_drillMode == QLatin1String("scales")) {
        const int shown = m_step < m_sequence.size() ? m_sequence.at(m_step) : m_sequence.value(m_sequence.size() - 1, 60);
        return tr("%1 scale · next %2").arg(scaleName(m_scaleId), noteName(shown));
    }
    if (m_drillMode == QLatin1String("intervals"))
        return tr("%1 above %2").arg(intervalName(m_intervalId), noteName(m_root));
    return tr("Play the note on the staff");
}

QString Backend::drillHint() const {
    if (!m_showHints || m_sequence.isEmpty())
        return {};
    QStringList names;
    for (int midi : m_sequence)
        names << noteName(midi);
    return names.join(QStringLiteral("  "));
}

QString Backend::drillStatus() const {
    if (m_drillSolved)
        return tr("Solved. Press N for the next one.");
    if (m_drillFailed)
        return tr("Wrong note");
    return {};
}

QString Backend::drillStatusKind() const {
    if (m_drillSolved)
        return QStringLiteral("good");
    if (m_drillFailed)
        return QStringLiteral("bad");
    return {};
}

QVariantList Backend::drillTargetNotes() const {
    return intsToList(m_sequence);
}

QVariantList Backend::drillRemainingNotes() const {
    if (m_drillMode == QLatin1String("scales")) {
        if (m_drillSolved || m_step >= m_sequence.size())
            return {};
        return {m_sequence.at(m_step)};
    }
    return intsToList(m_remaining);
}

QVariantList Backend::drillStaffNotes() const {
    if (m_drillMode == QLatin1String("scales")) {
        if (!m_drillSolved && m_step < m_sequence.size())
            return {m_sequence.at(m_step)};
        if (!m_sequence.isEmpty())
            return {m_sequence.last()};
    }
    return intsToList(m_sequence);
}

QString Backend::drillClef() const {
    bool low = false;
    bool high = false;
    for (const QVariant &note : drillStaffNotes()) {
        if (note.toInt() >= 60)
            high = true;
        else
            low = true;
    }
    if (low && high)
        return QStringLiteral("grand");
    if (low)
        return QStringLiteral("bass");
    return QStringLiteral("treble");
}

void Backend::setDrillShowHints(bool on) {
    if (m_showHints == on)
        return;
    m_showHints = on;
    emit drillChanged();
}

double Backend::drillAvgMs() const {
    if (m_solvedCount <= 0)
        return 0;
    return m_solveMsTotal / m_solvedCount;
}

QString Backend::loadError() const {
    if (!m_portalError.isEmpty())
        return m_portalError;
    if (m_readFailed)
        return tr("Could not read %1").arg(m_loadPath);
    if (m_parseError != MidiError::Ok)
        return describe(m_parseError);
    return {};
}

QString Backend::actionMessage() const {
    if (m_action == Action::SentChord)
        return tr("Sent a C major arpeggio.");
    if (m_action == Action::NoKeyboard)
        return tr("No MIDI keyboard is connected.");
    return {};
}

QUrl Backend::musicFontUrl() const {
    const QString path = QStringLiteral("/usr/share/fonts/noto/NotoMusic-Regular.ttf");
    if (QFileInfo::exists(path))
        return QUrl::fromLocalFile(path);
    return {};
}

bool Backend::pcAudioFor(bool connected) const {
    if (m_outputMode == OutputMode::PcSpeakers || m_outputMode == OutputMode::Both)
        return true;
    if (m_outputMode == OutputMode::Auto)
        return !connected;
    return false;
}

bool Backend::midiAudioFor(bool connected) const {
    if (!connected || m_outputMode == OutputMode::PcSpeakers)
        return false;
    return m_outputMode == OutputMode::Auto || m_outputMode == OutputMode::MidiKeyboard
        || m_outputMode == OutputMode::Both;
}

void Backend::finishOutputChange(bool wasPc, bool wasMidi) {
    if (wasPc && !pcAudioActive())
        m_synth.allNotesOff();
    if (wasMidi && !midiOutputActive())
        releaseMidiOutput();
    if (pcAudioActive())
        syncSynthPedals();
    emit outputModeChanged();
}

void Backend::syncSynthPedals() {
    m_synth.setSustain(m_sustainValue);
    m_synth.setSoft(m_softValue >= 64);
}

void Backend::releaseMidiOutput() {
    const QVector<int> notes = m_midiSent;
    m_midiSent.clear();
    for (int midi : notes)
        m_midi.sendNoteOff(midi);
}

void Backend::sendOutputNoteOn(int midi, int velocity) {
    if (midi < 0 || midi > 127)
        return;
    velocity = qBound(1, velocity, 127);
    if (pcAudioActive())
        m_synth.noteOn(midi, velocity);
    if (!midiOutputActive())
        return;
    m_midi.sendNoteOn(midi, velocity);
    if (!m_midiSent.contains(midi))
        m_midiSent.append(midi);
}

void Backend::sendOutputNoteOff(int midi) {
    if (midi < 0 || midi > 127)
        return;
    if (pcAudioActive())
        m_synth.noteOff(midi);
    if (m_midiSent.removeOne(midi))
        m_midi.sendNoteOff(midi);
}

void Backend::setOutputMode(int mode) {
    mode = qBound(0, mode, 3);
    if (mode == int(m_outputMode))
        return;
    const bool wasPc = pcAudioActive();
    const bool wasMidi = midiOutputActive();
    m_outputMode = static_cast<OutputMode>(mode);
    finishOutputChange(wasPc, wasMidi);
}

void Backend::cycleOutputMode() {
    setOutputMode((int(m_outputMode) + 1) % 4);
}

void Backend::setComputerKeys(bool on) {
    if (m_computerKeys == on)
        return;
    m_computerKeys = on;
    emit computerKeysChanged();
}

void Backend::setCaptureComputerKeys(bool on) {
    if (m_captureKeys == on)
        return;
    m_captureKeys = on;
    emit captureChanged();
}

void Backend::openMidi() {
    m_portalError.clear();
    m_picker->openMidi();
}

void Backend::importAudio(bool addHarmony) {
    QWindow *parent = QGuiApplication::focusWindow();
    if (!parent) {
        const auto windows = QGuiApplication::allWindows();
        if (!windows.isEmpty())
            parent = windows.first();
    }
    m_picker->pickAudio(parent, [this, addHarmony](const QString &path) {
        if (path.isEmpty())
            return;
        transcribeAudioFile(path, false, addHarmony);
    });
}

QString Backend::resolveAudio2Midi() const {
    const QString env = qEnvironmentVariable("KEYFLOW_AUDIO2MIDI_BIN");
    if (!env.isEmpty())
        return env;
    const QString found = QStandardPaths::findExecutable(QStringLiteral("audio2midi"));
    if (!found.isEmpty())
        return found;
    const QString home = QDir::homePath() + QStringLiteral("/.local/bin/audio2midi");
    if (QFileInfo::exists(home))
        return home;
    return {};
}

QString Backend::resolvePwRecord() const {
    const QString env = qEnvironmentVariable("KEYFLOW_PW_RECORD_BIN");
    if (!env.isEmpty())
        return env;
    return QStandardPaths::findExecutable(QStringLiteral("pw-record"));
}

QString Backend::midiOutputDir() const {
    if (qEnvironmentVariableIsSet("KEYFLOW_MIDI_DIR")) {
        const QString value = qEnvironmentVariable("KEYFLOW_MIDI_DIR");
        if (value.isEmpty() || value == QLatin1String("none"))
            return QDir::tempPath();
        return value;
    }
    return QDir::homePath() + QStringLiteral("/.local/share/keyflow/midi");
}

QString Backend::uniqueMidiPath(const QString &stem) const {
    const QString directory = midiOutputDir();
    QDir().mkpath(directory);
    QString path = QDir(directory).filePath(stem + QStringLiteral(".mid"));
    int n = 2;
    while (QFileInfo::exists(path))
        path = QDir(directory).filePath(stem + QStringLiteral("-%1.mid").arg(n++));
    return path;
}

void Backend::transcribeAudioFile(const QString &audioPath, bool humMode, bool addHarmony) {
    if (m_transcribing)
        return;
    m_portalError.clear();
    emit statusChanged();
    const QString bin = resolveAudio2Midi();
    if (bin.isEmpty() || !QFileInfo::exists(bin) || !QFileInfo(bin).isExecutable()) {
        m_portalError = tr("audio2midi is required to import audio or transcribe humming. Install it and try again.");
        emit statusChanged();
        return;
    }
    if (audioPath.isEmpty() || !QFileInfo::exists(audioPath)) {
        m_portalError = tr("Could not read %1").arg(audioPath);
        emit statusChanged();
        return;
    }

    QString stem = QFileInfo(audioPath).completeBaseName();
    if (stem.isEmpty())
        stem = QStringLiteral("hum");
    m_pendingMidiOut = uniqueMidiPath(stem);

    QStringList args{QFileInfo(audioPath).absoluteFilePath()};
    if (humMode)
        args << QStringLiteral("--hum");
    if (addHarmony)
        args << QStringLiteral("--harmony");
    args << QStringLiteral("--out") << m_pendingMidiOut << QStringLiteral("--json");

    m_detectedKey.clear();
    m_detectedBpm = 0;
    m_detectedScale.clear();
    m_recommendedChords.clear();
    m_hasHarmonyInfo = false;
    emit harmonyChanged();

    m_transcribing = true;
    m_transcribeStatus = tr("Transcribing…");
    m_audioLocker = std::make_shared<QEventLoopLocker>();
    emit transcribingChanged();
    m_audio2midi.start(bin, args);
}

void Backend::finishTranscribe(const QString &error) {
    if (!m_transcribing)
        return;
    m_transcribing = false;
    m_transcribeStatus.clear();
    m_audioLocker.reset();
    if (!error.isEmpty()) {
        m_portalError = error;
        emit statusChanged();
    }
    emit transcribingChanged();
}

void Backend::applyHarmony(const QJsonObject &object) {
    m_detectedKey = object.value(QStringLiteral("key")).toString();
    m_detectedBpm = object.value(QStringLiteral("bpm")).toDouble();
    m_detectedScale.clear();
    for (const QJsonValue &note : object.value(QStringLiteral("scale")).toArray())
        m_detectedScale << note.toString();
    m_recommendedChords.clear();
    for (const QJsonValue &value : object.value(QStringLiteral("chords")).toArray()) {
        if (!value.isObject())
            continue;
        const QJsonObject chord = value.toObject();
        QVariantMap map;
        map.insert(QStringLiteral("bar"), chord.value(QStringLiteral("bar")).toInt());
        map.insert(QStringLiteral("chord"), chord.value(QStringLiteral("chord")).toString());
        QStringList notes;
        for (const QJsonValue &note : chord.value(QStringLiteral("notes")).toArray())
            notes << note.toString();
        map.insert(QStringLiteral("notes"), notes);
        QStringList alternatives;
        for (const QJsonValue &note : chord.value(QStringLiteral("alternatives")).toArray())
            alternatives << note.toString();
        map.insert(QStringLiteral("alternatives"), alternatives);
        m_recommendedChords.append(map);
    }
    m_hasHarmonyInfo = !m_detectedKey.isEmpty() || !m_recommendedChords.isEmpty();
    emit harmonyChanged();
}

void Backend::onAudio2MidiFinished(int code, QProcess::ExitStatus status) {
    if (!m_transcribing)
        return;
    const QByteArray out = m_audio2midi.readAllStandardOutput();
    const QByteArray err = m_audio2midi.readAllStandardError();
    const QJsonDocument doc = QJsonDocument::fromJson(out);
    const QJsonObject object = doc.object();
    if (status != QProcess::NormalExit || code != 0) {
        QString message = object.value(QStringLiteral("error")).toString();
        if (message.isEmpty())
            message = QString::fromUtf8(err).trimmed();
        if (message.isEmpty())
            message = tr("audio2midi failed.");
        finishTranscribe(message);
        return;
    }
    if (object.contains(QStringLiteral("error"))) {
        finishTranscribe(object.value(QStringLiteral("error")).toString());
        return;
    }
    applyHarmony(object);
    QString midiPath = object.value(QStringLiteral("midi")).toString();
    if (midiPath.isEmpty() || !QFileInfo::exists(midiPath))
        midiPath = m_pendingMidiOut;
    finishTranscribe({});
    if (!loadMidiFile(midiPath))
        return;
    setView(0);
}

void Backend::onAudio2MidiError(QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart)
        return;
    finishTranscribe(tr("Could not start audio2midi."));
}

void Backend::startRecording(bool desktopAudio) {
    if (m_recording || m_transcribing)
        return;
    m_portalError.clear();
    emit statusChanged();
    const QString bin = resolvePwRecord();
    if (bin.isEmpty() || !QFileInfo::exists(bin) || !QFileInfo(bin).isExecutable()) {
        m_portalError = tr("pw-record is required to record audio. Install PipeWire and try again.");
        emit statusChanged();
        return;
    }
    m_recordPath = QDir::temp().filePath(QStringLiteral("keyflow-hum-%1.wav").arg(QDateTime::currentMSecsSinceEpoch()));
    // Touch the destination so a recorder killed before it opens the file
    // still leaves a path transcribeAudioFile can read.
    QFile::remove(m_recordPath);
    QFile wav(m_recordPath);
    if (wav.open(QIODevice::WriteOnly))
        wav.close();
    m_harmonyOnStop = true;
    m_transcribeOnStop = false;
    m_pwRecordBin = bin;
    if (desktopAudio) {
        m_awaitingSink = true;
        m_recordLocker = std::make_shared<QEventLoopLocker>();
        m_pactl.start(QStringLiteral("pactl"), {QStringLiteral("get-default-sink")});
        return;
    }
    spawnPwRecord(bin, {});
}

void Backend::spawnPwRecord(const QString &bin, const QString &target) {
    if (m_recording)
        return;
    QStringList args{QStringLiteral("--rate"), QStringLiteral("22050"), QStringLiteral("--channels"),
                     QStringLiteral("1")};
    if (!target.isEmpty())
        args << QStringLiteral("--target") << target;
    args << m_recordPath;
    m_recordLocker = std::make_shared<QEventLoopLocker>();
    m_recording = true;
    m_recordingSeconds = 0;
    m_recordTick.start();
    emit recordingChanged();
    m_pwRecord.start(bin, args);
}

void Backend::stopRecordProcess() {
    if (m_pwRecord.state() == QProcess::NotRunning)
        return;
    const qint64 pid = m_pwRecord.processId();
    if (pid > 0)
        ::kill(static_cast<pid_t>(pid), SIGINT);
    const int generation = ++m_recordGeneration;
    QTimer::singleShot(400, this, [this, generation] {
        if (generation != m_recordGeneration)
            return;
        if (m_pwRecord.state() != QProcess::NotRunning)
            m_pwRecord.terminate();
        QTimer::singleShot(400, this, [this, generation] {
            if (generation != m_recordGeneration)
                return;
            if (m_pwRecord.state() != QProcess::NotRunning)
                m_pwRecord.kill();
        });
    });
}

void Backend::stopRecordingAndTranscribe(bool addHarmony) {
    if (!m_recording)
        return;
    m_harmonyOnStop = addHarmony;
    m_transcribeOnStop = true;
    stopRecordProcess();
}

void Backend::cancelRecording() {
    m_transcribeOnStop = false;
    m_awaitingSink = false;
    if (m_pactl.state() != QProcess::NotRunning)
        m_pactl.kill();
    if (!m_recording) {
        m_recordLocker.reset();
        return;
    }
    stopRecordProcess();
}

void Backend::onPwRecordFinished(int code, QProcess::ExitStatus status) {
    Q_UNUSED(code);
    Q_UNUSED(status);
    if (!m_recording)
        return;
    const bool transcribe = m_transcribeOnStop;
    const bool harmony = m_harmonyOnStop;
    const QString wav = m_recordPath;
    m_recording = false;
    m_recordTick.stop();
    m_transcribeOnStop = false;
    ++m_recordGeneration;
    m_recordLocker.reset();
    emit recordingChanged();
    if (transcribe)
        transcribeAudioFile(wav, true, harmony);
    else if (!wav.isEmpty())
        QFile::remove(wav);
}

void Backend::onPwRecordError(QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart)
        return;
    m_recording = false;
    m_recordTick.stop();
    m_recordLocker.reset();
    m_portalError = tr("Could not start pw-record.");
    emit recordingChanged();
    emit statusChanged();
}

void Backend::clearHarmonyInfo() {
    if (!m_hasHarmonyInfo && m_detectedKey.isEmpty() && m_recommendedChords.isEmpty())
        return;
    m_detectedKey.clear();
    m_detectedBpm = 0;
    m_detectedScale.clear();
    m_recommendedChords.clear();
    m_hasHarmonyInfo = false;
    emit harmonyChanged();
}

bool Backend::loadMidiFile(const QString &path) {
    m_portalError.clear();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        m_readFailed = true;
        m_parseError = MidiError::Ok;
        m_loadPath = path;
        emit statusChanged();
        return false;
    }
    const QByteArray bytes = file.readAll();
    MidiSong song = MidiFile::parse(bytes, QFileInfo(path).completeBaseName());
    if (!song.ok() || song.notes.isEmpty()) {
        m_readFailed = false;
        m_parseError = song.ok() ? MidiError::BadTrack : song.error;
        m_loadPath = path;
        emit statusChanged();
        return false;
    }
    m_readFailed = false;
    m_parseError = MidiError::Ok;
    m_loadPath.clear();
    adopt(song, -1, QFileInfo(path).dir().dirName());
    emit statusChanged();
    return true;
}

void Backend::sendTestChord() {
    if (!pcAudioActive() && !midiOutputActive()) {
        m_action = Action::NoKeyboard;
        emit statusChanged();
        return;
    }
    const int notes[] = {60, 64, 67, 72};
    const int generation = ++m_chordGeneration;
    for (int i = 0; i < 4; ++i) {
        const int note = notes[i];
        QTimer::singleShot(i * 180, this, [this, note, generation] {
            if (generation != m_chordGeneration)
                return;
            sendOutputNoteOn(note, 90);
            QTimer::singleShot(150, this, [this, note, generation] {
                if (generation != m_chordGeneration)
                    return;
                sendOutputNoteOff(note);
            });
        });
    }
    m_action = Action::SentChord;
    emit statusChanged();
}

void Backend::simulateNoteOn(int midi) {
    ingest(midi, 96, true, QStringLiteral("computer"), {});
    sendOutputNoteOn(midi, 96);
}

void Backend::simulateNoteOff(int midi) {
    ingest(midi, 0, false, QStringLiteral("computer"), {});
    sendOutputNoteOff(midi);
}

void Backend::simulatePedal(int cc, int value) {
    applyPedal(cc, value, QStringLiteral("computer"), {});
}

void Backend::nextDrill() {
    ++m_hearGeneration;
    m_preview.clear();
    emit previewChanged();
    m_drillSolved = false;
    m_drillFailed = false;
    m_step = 0;
    m_sequence.clear();
    m_remaining.clear();
    auto *random = QRandomGenerator::global();
    if (m_drillMode == QLatin1String("chords")) {
        int id = random->bounded(8);
        if (id == m_chordId)
            id = (id + 1) % 8;
        m_chordId = id;
        m_sequence = chordPitches(id);
    } else if (m_drillMode == QLatin1String("scales")) {
        int id = random->bounded(4);
        if (id == m_scaleId)
            id = (id + 1) % 4;
        m_scaleId = id;
        m_sequence = scalePitches(id);
    } else if (m_drillMode == QLatin1String("intervals")) {
        int id = random->bounded(5);
        if (id == m_intervalId)
            id = (id + 1) % 5;
        m_intervalId = id;
        const int roots[] = {60, 62, 64, 65, 67, 69};
        int root = roots[random->bounded(6)];
        if (root == m_root)
            root = roots[(random->bounded(6) + 1) % 6];
        m_root = root;
        const int semis[] = {4, 5, 7, 3, 12};
        m_sequence = {m_root, m_root + semis[id]};
    } else {
        const bool bass = random->bounded(2) == 0;
        const int low = bass ? 40 : 60;
        const int high = bass ? 59 : 81;
        int note = low + random->bounded(high - low + 1);
        if (!m_sequence.isEmpty() && note == m_sequence.first())
            note = low + (note - low + 1) % (high - low + 1);
        m_sequence = {note};
    }
    m_remaining = m_sequence;
    m_drillClock.restart();
    emit drillChanged();
}

void Backend::hearDrill() {
    if (m_sequence.isEmpty())
        return;
    m_action = (pcAudioActive() || midiOutputActive()) ? Action::None : Action::NoKeyboard;
    emit statusChanged();
    const int generation = ++m_hearGeneration;
    m_preview.clear();
    emit previewChanged();
    for (int i = 0; i < m_sequence.size(); ++i) {
        const int note = m_sequence.at(i);
        QTimer::singleShot(i * 170, this, [this, note, generation] {
            if (generation != m_hearGeneration)
                return;
            sendOutputNoteOn(note, 86);
            if (!m_preview.contains(note))
                m_preview.append(note);
            emit previewChanged();
            QTimer::singleShot(140, this, [this, note, generation] {
                sendOutputNoteOff(note);
                if (generation != m_hearGeneration)
                    return;
                m_preview.removeAll(note);
                emit previewChanged();
            });
        });
    }
}

void Backend::retranslate() {
    emit songsChanged();
    emit songFilterChanged();
    emit playlistChanged();
    emit feedbackChanged();
    emit waitingChanged();
    emit drillChanged();
    emit statusChanged();
    emit midiChanged();
    if (m_transcribing)
        m_transcribeStatus = tr("Transcribing…");
    emit transcribingChanged();
    emit recordingChanged();
    emit harmonyChanged();
}

void Backend::loadSong(const MidiSong &song) {
    adopt(song, -1);
}

void Backend::advanceBy(double musicalMs) {
    if (musicalMs <= 0) {
        refreshWaiting();
        return;
    }
    if (m_waiting) {
        refreshWaiting();
        return;
    }
    const double target = m_songTime + musicalMs;
    if (m_waitMode && m_playing && !m_demoMode) {
        const double gate = nextGate();
        if (gate >= 0 && target >= gate - 0.0001) {
            const bool moved = qAbs(m_songTime - gate) > 0.0001;
            m_songTime = gate;
            if (moved)
                emit songTimeChanged();
            refreshWaiting();
            updateTargets();
            return;
        }
    }
    m_songTime = target;
    if (m_demoMode && m_playing)
        autoplayDemo();
    else if (!m_demoMode && !m_waitMode)
        judgeMisses();
    emit songTimeChanged();
    updateTargets();
    if (m_playing && m_durationMs > 0 && m_songTime > m_durationMs + 500) {
        if (playlistActive()) {
            stepPlaylist(1, true);
        } else if (m_loopEnabled) {
            restart();
            setPlaying(true);
        } else {
            setPlaying(false);
        }
    }
}

void Backend::clockTick(double realMs) {
    if (!m_playing || m_waiting || realMs <= 0)
        return;
    advanceBy(realMs * m_tempoScale);
}

bool Backend::eventFilter(QObject *watched, QEvent *event) {
    Q_UNUSED(watched);
    if (!m_captureKeys)
        return false;
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)
        return false;
    const auto *key = static_cast<const QKeyEvent *>(event);
    if (key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return false;
    const int midi = computerMidi(key->key());
    if (midi < 0)
        return false;
    if (key->isAutoRepeat())
        return true;
    if (event->type() == QEvent::KeyPress)
        simulateNoteOn(midi);
    else
        simulateNoteOff(midi);
    return true;
}

void Backend::scanLibrary() {
    QStringList directories;
    if (qEnvironmentVariableIsSet("KEYFLOW_MIDI_DIR")) {
        const QString value = qEnvironmentVariable("KEYFLOW_MIDI_DIR");
        // "none" keeps tests (and a deliberate opt-out) on the built-in songs.
        if (value.isEmpty() || value == QLatin1String("none"))
            return;
        directories << value;
    } else {
        const QString home = QDir::homePath();
        directories << home + QStringLiteral("/.local/share/keyflow/midi");
        directories << home + QStringLiteral("/Music/midi");
    }
    for (const QString &directory : directories)
        scanDirectory(directory);
}

void Backend::scanDirectory(const QString &directory) {
    const QDir dir(directory);
    if (!dir.exists())
        return;
    QSet<QString> seen;
    auto add = [&](const QString &title, const QString &group, const QString &path) {
        const QString canonical = QFileInfo(path).canonicalFilePath();
        if (canonical.isEmpty() || seen.contains(canonical))
            return;
        seen.insert(canonical);
        Entry entry;
        entry.song.title = title.isEmpty() ? cleanStem(canonical) : title;
        entry.group = group.isEmpty() ? dir.dirName() : group;
        entry.path = canonical;
        entry.loaded = false;
        entry.builtIn = -1;
        m_entries.append(entry);
    };

    const QString manifestPath = dir.filePath(QStringLiteral("manifest.json"));
    if (QFileInfo::exists(manifestPath)) {
        QFile file(manifestPath);
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonArray array = QJsonDocument::fromJson(file.readAll()).array();
            for (const QJsonValue &value : array) {
                if (!value.isObject())
                    continue;
                const QJsonObject object = value.toObject();
                const QString path = resolveMidiFile(dir, object.value(QStringLiteral("file")).toString());
                if (path.isEmpty())
                    continue;
                add(object.value(QStringLiteral("title")).toString().trimmed(),
                    object.value(QStringLiteral("group")).toString().trimmed(), path);
            }
        }
    }

    const QStringList names = dir.entryList(QDir::Files, QDir::Name);
    for (const QString &name : names) {
        const QString lower = name.toLower();
        if (!lower.endsWith(QLatin1String(".mid")) && !lower.endsWith(QLatin1String(".midi")))
            continue;
        add(cleanStem(name), dir.dirName(), dir.absoluteFilePath(name));
    }
}

void Backend::ensureLoaded(int index) {
    Entry &entry = m_entries[index];
    auto clearError = [this] {
        if (!m_readFailed && m_parseError == MidiError::Ok && m_loadPath.isEmpty() && m_portalError.isEmpty())
            return;
        m_readFailed = false;
        m_parseError = MidiError::Ok;
        m_loadPath.clear();
        m_portalError.clear();
        emit statusChanged();
    };
    if (entry.loaded || entry.path.isEmpty()) {
        clearError();
        return;
    }
    QFile file(entry.path);
    if (!file.open(QIODevice::ReadOnly)) {
        m_readFailed = true;
        m_parseError = MidiError::Ok;
        m_loadPath = entry.path;
        m_portalError.clear();
        emit statusChanged();
        return;
    }
    const QString title = entry.song.title;
    MidiSong song = MidiFile::parse(file.readAll(), title);
    song.title = title;
    if (!song.ok() || song.notes.isEmpty()) {
        m_readFailed = false;
        m_parseError = song.ok() ? MidiError::BadTrack : song.error;
        m_loadPath = entry.path;
        entry.song.notes.clear();
        entry.song.durationMs = 0;
        m_portalError.clear();
        emit statusChanged();
        return;
    }
    entry.song = song;
    entry.loaded = true;
    clearError();
}

void Backend::autoplayDemo() {
    if (!m_demoMode)
        return;
    QVector<int> flashed;
    for (PlayNote &note : m_notes) {
        if (note.state != 0 || note.startMs > m_songTime + 0.0001)
            continue;
        note.state = 1;
        flashed.append(note.midi);
        sendOutputNoteOn(note.midi, 88);
        m_demoSounding.append(note.midi);
        const int midi = note.midi;
        const int generation = m_demoGeneration;
        const int holdMs = qMax(1, qRound(note.durationMs / m_tempoScale));
        QTimer::singleShot(holdMs, this, [this, midi, generation] {
            if (generation != m_demoGeneration)
                return;
            sendOutputNoteOff(midi);
            m_demoSounding.removeOne(midi);
        });
    }
    if (flashed.isEmpty())
        return;
    m_flash = flashed;
    m_flashKind = QStringLiteral("good");
    m_flashTimer.start(240);
    emit feedbackChanged();
    emit activeNotesChanged();
}

void Backend::silenceDemo() {
    ++m_demoGeneration;
    const QVector<int> sounding = m_demoSounding;
    m_demoSounding.clear();
    for (int midi : sounding)
        sendOutputNoteOff(midi);
}

void Backend::adopt(const MidiSong &song, int builtIn, const QString &group) {
    Entry entry;
    entry.song = song;
    entry.builtIn = builtIn;
    entry.group = group;
    entry.loaded = true;
    m_entries.append(entry);
    m_songIndex = m_entries.size() - 1;
    rebuildPlaylists();
    applySong();
    emit songsChanged();
    emit songFilterChanged();
}

void Backend::applySong() {
    silenceDemo();
    const bool wasPlaying = m_playing;
    m_timer.stop();
    m_playing = false;
    m_notes.clear();
    m_durationMs = 0;
    m_rawSong = MidiSong();
    m_song = MidiSong();
    if (m_songIndex >= 0 && m_songIndex < m_entries.size()) {
        m_rawSong = m_entries.at(m_songIndex).song;
        m_song = arrangeForDifficulty(m_rawSong, static_cast<Difficulty>(m_difficulty));
        m_durationMs = m_song.durationMs;
        for (const MidiNote &note : m_song.notes) {
            PlayNote play;
            play.midi = note.midi;
            play.startMs = note.startMs;
            play.durationMs = note.durationMs;
            play.rightHand = note.rightHand;
            play.id = m_nextId++;
            m_notes.append(play);
        }
    }
    m_songTime = 0;
    m_hits = 0;
    m_wrong = 0;
    m_streak = 0;
    m_mark = Mark::None;
    m_playedMidi = -1;
    m_expected.clear();
    m_flash.clear();
    m_flashKind.clear();
    m_waiting = false;
    m_waitingLabel.clear();
    m_targets.clear();
    if (wasPlaying)
        emit playingChanged();
    emit songTimeChanged();
    emit statsChanged();
    emit feedbackChanged();
    emit waitingChanged();
    emit activeNotesChanged();
    emit targetNotesChanged();
}

void Backend::onTick() {
    clockTick(double(m_clock.restart()));
}

void Backend::ingest(int midi, int velocity, bool on, const QString &sourceKey, const QString &sourceName) {
    if (midi < 0 || midi > 127)
        return;
    if (!on) {
        m_pressed.removeAll(midi);
        logEvent(sourceKey, sourceName, QStringLiteral("off"), midi, 0);
        emit pressedNotesChanged();
        return;
    }
    const bool fresh = !m_pressed.contains(midi);
    if (fresh)
        m_pressed.append(midi);
    logEvent(sourceKey, sourceName, QStringLiteral("on"), midi, velocity);
    emit pressedNotesChanged();
    if (!fresh)
        return;
    if (m_view == 1)
        judgeDrill(midi);
    else if (m_view == 0 && m_playing && !m_demoMode)
        judgePlay(midi);
}

void Backend::judgePlay(int midi) {
    if (m_demoMode)
        return;
    int best = -1;
    double bestAbs = 1e9;
    double bestDelta = 0;
    for (int i = 0; i < m_notes.size(); ++i) {
        if (m_notes.at(i).state != 0 || m_notes.at(i).midi != midi)
            continue;
        const double delta = m_songTime - m_notes.at(i).startMs;
        const double ad = qAbs(delta);
        if (ad <= 280.0 && ad < bestAbs) {
            best = i;
            bestAbs = ad;
            bestDelta = delta;
        }
    }
    if (best < 0) {
        score(Mark::Wrong);
        showMark(Mark::Wrong, midi);
        return;
    }
    m_notes[best].state = 1;
    Mark mark = Mark::Late;
    if (bestAbs <= 80.0)
        mark = Mark::Perfect;
    else if (bestAbs <= 170.0)
        mark = Mark::Good;
    else
        mark = bestDelta < 0 ? Mark::Early : Mark::Late;
    score(mark);
    showMark(mark, midi);
    emit activeNotesChanged();
    refreshWaiting();
    updateTargets();
}

void Backend::judgeMisses() {
    if (m_demoMode)
        return;
    bool any = false;
    int last = -1;
    for (PlayNote &note : m_notes) {
        if (note.state != 0 || m_songTime <= note.startMs + 280.0)
            continue;
        note.state = 2;
        score(Mark::Miss);
        last = note.midi;
        any = true;
    }
    if (!any)
        return;
    showMark(Mark::Miss, last);
    emit activeNotesChanged();
    updateTargets();
}

void Backend::judgeDrill(int midi) {
    if (m_drillSolved)
        return;
    const auto wrong = [this, midi] {
        m_flash = {midi};
        m_flashKind = QStringLiteral("bad");
        m_flashTimer.start(240);
        emit feedbackChanged();
        failDrill();
    };
    if (m_drillMode == QLatin1String("scales")) {
        if (m_step >= m_sequence.size())
            return;
        if (midi != m_sequence.at(m_step)) {
            wrong();
            return;
        }
        ++m_step;
        m_drillFailed = false;
        m_flash = {midi};
        m_flashKind = QStringLiteral("good");
        m_flashTimer.start(180);
        emit feedbackChanged();
        if (m_step >= m_sequence.size())
            solveDrill();
        else
            emit drillChanged();
        return;
    }
    const int index = m_remaining.indexOf(midi);
    if (index < 0) {
        if (!m_sequence.contains(midi))
            wrong();
        return;
    }
    m_remaining.removeAt(index);
    m_drillFailed = false;
    m_flash = {midi};
    m_flashKind = QStringLiteral("good");
    m_flashTimer.start(180);
    emit feedbackChanged();
    if (m_remaining.isEmpty())
        solveDrill();
    else
        emit drillChanged();
}

void Backend::score(Mark mark) {
    if (mark == Mark::Miss || mark == Mark::Wrong) {
        ++m_wrong;
        m_streak = 0;
    } else {
        ++m_hits;
        if (mark == Mark::Perfect || mark == Mark::Good)
            ++m_streak;
        else
            m_streak = 0;
    }
    emit statsChanged();
}

void Backend::showMark(Mark mark, int midi) {
    m_mark = mark;
    m_playedMidi = midi;
    m_expected = mark == Mark::Wrong ? expectedMidis() : QVector<int>{};
    m_flash = {midi};
    if (mark == Mark::Perfect || mark == Mark::Good)
        m_flashKind = QStringLiteral("good");
    else if (mark == Mark::Early || mark == Mark::Late)
        m_flashKind = QStringLiteral("warn");
    else
        m_flashKind = QStringLiteral("bad");
    m_flashTimer.start(240);
    emit feedbackChanged();
}

void Backend::refreshWaiting() {
    QStringList names;
    bool wait = false;
    if (m_waitMode && m_playing && !m_demoMode) {
        const double gate = nextGate();
        if (gate >= 0 && m_songTime >= gate - 0.05) {
            for (const PlayNote &note : m_notes) {
                if (note.state == 0 && qAbs(note.startMs - gate) <= 40.0)
                    names << noteName(note.midi);
            }
            wait = !names.isEmpty();
        }
    }
    const QString label = names.join(QStringLiteral(" + "));
    const bool changed = wait != m_waiting || label != m_waitingLabel;
    m_waiting = wait;
    m_waitingLabel = label;
    if (m_waiting)
        m_timer.stop();
    else if (m_playing && !m_timer.isActive()) {
        m_clock.restart();
        m_timer.start();
    }
    if (changed)
        emit waitingChanged();
}

void Backend::updateTargets() {
    QVector<int> next;
    if (m_view == 0) {
        for (const PlayNote &note : m_notes) {
            if (note.state != 0)
                continue;
            const double delta = note.startMs - m_songTime;
            if (delta <= 450.0 && delta >= -40.0)
                next.append(note.midi);
        }
    }
    if (next == m_targets)
        return;
    m_targets = next;
    emit targetNotesChanged();
}

double Backend::nextGate() const {
    double gate = -1;
    for (const PlayNote &note : m_notes) {
        if (note.state == 0 && (gate < 0 || note.startMs < gate))
            gate = note.startMs;
    }
    return gate;
}

QVector<int> Backend::expectedMidis() const {
    const double gate = nextGate();
    QVector<int> notes;
    if (gate < 0)
        return notes;
    for (const PlayNote &note : m_notes) {
        if (note.state == 0 && qAbs(note.startMs - gate) <= 40.0)
            notes.append(note.midi);
    }
    return notes;
}

void Backend::failDrill() {
    m_drillFailed = true;
    m_drillStreak = 0;
    emit drillChanged();
}

void Backend::solveDrill() {
    m_drillSolved = true;
    m_drillFailed = false;
    ++m_drillStreak;
    ++m_solvedCount;
    m_solveMsTotal += double(m_drillClock.elapsed());
    m_remaining.clear();
    emit drillChanged();
}

void Backend::logEvent(const QString &sourceKey, const QString &sourceName, const QString &kind, int midi, int velocity,
                       const QString &label) {
    QVariantMap row;
    row.insert(QStringLiteral("time"), QTime::currentTime().toString(QStringLiteral("HH:mm:ss")));
    row.insert(QStringLiteral("sourceKey"), sourceKey);
    row.insert(QStringLiteral("sourceName"), sourceName);
    row.insert(QStringLiteral("kind"), kind);
    row.insert(QStringLiteral("name"), label.isEmpty() ? (midi >= 0 ? noteName(midi) : QString()) : label);
    row.insert(QStringLiteral("midi"), midi);
    row.insert(QStringLiteral("velocity"), velocity);
    row.insert(QStringLiteral("sustain"), m_sustainValue >= 64);
    m_log.prepend(row);
    while (m_log.size() > 40)
        m_log.removeLast();
    emit logChanged();
}

void Backend::applyPedal(int cc, int value, const QString &sourceKey, const QString &sourceName) {
    value = qBound(0, value, 127);
    QString label;
    if (cc == 67) {
        if (m_softValue == value)
            return;
        m_softValue = value;
        label = tr("Soft (CC67)");
    } else if (cc == 66) {
        if (m_sostenutoValue == value)
            return;
        m_sostenutoValue = value;
        label = tr("Sostenuto (CC66)");
    } else if (cc == 64) {
        if (m_sustainValue == value)
            return;
        m_sustainValue = value;
        label = tr("Sustain (CC64) %1%").arg(qRound(value * 100.0 / 127.0));
    } else {
        return;
    }
    logEvent(sourceKey, sourceName, QStringLiteral("pedal"), -1, value, label);
    emit pedalsChanged();
    if (cc == 64)
        emit sustainChanged();
    if (!pcAudioActive())
        return;
    if (cc == 64)
        m_synth.setSustain(m_sustainValue);
    else if (cc == 67)
        m_synth.setSoft(m_softValue >= 64);
}

QString Backend::describe(MidiError error) const {
    switch (error) {
    case MidiError::Empty: return tr("The file is empty");
    case MidiError::NotMidi: return tr("Not a Standard MIDI file");
    case MidiError::Truncated: return tr("The MIDI file is truncated");
    case MidiError::UnsupportedFormat: return tr("Only MIDI format 0 and 1 are supported");
    case MidiError::Smpte: return tr("SMPTE time division is not supported");
    case MidiError::BadTrack: return tr("A track in the MIDI file is invalid");
    case MidiError::Ok: return {};
    }
    return {};
}

QVector<int> Backend::chordPitches(int id) const {
    static const int table[8][4] = {
        {60, 64, 67, -1}, {62, 65, 69, -1}, {64, 67, 71, -1}, {65, 69, 72, -1},
        {67, 71, 74, -1}, {69, 72, 76, -1}, {67, 71, 74, 77}, {60, 64, 67, 71},
    };
    QVector<int> notes;
    if (id < 0 || id > 7)
        return notes;
    for (int note : table[id]) {
        if (note >= 0)
            notes.append(note);
    }
    return notes;
}

QVector<int> Backend::scalePitches(int id) const {
    static const int major[] = {60, 62, 64, 65, 67, 69, 71, 72};
    static const int gMajor[] = {67, 69, 71, 72, 74, 76, 78, 79};
    static const int minor[] = {69, 71, 72, 74, 76, 77, 79, 81};
    static const int blues[] = {60, 63, 65, 66, 67, 70, 72};
    const int *notes = major;
    int count = 8;
    if (id == 1)
        notes = gMajor;
    else if (id == 2)
        notes = minor;
    else if (id == 3) {
        notes = blues;
        count = 7;
    } else if (id != 0)
        return {};
    return QVector<int>(notes, notes + count);
}
