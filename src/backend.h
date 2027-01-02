#pragma once

#include <QElapsedTimer>
#include <QEventLoopLocker>
#include <QJsonObject>
#include <QKeyEvent>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVector>
#include <memory>

#include "audiosynth.h"
#include "casiotone.h"
#include "fingering.h"
#include "filepicker.h"
#include "midiengine.h"
#include "midifile.h"

// Practice state: falling notes, wait-for-keys, the four drills, and the MIDI log.
// Displayed values are properties. QML never calls a getter to read what it shows.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(int view READ view WRITE setView NOTIFY viewChanged)
    Q_PROPERTY(QStringList songTitles READ songTitles NOTIFY songsChanged)
    Q_PROPERTY(int songIndex READ songIndex WRITE setSongIndex NOTIFY songsChanged)
    Q_PROPERTY(QString songTitle READ songTitle NOTIFY songsChanged)
    Q_PROPERTY(QVariantList filteredSongs READ filteredSongs NOTIFY songFilterChanged)
    Q_PROPERTY(QString songFilter READ songFilter WRITE setSongFilter NOTIFY songFilterChanged)
    Q_PROPERTY(int totalSongCount READ totalSongCount NOTIFY songsChanged)
    Q_PROPERTY(QString songGroup READ songGroup NOTIFY songsChanged)
    Q_PROPERTY(QStringList playlistNames READ playlistNames NOTIFY playlistChanged)
    Q_PROPERTY(int playlistIndex READ playlistIndex WRITE setPlaylistIndex NOTIFY playlistChanged)
    Q_PROPERTY(bool playlistActive READ playlistActive NOTIFY playlistChanged)
    Q_PROPERTY(bool loopEnabled READ loopEnabled WRITE setLoopEnabled NOTIFY playlistChanged)
    Q_PROPERTY(bool songLoop READ songLoop WRITE setSongLoop NOTIFY songLoopChanged)
    Q_PROPERTY(double loopStart READ loopStart NOTIFY songLoopChanged)
    Q_PROPERTY(double loopEnd READ loopEnd NOTIFY songLoopChanged)
    Q_PROPERTY(bool sectionLoop READ sectionLoop NOTIFY songLoopChanged)
    Q_PROPERTY(int songLoopCount READ songLoopCount NOTIFY songLoopChanged)
    Q_PROPERTY(bool shuffleEnabled READ shuffleEnabled WRITE setShuffleEnabled NOTIFY playlistChanged)
    Q_PROPERTY(QString playlistPositionLabel READ playlistPositionLabel NOTIFY playlistChanged)
    Q_PROPERTY(double songDuration READ songDuration NOTIFY songsChanged)
    Q_PROPERTY(int difficulty READ difficulty WRITE setDifficulty NOTIFY difficultyChanged)
    Q_PROPERTY(int rawNoteCount READ rawNoteCount NOTIFY songsChanged)
    Q_PROPERTY(int activeNoteCount READ activeNoteCount NOTIFY songsChanged)
    Q_PROPERTY(bool demoMode READ demoMode WRITE setDemoMode NOTIFY demoModeChanged)
    Q_PROPERTY(double songTime READ songTime NOTIFY songTimeChanged)
    Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY playingChanged)
    Q_PROPERTY(double tempoScale READ tempoScale WRITE setTempoScale NOTIFY tempoScaleChanged)
    Q_PROPERTY(bool waitMode READ waitMode WRITE setWaitMode NOTIFY waitingChanged)
    Q_PROPERTY(bool waitingForKeys READ waitingForKeys NOTIFY waitingChanged)
    Q_PROPERTY(QString waitingLabel READ waitingLabel NOTIFY waitingChanged)
    Q_PROPERTY(int hits READ hits NOTIFY statsChanged)
    Q_PROPERTY(int wrongCount READ wrongCount NOTIFY statsChanged)
    Q_PROPERTY(int streak READ streak NOTIFY statsChanged)
    Q_PROPERTY(double accuracyPercent READ accuracyPercent NOTIFY statsChanged)
    Q_PROPERTY(QString lastFeedback READ lastFeedback NOTIFY feedbackChanged)
    Q_PROPERTY(QString lastFeedbackKind READ lastFeedbackKind NOTIFY feedbackChanged)
    Q_PROPERTY(QString lastFeedbackDetail READ lastFeedbackDetail NOTIFY feedbackChanged)
    Q_PROPERTY(QVariantList flashNotes READ flashNotes NOTIFY feedbackChanged)
    Q_PROPERTY(QString flashKind READ flashKind NOTIFY feedbackChanged)
    Q_PROPERTY(QVariantList pressedNotes READ pressedNotes NOTIFY pressedNotesChanged)
    Q_PROPERTY(QVariantList previewNotes READ previewNotes NOTIFY previewChanged)
    Q_PROPERTY(QVariantList activeNotes READ activeNotes NOTIFY activeNotesChanged)
    Q_PROPERTY(QVariantList targetNotes READ targetNotes NOTIFY targetNotesChanged)
    Q_PROPERTY(bool softDown READ softDown NOTIFY pedalsChanged)
    Q_PROPERTY(bool sostenutoDown READ sostenutoDown NOTIFY pedalsChanged)
    Q_PROPERTY(int sustainValue READ sustainValue NOTIFY pedalsChanged)
    Q_PROPERTY(bool sustainDown READ sustainDown NOTIFY sustainChanged)
    Q_PROPERTY(int keyboardRange READ keyboardRange WRITE setKeyboardRange NOTIFY keyboardRangeChanged)
    Q_PROPERTY(int rangeStart READ rangeStart NOTIFY keyboardRangeChanged)
    Q_PROPERTY(int rangeEnd READ rangeEnd NOTIFY keyboardRangeChanged)
    Q_PROPERTY(QString drillMode READ drillMode WRITE setDrillMode NOTIFY drillChanged)
    Q_PROPERTY(QString drillTitle READ drillTitle NOTIFY drillChanged)
    Q_PROPERTY(QString drillPrompt READ drillPrompt NOTIFY drillChanged)
    Q_PROPERTY(QString drillHint READ drillHint NOTIFY drillChanged)
    Q_PROPERTY(QString drillStatus READ drillStatus NOTIFY drillChanged)
    Q_PROPERTY(QString drillStatusKind READ drillStatusKind NOTIFY drillChanged)
    Q_PROPERTY(QVariantList drillTargetNotes READ drillTargetNotes NOTIFY drillChanged)
    Q_PROPERTY(QVariantList drillRemainingNotes READ drillRemainingNotes NOTIFY drillChanged)
    Q_PROPERTY(QVariantList drillStaffNotes READ drillStaffNotes NOTIFY drillChanged)
    Q_PROPERTY(QVariantList drillStaffMarks READ drillStaffMarks NOTIFY drillChanged)
    Q_PROPERTY(QVariantList fingerHints READ fingerHints NOTIFY hintChanged)
    Q_PROPERTY(QString handPlacement READ handPlacement NOTIFY hintChanged)
    Q_PROPERTY(QString drillClef READ drillClef NOTIFY drillChanged)
    Q_PROPERTY(bool drillShowHints READ drillShowHints WRITE setDrillShowHints NOTIFY drillChanged)
    Q_PROPERTY(bool drillSolved READ drillSolved NOTIFY drillChanged)
    Q_PROPERTY(int drillStreak READ drillStreak NOTIFY drillChanged)
    Q_PROPERTY(int drillSolvedCount READ drillSolvedCount NOTIFY drillChanged)
    Q_PROPERTY(double drillAvgMs READ drillAvgMs NOTIFY drillChanged)
    Q_PROPERTY(bool drillLoop READ drillLoop WRITE setDrillLoop NOTIFY drillChanged)
    Q_PROPERTY(bool drillLoopSet READ drillLoopSet WRITE setDrillLoopSet NOTIFY drillChanged)
    Q_PROPERTY(int drillLoopCount READ drillLoopCount NOTIFY drillChanged)
    Q_PROPERTY(double drillLoopAccuracy READ drillLoopAccuracy NOTIFY drillChanged)
    Q_PROPERTY(QString drillLoopLabel READ drillLoopLabel NOTIFY drillChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY midiChanged)
    Q_PROPERTY(int outputMode READ outputMode WRITE setOutputMode NOTIFY outputModeChanged)
    Q_PROPERTY(bool pcAudioActive READ pcAudioActive NOTIFY outputModeChanged)
    Q_PROPERTY(bool midiOutputActive READ midiOutputActive NOTIFY outputModeChanged)
    Q_PROPERTY(int toneIndex READ toneIndex WRITE setToneIndex NOTIFY toneChanged)
    Q_PROPERTY(QString toneName READ toneName NOTIFY toneChanged)
    Q_PROPERTY(QStringList toneNames READ toneNames CONSTANT)
    Q_PROPERTY(bool bandMode READ bandMode WRITE setBandMode NOTIFY bandModeChanged)
    Q_PROPERTY(bool drumsToPc READ drumsToPc WRITE setDrumsToPc NOTIFY bandModeChanged)
    Q_PROPERTY(QVariantList bandParts READ bandParts NOTIFY bandModeChanged)
    Q_PROPERTY(int pianoChannel READ pianoChannel NOTIFY songsChanged)
    Q_PROPERTY(int playbackVolume READ playbackVolume WRITE setPlaybackVolume NOTIFY playbackChanged)
    Q_PROPERTY(int demoHands READ demoHands WRITE setDemoHands NOTIFY playbackChanged)
    Q_PROPERTY(int splitPoint READ splitPoint WRITE setSplitPoint NOTIFY playbackChanged)
    Q_PROPERTY(int handSpan READ handSpan WRITE setHandSpan NOTIFY playbackChanged)
    Q_PROPERTY(bool handsFromFile READ handsFromFile NOTIFY songsChanged)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY midiChanged)
    Q_PROPERTY(QStringList availableDevices READ availableDevices NOTIFY midiChanged)
    Q_PROPERTY(int deviceIndex READ deviceIndex WRITE setDeviceIndex NOTIFY midiChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY midiChanged)
    Q_PROPERTY(QString loadError READ loadError NOTIFY statusChanged)
    Q_PROPERTY(QString actionMessage READ actionMessage NOTIFY statusChanged)
    Q_PROPERTY(QVariantList midiLog READ midiLog NOTIFY logChanged)
    Q_PROPERTY(bool computerKeys READ computerKeys WRITE setComputerKeys NOTIFY computerKeysChanged)
    Q_PROPERTY(bool captureComputerKeys READ captureComputerKeys WRITE setCaptureComputerKeys NOTIFY captureChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(int recordingSeconds READ recordingSeconds NOTIFY recordingChanged)
    Q_PROPERTY(bool transcribing READ transcribing NOTIFY transcribingChanged)
    Q_PROPERTY(QString transcribeStatus READ transcribeStatus NOTIFY transcribingChanged)
    Q_PROPERTY(QString detectedKey READ detectedKey NOTIFY harmonyChanged)
    Q_PROPERTY(double detectedBpm READ detectedBpm NOTIFY harmonyChanged)
    Q_PROPERTY(QStringList detectedScale READ detectedScale NOTIFY harmonyChanged)
    Q_PROPERTY(QVariantList recommendedChords READ recommendedChords NOTIFY harmonyChanged)
    Q_PROPERTY(bool hasHarmonyInfo READ hasHarmonyInfo NOTIFY harmonyChanged)
    Q_PROPERTY(QUrl musicFontUrl READ musicFontUrl CONSTANT)

public:
    enum class OutputMode { Auto = 0, PcSpeakers = 1, MidiKeyboard = 2, Both = 3 };

    explicit Backend(FilePicker *picker = nullptr, QObject *parent = nullptr);
    ~Backend() override;

    int view() const { return m_view; }
    void setView(int view);
    QStringList songTitles() const;
    int songIndex() const { return m_songIndex; }
    void setSongIndex(int index);
    QString songTitle() const;
    QVariantList filteredSongs() const;
    QString songFilter() const { return m_songFilter; }
    void setSongFilter(const QString &filter);
    int totalSongCount() const { return m_entries.size(); }
    QString songGroup() const;
    QStringList playlistNames() const;
    int playlistIndex() const { return m_playlistIndex; }
    void setPlaylistIndex(int index);
    bool playlistActive() const { return m_playlistIndex > 0 && !m_playlistOrder.isEmpty(); }
    bool loopEnabled() const { return m_loopEnabled; }
    void setLoopEnabled(bool on);
    bool songLoop() const { return m_songLoop; }
    void setSongLoop(bool on);
    double loopStart() const { return m_loopStart; }
    double loopEnd() const { return m_loopEnd; }
    bool sectionLoop() const { return m_loopStart >= 0 && m_loopEnd > m_loopStart; }
    int songLoopCount() const { return m_songLoopCount; }
    bool shuffleEnabled() const { return m_shuffleEnabled; }
    void setShuffleEnabled(bool on);
    QString playlistPositionLabel() const;
    double songDuration() const { return m_durationMs; }
    int difficulty() const { return m_difficulty; }
    void setDifficulty(int difficulty);
    int rawNoteCount() const { return m_trainingRaw.notes.size(); }
    int activeNoteCount() const { return m_song.notes.size(); }
    bool demoMode() const { return m_demoMode; }
    void setDemoMode(bool on);
    double songTime() const { return m_songTime; }
    bool playing() const { return m_playing; }
    void setPlaying(bool on);
    double tempoScale() const { return m_tempoScale; }
    void setTempoScale(double scale);
    bool waitMode() const { return m_waitMode; }
    void setWaitMode(bool on);
    bool waitingForKeys() const { return m_waiting; }
    QString waitingLabel() const { return m_waitingLabel; }
    int hits() const { return m_hits; }
    int wrongCount() const { return m_wrong; }
    int streak() const { return m_streak; }
    double accuracyPercent() const;
    QString lastFeedback() const;
    QString lastFeedbackKind() const;
    QString lastFeedbackDetail() const;
    QVariantList flashNotes() const;
    QString flashKind() const { return m_flashKind; }
    QVariantList pressedNotes() const;
    QVariantList previewNotes() const;
    QVariantList activeNotes() const;
    QVariantList targetNotes() const;
    bool softDown() const { return m_softValue >= 64; }
    bool sostenutoDown() const { return m_sostenutoValue >= 64; }
    int sustainValue() const { return m_sustainValue; }
    bool sustainDown() const { return m_sustainValue >= 64; }
    int keyboardRange() const { return m_range; }
    void setKeyboardRange(int range);
    int rangeStart() const;
    int rangeEnd() const;
    QString drillMode() const { return m_drillMode; }
    void setDrillMode(const QString &mode);
    QString drillTitle() const;
    QString drillPrompt() const;
    QString drillHint() const;
    QString drillStatus() const;
    QString drillStatusKind() const;
    QVariantList drillTargetNotes() const;
    QVariantList drillRemainingNotes() const;
    QVariantList drillStaffNotes() const;
    QVariantList drillStaffMarks() const;
    QVariantList fingerHints() const;
    QString handPlacement() const;
    QVector<FingerHint> currentFingerHints() const;
    QString drillClef() const;
    bool drillShowHints() const { return m_showHints; }
    void setDrillShowHints(bool on);
    bool drillSolved() const { return m_drillSolved; }
    int drillStreak() const { return m_drillStreak; }
    int drillSolvedCount() const { return m_solvedCount; }
    double drillAvgMs() const;
    bool drillLoop() const { return m_drillLoop; }
    void setDrillLoop(bool on);
    bool drillLoopSet() const { return m_drillLoopSet; }
    void setDrillLoopSet(bool on);
    int drillLoopCount() const { return m_drillLoopCount; }
    double drillLoopAccuracy() const;
    QString drillLoopLabel() const;
    bool connected() const { return m_midi.connected(); }
    int outputMode() const { return int(m_outputMode); }
    void setOutputMode(int mode);
    bool pcAudioActive() const { return pcAudioFor(m_midi.connected()); }
    bool midiOutputActive() const { return midiAudioFor(m_midi.connected()); }
    int toneIndex() const { return m_toneIndex; }
    void setToneIndex(int index);
    QString toneName() const;
    QStringList toneNames() const { return casioToneNames(); }
    bool bandMode() const { return m_bandMode; }
    void setBandMode(bool on);
    bool drumsToPc() const { return m_drumsToPc; }
    void setDrumsToPc(bool on);
    QVariantList bandParts() const;
    int pianoChannel() const { return m_pianoChannel; }
    int playbackVolume() const { return m_playbackVolume; }
    void setPlaybackVolume(int volume);
    int demoHands() const { return m_demoHands; }
    void setDemoHands(int hands);
    int splitPoint() const { return m_splitPoint; }
    void setSplitPoint(int midi);
    int handSpan() const { return m_handSpan; }
    void setHandSpan(int span);
    bool handsFromFile() const { return m_rawSong.handsFromFile; }
    QVector<MidiOutEvent> midiOutgoing() const { return m_midi.outgoing(); }
    void clearMidiOutgoing() { m_midi.clearOutgoing(); }
    QUrl musicFontUrl() const;
    QString deviceName() const { return m_midi.deviceName(); }
    QStringList availableDevices() const { return m_midi.availableDevices(); }
    int deviceIndex() const { return m_midi.deviceIndex(); }
    void setDeviceIndex(int index) { m_midi.setDeviceIndex(index); }
    QString statusMessage() const { return m_midi.statusMessage(); }
    QString loadError() const;
    QString actionMessage() const;
    QVariantList midiLog() const { return m_log; }
    bool computerKeys() const { return m_computerKeys; }
    void setComputerKeys(bool on);
    bool captureComputerKeys() const { return m_captureKeys; }
    void setCaptureComputerKeys(bool on);
    bool recording() const { return m_recording; }
    int recordingSeconds() const { return m_recordingSeconds; }
    bool transcribing() const { return m_transcribing; }
    QString transcribeStatus() const { return m_transcribeStatus; }
    QString detectedKey() const { return m_detectedKey; }
    double detectedBpm() const { return m_detectedBpm; }
    QStringList detectedScale() const { return m_detectedScale; }
    QVariantList recommendedChords() const { return m_recommendedChords; }
    bool hasHarmonyInfo() const { return m_hasHarmonyInfo; }

    Q_INVOKABLE void togglePlaying();
    Q_INVOKABLE void restart();
    void seekPractice(double timeMs);
    Q_INVOKABLE void nextTrack();
    Q_INVOKABLE void previousTrack();
    Q_INVOKABLE void toggleLoop();
    Q_INVOKABLE void toggleSongLoop();
    Q_INVOKABLE void setLoopPointA();
    Q_INVOKABLE void setLoopPointB();
    Q_INVOKABLE void clearSectionLoop();
    Q_INVOKABLE void toggleDrillLoop();
    Q_INVOKABLE void toggleShuffle();
    Q_INVOKABLE bool startPlaylistByName(const QString &query, bool autoDemoPlay = true);
    Q_INVOKABLE void toggleWaitMode();
    Q_INVOKABLE void toggleDemoMode();
    Q_INVOKABLE void openMidi();
    Q_INVOKABLE void importAudio(bool addHarmony = true);
    Q_INVOKABLE void transcribeAudioFile(const QString &audioPath, bool humMode, bool addHarmony);
    Q_INVOKABLE void startRecording(bool desktopAudio = false);
    Q_INVOKABLE void stopRecordingAndTranscribe(bool addHarmony = true);
    Q_INVOKABLE void cancelRecording();
    Q_INVOKABLE void clearHarmonyInfo();
    Q_INVOKABLE bool loadMidiFile(const QString &path);
    Q_INVOKABLE void sendTestChord();
    Q_INVOKABLE void cycleOutputMode();
    Q_INVOKABLE void cycleTone();
    Q_INVOKABLE void toggleBandMode();
    Q_INVOKABLE void cycleDemoHands();
    Q_INVOKABLE void nudgePlaybackVolume(int delta);
    Q_INVOKABLE bool setDemoHandsByName(const QString &name);
    Q_INVOKABLE void setPartTone(int channel, int toneIndex);
    Q_INVOKABLE bool setToneByName(const QString &name);
    Q_INVOKABLE void simulateNoteOn(int midi);
    Q_INVOKABLE void simulateNoteOff(int midi);
    Q_INVOKABLE void simulatePedal(int cc, int value);
    Q_INVOKABLE void nextDrill();
    Q_INVOKABLE void hearDrill();
    void retranslate();

    // Deterministic clocks for tests. Musical time is the song's own milliseconds.
    void loadSong(const MidiSong &song);
    void advanceBy(double musicalMs);
    void clockTick(double realMs);
    int synthVoiceCount() const { return m_synth.activeVoiceCount(); }

    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void viewChanged();
    void songsChanged();
    void songFilterChanged();
    void playlistChanged();
    void songLoopChanged();
    void difficultyChanged();
    void songTimeChanged();
    void demoModeChanged();
    void playingChanged();
    void tempoScaleChanged();
    void waitingChanged();
    void statsChanged();
    void feedbackChanged();
    void pressedNotesChanged();
    void previewChanged();
    void activeNotesChanged();
    void targetNotesChanged();
    void sustainChanged();
    void pedalsChanged();
    void keyboardRangeChanged();
    void drillChanged();
    void midiChanged();
    void outputModeChanged();
    void toneChanged();
    void bandModeChanged();
    void playbackChanged();
    void hintChanged();
    void statusChanged();
    void logChanged();
    void computerKeysChanged();
    void captureChanged();
    void recordingChanged();
    void transcribingChanged();
    void harmonyChanged();

private:
    enum class Mark { None, Perfect, Good, Early, Late, Miss, Wrong };
    enum class Action { None, SentChord, NoKeyboard };

    struct PlayNote {
        int midi = 0;
        double startMs = 0;
        double durationMs = 0;
        bool rightHand = true;
        int state = 0;
        int id = 0;
        int channel = 0;
        int velocity = 88;
        int finger = 0;
        bool roll = false;
    };
    struct SoundingNote {
        int channel = 0;
        int midi = 0;
    };
    struct Entry {
        MidiSong song;
        int builtIn = -1;
        QString group;
        QString path;
        bool loaded = false;
    };
    struct Playlist {
        QString name;
        QVector<int> songIndices;
        bool builtInAll = false;
    };

    void scanLibrary();
    void scanDirectory(const QString &directory);
    void rebuildPlaylists();
    void buildPlaylistOrder();
    void stepPlaylist(int delta, bool keepRunning);
    void ensureLoaded(int index);
    void adopt(const MidiSong &song, int builtIn, const QString &group = {});
    void autoplayDemo();
    void silenceDemo();
    QString groupFor(const Entry &entry) const;
    void applySong();
    void onTick();
    void ingest(int midi, int velocity, bool on, const QString &sourceKey, const QString &sourceName);
    void judgePlay(int midi);
    void judgeMisses();
    void judgeDrill(int midi);
    void score(Mark mark);
    void showMark(Mark mark, int midi);
    void refreshWaiting();
    void updateTargets();
    double nextGate() const;
    QVector<int> expectedMidis() const;
    void failDrill();
    void solveDrill();
    void restartLoopedDrill();
    void rebuildDrillSet();
    void loadDrillSetItem(int index);
    QVector<int> scaleWithReturn(const QVector<int> &up) const;
    void logEvent(const QString &sourceKey, const QString &sourceName, const QString &kind, int midi, int velocity,
                  const QString &label = {});
    void applyPedal(int cc, int value, const QString &sourceKey, const QString &sourceName);
    bool pcAudioFor(bool connected) const;
    bool midiAudioFor(bool connected) const;
    void finishOutputChange(bool wasPc, bool wasMidi);
    void syncSynthPedals();
    void releaseMidiOutput();
    void sendOutputNoteOn(int midi, int velocity);
    void sendOutputNoteOff(int midi);
    void sendOutputNoteOn(int channel, int midi, int velocity);
    void sendOutputNoteOff(int channel, int midi);
    void sendPlaybackNoteOn(int channel, int midi, int velocity);
    int scaledPlaybackVelocity(int velocity) const;
    bool playerNote(const PlayNote &note) const;
    bool demoPlaysNote(const PlayNote &note) const;
    bool scoringActive() const;
    void persistPlayback() const;
    void restorePlayback();
    void applyPlaybackMix();
    void restoreFullVolume();
    int playbackChannel(int fileChannel) const;
    int playbackCc() const;
    bool wantsMidiOut() const;
    void applyPracticeTone();
    void applyBandPrograms();
    void resetKeyboard();
    void autoplayBand();
    void silenceBand();
    int toneForChannel(int channel) const;
    MidiSong trainingSong(const MidiSong &raw) const;
    QString titleFor(const Entry &entry) const;
    QString describe(MidiError error) const;
    QString resolveAudio2Midi() const;
    QString resolvePwRecord() const;
    QString midiOutputDir() const;
    QString uniqueMidiPath(const QString &stem) const;
    void spawnPwRecord(const QString &bin, const QString &target);
    void stopRecordProcess();
    void finishTranscribe(const QString &error);
    void onAudio2MidiFinished(int code, QProcess::ExitStatus status);
    void onAudio2MidiError(QProcess::ProcessError error);
    void onPwRecordFinished(int code, QProcess::ExitStatus status);
    void onPwRecordError(QProcess::ProcessError error);
    void applyHarmony(const QJsonObject &object);
    QString chordName(int id) const;
    QString scaleName(int id) const;
    QString intervalName(int id) const;
    QVector<int> chordPitches(int id) const;
    QVector<int> scalePitches(int id) const;

    FilePicker *m_picker;
    MidiEngine m_midi;
    AudioSynth m_synth;
    OutputMode m_outputMode = OutputMode::Auto;
    int m_toneIndex = 0;
    bool m_bandMode = false;
    bool m_drumsToPc = false;
    int m_pianoChannel = 0;
    int m_partTone[16];
    int m_chordGeneration = 0;
    bool m_midiWasConnected = false;
    QVector<SoundingNote> m_midiSent;
    QVector<SoundingNote> m_bandSounding;
    QVector<int> m_drumSounding;
    QVector<char> m_bandNoteStarted;
    QVector<char> m_drumNoteStarted;
    int m_bandGeneration = 0;
    int m_playbackVolume = 65;
    int m_demoHands = 0;
    int m_splitPoint = 60;
    int m_handSpan = 1;
    MidiSong m_trainingRaw;
    QTimer m_timer;
    QTimer m_flashTimer;
    QElapsedTimer m_clock;
    QElapsedTimer m_drillClock;

    int m_view = 0;
    QVector<Entry> m_entries;
    QVector<Playlist> m_playlists;
    int m_playlistIndex = 0;
    QVector<int> m_playlistOrder;
    int m_playlistPos = 0;
    bool m_loopEnabled = false;
    bool m_songLoop = false;
    double m_loopStart = -1;
    double m_loopEnd = -1;
    int m_songLoopCount = 0;
    bool m_shuffleEnabled = false;
    int m_songIndex = 0;
    QString m_songFilter;
    MidiSong m_rawSong;
    MidiSong m_song;
    int m_difficulty = 3;
    bool m_demoMode = false;
    int m_demoGeneration = 0;
    QVector<SoundingNote> m_demoSounding;
    QVector<PlayNote> m_notes;
    int m_nextId = 1;
    double m_songTime = 0;
    double m_durationMs = 0;
    bool m_playing = false;
    double m_tempoScale = 1;
    bool m_waitMode = true;
    bool m_waiting = false;
    QString m_waitingLabel;
    int m_hits = 0;
    int m_wrong = 0;
    int m_streak = 0;
    Mark m_mark = Mark::None;
    int m_playedMidi = -1;
    QVector<int> m_expected;
    QString m_flashKind;
    QVector<int> m_flash;
    QVector<int> m_pressed;
    QVector<int> m_preview;
    QVector<int> m_targets;
    int m_sustainValue = 0;
    int m_softValue = 0;
    int m_sostenutoValue = 0;
    int m_range = 1;
    QVariantList m_log;

    QString m_drillMode = QStringLiteral("notes");
    QVector<int> m_sequence;
    QVector<int> m_remaining;
    int m_step = 0;
    int m_chordId = -1;
    int m_scaleId = -1;
    int m_intervalId = -1;
    int m_root = 60;
    bool m_showHints = true;
    bool m_drillSolved = false;
    bool m_drillFailed = false;
    int m_drillStreak = 0;
    int m_solvedCount = 0;
    double m_solveMsTotal = 0;
    int m_hearGeneration = 0;
    bool m_drillLoop = false;
    bool m_drillLoopSet = false;
    int m_drillLoopCount = 0;
    int m_drillLoopMisses = 0;
    int m_drillSetIndex = 0;
    QVector<QVector<int>> m_drillSet;
    QVector<int> m_drillSetIds;

    bool m_readFailed = false;
    MidiError m_parseError = MidiError::Ok;
    QString m_loadPath;
    QString m_portalError;
    Action m_action = Action::None;
    bool m_computerKeys = false;
    bool m_captureKeys = false;

    QProcess m_audio2midi;
    QProcess m_pwRecord;
    QProcess m_pactl;
    QTimer m_recordTick;
    std::shared_ptr<QEventLoopLocker> m_audioLocker;
    std::shared_ptr<QEventLoopLocker> m_recordLocker;
    QString m_recordPath;
    QString m_pendingMidiOut;
    QString m_transcribeStatus;
    QString m_detectedKey;
    double m_detectedBpm = 0;
    QStringList m_detectedScale;
    QVariantList m_recommendedChords;
    bool m_recording = false;
    int m_recordingSeconds = 0;
    bool m_transcribing = false;
    bool m_hasHarmonyInfo = false;
    bool m_transcribeOnStop = false;
    bool m_harmonyOnStop = true;
    bool m_awaitingSink = false;
    int m_recordGeneration = 0;
    QString m_pwRecordBin;
};
