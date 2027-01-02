#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <QUrl>
#include <QWindow>

#include "audiosynth.h"
#include "backend.h"
#include "casiotone.h"
#include "fingering.h"
#include "filepicker.h"
#include "midiengine.h"
#include "midifile.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

bool closeTo(double a, double b, double tol = 0.6) {
    return qAbs(a - b) < tol;
}

QString summarize(const MidiSong &song) {
    QStringList lines;
    for (const MidiNote &note : song.notes) {
        lines << QStringLiteral("%1@%2/%3%4")
                     .arg(note.midi)
                     .arg(note.startMs, 0, 'f', 0)
                     .arg(note.durationMs, 0, 'f', 0)
                     .arg(note.rightHand ? QStringLiteral("R") : QStringLiteral("L"));
    }
    return lines.join(QLatin1Char(','));
}

bool sameNotes(const MidiSong &a, const MidiSong &b) {
    if (a.title != b.title || a.error != b.error || a.notes.size() != b.notes.size())
        return false;
    if (!closeTo(a.durationMs, b.durationMs, 0.01))
        return false;
    for (int i = 0; i < a.notes.size(); ++i) {
        const MidiNote &x = a.notes.at(i);
        const MidiNote &y = b.notes.at(i);
        if (x.midi != y.midi || x.rightHand != y.rightHand)
            return false;
        if (!closeTo(x.startMs, y.startMs, 0.01) || !closeTo(x.durationMs, y.durationMs, 0.01))
            return false;
    }
    return true;
}

QByteArray be16(int value) {
    QByteArray out;
    out.append(char((value >> 8) & 0xff));
    out.append(char(value & 0xff));
    return out;
}

QByteArray be32(quint32 value) {
    QByteArray out;
    out.append(char((value >> 24) & 0xff));
    out.append(char((value >> 16) & 0xff));
    out.append(char((value >> 8) & 0xff));
    out.append(char(value & 0xff));
    return out;
}

QByteArray smf(int format, int division, const QList<QByteArray> &tracks) {
    QByteArray file = QByteArrayLiteral("MThd");
    file += be32(6);
    file += be16(format);
    file += be16(tracks.size());
    file += be16(division);
    for (const QByteArray &body : tracks) {
        file += QByteArrayLiteral("MTrk");
        file += be32(quint32(body.size()));
        file += body;
    }
    return file;
}

MidiSong noteAt(int midi, double start) {
    MidiSong song;
    song.title = QStringLiteral("probe");
    song.durationMs = 20000;
    MidiNote note;
    note.midi = midi;
    note.startMs = start;
    note.durationMs = 400;
    note.rightHand = midi >= 60;
    song.notes = {note};
    return song;
}

bool listHas(const QVariantList &list, int midi) {
    return list.contains(QVariant(midi));
}

class FakePicker : public FilePicker {
public:
    int opens = 0;
    int audioPicks = 0;
    QString audioPath;
    void openMidi() override { ++opens; }
    void pickAudio(QWindow *, Callback done) override {
        ++audioPicks;
        done(audioPath);
    }
};

QString fakeAudio2Midi(const QString &directory, const QByteArray &midi) {
    const QString midiPath = directory + "/template.mid";
    write(midiPath, midi);
    const QString command = directory + "/audio2midi";
    write(command, QByteArray("#!/bin/bash\n"
                              "out=\"\"\n"
                              "while [ $# -gt 0 ]; do\n"
                              "  if [ \"$1\" = \"--out\" ]; then out=\"$2\"; shift 2; else shift; fi\n"
                              "done\n"
                              "cp '")
                       + QFile::encodeName(midiPath) + "' \"$out\"\n"
                       "cat <<EOF\n"
                       "{\"midi\":\"$out\",\"key\":\"C Major\",\"bpm\":108.0,"
                       "\"scale\":[\"C\",\"D\",\"E\",\"F\",\"G\",\"A\",\"B\"],\"note_count\":34,"
                       "\"chords\":[{\"bar\":1,\"chord\":\"C\",\"notes\":[\"C3\",\"E3\",\"G3\"],"
                       "\"alternatives\":[\"Am\",\"Em\"]},"
                       "{\"bar\":2,\"chord\":\"G\",\"notes\":[\"G2\",\"B2\",\"D3\"],"
                       "\"alternatives\":[\"Em\",\"Dm\"]}]}\n"
                       "EOF\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QString fakePwRecord(const QString &directory) {
    const QString command = directory + "/pw-record";
    write(command, "#!/bin/bash\n"
                   "wav=\"$1\"\n"
                   "for arg in \"$@\"; do wav=\"$arg\"; done\n"
                   ": > \"$wav\"\n"
                   "trap 'exit 0' INT TERM\n"
                   "while true; do sleep 0.05; done\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

class EnvVar {
public:
    EnvVar(const char *name, const QByteArray &value)
        : m_name(name), m_had(qEnvironmentVariableIsSet(name)), m_old(qgetenv(name)) {
        qputenv(m_name.constData(), value);
    }
    ~EnvVar() {
        if (m_had)
            qputenv(m_name.constData(), m_old);
        else
            qunsetenv(m_name.constData());
    }

private:
    QByteArray m_name;
    bool m_had = false;
    QByteArray m_old;
};

} // namespace

class KeyflowTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QQuickStyle::setStyle("Material");
        // The developer's library must not leak into the suite. One test opts in.
        qputenv("KEYFLOW_MIDI_DIR", "none");
        QSettings settings(QStringLiteral("keyflow"), QStringLiteral("keyflow"));
        settings.clear();
    }

    void parsesFormatZeroWithRunningStatusAndHands() {
        const QByteArray body = QByteArray::fromHex("00ff510307a12000903c50003b508360803c00003b0000ff2f00");
        const MidiSong song = MidiFile::parse(smf(0, 480, {body}), QStringLiteral("hands"));
        QCOMPARE(song.error, MidiError::Ok);
        QCOMPARE(song.notes.size(), 2);
        QCOMPARE(song.notes.at(0).midi, 59);
        QVERIFY(closeTo(song.notes.at(0).startMs, 0, 0.01));
        QVERIFY(closeTo(song.notes.at(0).durationMs, 500, 0.01));
        QVERIFY(!song.notes.at(0).rightHand);
        QCOMPARE(song.notes.at(1).midi, 60);
        QVERIFY(song.notes.at(1).rightHand);
        QVERIFY(closeTo(song.notes.at(1).durationMs, 500, 0.01));
    }

    void parsesFormatOneTempoAndNote() {
        const QByteArray tempo = QByteArray::fromHex("00ff51030f424000ff2f00");
        const QByteArray notes = QByteArray::fromHex("8360903c408360803c0000ff2f00");
        const MidiSong song = MidiFile::parse(smf(1, 480, {tempo, notes}));
        QCOMPARE(song.error, MidiError::Ok);
        QCOMPARE(song.notes.size(), 1);
        QVERIFY(closeTo(song.notes.at(0).startMs, 1000, 0.01));
        QVERIFY(closeTo(song.notes.at(0).durationMs, 1000, 0.01));
        QCOMPARE(song.notes.at(0).midi, 60);
    }

    void parsesTempoChange() {
        const QByteArray body = QByteArray::fromHex("00903c408360ff510303d0908360803c0000ff2f00");
        const MidiSong song = MidiFile::parse(smf(0, 480, {body}));
        QCOMPARE(song.error, MidiError::Ok);
        QCOMPARE(song.notes.size(), 1);
        QVERIFY(closeTo(song.notes.at(0).startMs, 0, 0.01));
        QVERIFY(closeTo(song.notes.at(0).durationMs, 750, 0.01));
    }

    void runningStatusSurvivesMeta() {
        const QByteArray body = QByteArray::fromHex("00903c4000ff510307a1208170404000ff2f00");
        const MidiSong song = MidiFile::parse(smf(0, 480, {body}));
        QCOMPARE(song.error, MidiError::Ok);
        bool found = false;
        for (const MidiNote &note : song.notes) {
            if (note.midi == 64) {
                found = true;
                QVERIFY(closeTo(note.startMs, 250, 0.01));
            }
        }
        QVERIFY(found);
    }

    void filtersTheDrumChannel() {
        const QByteArray melody = QByteArray::fromHex("00903c408360803c0000ff2f00");
        const QByteArray drums = QByteArray::fromHex("00992440836089240000ff2f00");
        const MidiSong song = MidiFile::parse(smf(1, 480, {melody, drums}), QStringLiteral("kit"));
        QCOMPARE(song.error, MidiError::Ok);
        QCOMPARE(song.notes.size(), 1);
        QCOMPARE(song.notes.at(0).midi, 60);
        QVERIFY(closeTo(song.notes.at(0).durationMs, 500, 0.01));
    }

    void rejectsBadMidi() {
        QCOMPARE(MidiFile::parse({}).error, MidiError::Empty);
        QCOMPARE(MidiFile::parse(QByteArrayLiteral("ABCD")).error, MidiError::NotMidi);
        QCOMPARE(MidiFile::parse(QByteArrayLiteral("MThdxxxx")).error, MidiError::Truncated);
        QCOMPARE(MidiFile::parse(smf(2, 480, {})).error, MidiError::UnsupportedFormat);
        QCOMPARE(MidiFile::parse(smf(0, 0x8000, {})).error, MidiError::Smpte);

        QByteArray truncated = QByteArrayLiteral("MThd");
        truncated += be32(6);
        truncated += be16(0);
        truncated += be16(1);
        truncated += be16(480);
        truncated += QByteArrayLiteral("MTrk");
        truncated += be32(0x32);
        truncated += QByteArray(4, '\0');
        QCOMPARE(MidiFile::parse(truncated).error, MidiError::Truncated);
    }

    void builtInSongsHaveBothHands() {
        const QVector<MidiSong> songs = MidiFile::builtInSongs();
        QCOMPARE(songs.size(), 5);
        for (const MidiSong &song : songs) {
            QCOMPARE(song.error, MidiError::Ok);
            QVERIFY(song.durationMs > 0);
            bool left = false;
            bool right = false;
            for (const MidiNote &note : song.notes) {
                QCOMPARE(note.rightHand, note.midi >= 60);
                QVERIFY(note.durationMs > 0);
                left = left || !note.rightHand;
                right = right || note.rightHand;
            }
            QVERIFY(left);
            QVERIFY(right);
        }
        QVERIFY(closeTo(songs.at(0).notes.first().startMs, 0, 0.01));
    }

    void gradesPerfectGoodEarlyAndLate() {
        const struct Sample {
            double at;
            const char *feedback;
        } samples[] = {
            {1000, "PERFECT!"}, {1080, "PERFECT!"}, {920, "PERFECT!"}, {1100, "GOOD"},
            {830, "GOOD"},      {1200, "LATE"},     {1280, "LATE"},    {720, "EARLY"},
        };
        for (const Sample &sample : samples) {
            Backend backend;
            backend.setWaitMode(false);
            backend.loadSong(noteAt(60, 1000));
            backend.setPlaying(true);
            backend.advanceBy(sample.at);
            backend.simulateNoteOn(60);
            QCOMPARE(backend.lastFeedback(), QString::fromLatin1(sample.feedback));
        }

        MidiSong pair;
        pair.durationMs = 20000;
        pair.notes = {{60, 1000, 400, true}, {64, 3000, 400, true}};
        Backend streak;
        streak.setWaitMode(false);
        streak.loadSong(pair);
        streak.setPlaying(true);
        streak.advanceBy(1000);
        streak.simulateNoteOn(60);
        QCOMPARE(streak.streak(), 1);
        streak.simulateNoteOff(60);
        streak.advanceBy(2200);
        streak.simulateNoteOn(64);
        QCOMPARE(streak.lastFeedback(), QStringLiteral("LATE"));
        QCOMPARE(streak.hits(), 2);
        QCOMPARE(streak.streak(), 0);
    }

    void gradesWrongNotesAndMisses() {
        Backend backend;
        backend.setWaitMode(false);
        backend.loadSong(noteAt(60, 1000));
        backend.setPlaying(true);
        backend.advanceBy(1000);
        backend.simulateNoteOn(62);
        QCOMPARE(backend.lastFeedback(), QStringLiteral("WRONG NOTE"));
        QCOMPARE(backend.lastFeedbackKind(), QStringLiteral("bad"));
        QCOMPARE(backend.lastFeedbackDetail(), QStringLiteral("Played D4 · expected C4"));
        QCOMPARE(backend.wrongCount(), 1);
        QCOMPARE(backend.streak(), 0);
        QVERIFY(closeTo(backend.accuracyPercent(), 0, 0.01));

        backend.simulateNoteOff(62);
        backend.simulateNoteOn(60);
        QCOMPARE(backend.lastFeedback(), QStringLiteral("PERFECT!"));
        QCOMPARE(backend.hits(), 1);
        QVERIFY(closeTo(backend.accuracyPercent(), 50, 0.01));

        Backend missed;
        missed.setWaitMode(false);
        missed.loadSong(noteAt(64, 1000));
        missed.setPlaying(true);
        missed.advanceBy(1281);
        QCOMPARE(missed.lastFeedback(), QStringLiteral("MISS"));
        QCOMPARE(missed.wrongCount(), 1);
        QCOMPARE(missed.hits(), 0);
    }

    void waitModeHoldsForTheDueChord() {
        MidiSong song;
        song.durationMs = 8000;
        song.notes = {{60, 1000, 400, true}, {64, 1000, 400, true}, {67, 2500, 400, true}};
        Backend backend;
        backend.loadSong(song);
        backend.setPlaying(true);
        QVERIFY(!backend.waitingForKeys());
        backend.advanceBy(5000);
        QVERIFY(closeTo(backend.songTime(), 1000, 0.01));
        QVERIFY(backend.waitingForKeys());
        QCOMPARE(backend.waitingLabel(), QStringLiteral("C4 + E4"));
        backend.advanceBy(4000);
        QVERIFY(closeTo(backend.songTime(), 1000, 0.01));

        backend.simulateNoteOn(62);
        QCOMPARE(backend.lastFeedback(), QStringLiteral("WRONG NOTE"));
        QVERIFY(backend.waitingForKeys());
        QCOMPARE(backend.streak(), 0);
        backend.simulateNoteOff(62);
        backend.simulateNoteOn(60);
        QCOMPARE(backend.lastFeedback(), QStringLiteral("PERFECT!"));
        QVERIFY(backend.waitingForKeys());
        backend.simulateNoteOff(60);
        backend.simulateNoteOn(64);
        QVERIFY(!backend.waitingForKeys());
        QCOMPARE(backend.hits(), 2);
        QCOMPARE(backend.wrongCount(), 1);
        QCOMPARE(backend.streak(), 2);
        QVERIFY(closeTo(backend.accuracyPercent(), 200.0 / 3.0, 0.01));

        backend.advanceBy(2000);
        QVERIFY(closeTo(backend.songTime(), 2500, 0.01));
        QVERIFY(backend.waitingForKeys());
        QCOMPARE(backend.waitingLabel(), QStringLiteral("G4"));
    }

    void tempoScaleStaysInRange() {
        Backend backend;
        backend.setTempoScale(0.1);
        QVERIFY(closeTo(backend.tempoScale(), 0.4, 0.0001));
        backend.setTempoScale(9);
        QVERIFY(closeTo(backend.tempoScale(), 1.5, 0.0001));
        backend.setTempoScale(0.5);
        backend.setWaitMode(false);
        backend.loadSong(noteAt(60, 8000));
        backend.setPlaying(true);
        backend.clockTick(1000);
        QVERIFY(closeTo(backend.songTime(), 500, 0.01));
    }

    void drillsAcceptTheRightNotes() {
        Backend backend;
        backend.setView(1);
        QCOMPARE(backend.drillMode(), QStringLiteral("notes"));
        QCOMPARE(backend.drillTitle(), QStringLiteral("Note Sight-Reading"));
        QCOMPARE(backend.drillPrompt(), QStringLiteral("Play the note on the staff"));
        QCOMPARE(backend.drillTargetNotes().size(), 1);
        const int note = backend.drillTargetNotes().at(0).toInt();
        QCOMPARE(backend.drillClef(), note >= 60 ? QStringLiteral("treble") : QStringLiteral("bass"));
        QVERIFY(!backend.drillHint().isEmpty());
        const int wrong = note == 61 ? 62 : 61;
        backend.simulateNoteOn(wrong);
        QCOMPARE(backend.drillStatus(), QStringLiteral("Wrong note"));
        QCOMPARE(backend.drillStatusKind(), QStringLiteral("bad"));
        QCOMPARE(backend.drillStreak(), 0);
        QCOMPARE(backend.lastFeedback(), QString());
        backend.simulateNoteOff(wrong);
        backend.simulateNoteOn(note);
        QVERIFY(backend.drillSolved());
        QCOMPARE(backend.drillStreak(), 1);
        QCOMPARE(backend.drillSolvedCount(), 1);
        backend.simulateNoteOff(note);

        backend.setDrillMode(QStringLiteral("chords"));
        QCOMPARE(backend.drillTitle(), QStringLiteral("Chord Builder"));
        QVERIFY(backend.drillPrompt().startsWith(QStringLiteral("Play ")));
        const QVariantList chord = backend.drillTargetNotes();
        QVERIFY(chord.size() >= 3);
        const QString chordPrompt = backend.drillPrompt();
        backend.simulateNoteOn(61);
        QCOMPARE(backend.drillStatusKind(), QStringLiteral("bad"));
        backend.simulateNoteOff(61);
        for (int i = chord.size() - 1; i >= 0; --i) {
            backend.simulateNoteOn(chord.at(i).toInt());
            backend.simulateNoteOff(chord.at(i).toInt());
        }
        QVERIFY(backend.drillSolved());
        backend.nextDrill();
        QVERIFY(!backend.drillSolved());
        QVERIFY(backend.drillPrompt() != chordPrompt);

        backend.setDrillMode(QStringLiteral("scales"));
        QCOMPARE(backend.drillTitle(), QStringLiteral("Scale Trainer"));
        QVERIFY(backend.drillPrompt().contains(QStringLiteral("scale")));
        const QVariantList scale = backend.drillTargetNotes();
        QVERIFY(scale.size() >= 7);
        QCOMPARE(backend.drillStaffNotes().size(), 1);
        QCOMPARE(backend.drillStaffNotes().at(0).toInt(), scale.at(0).toInt());
        if (scale.at(1).toInt() != scale.at(0).toInt()) {
            backend.simulateNoteOn(scale.at(1).toInt());
            QVERIFY(!backend.drillSolved());
            QCOMPARE(backend.drillStatusKind(), QStringLiteral("bad"));
            backend.simulateNoteOff(scale.at(1).toInt());
        }
        for (const QVariant &step : scale) {
            backend.simulateNoteOn(step.toInt());
            backend.simulateNoteOff(step.toInt());
        }
        QVERIFY(backend.drillSolved());

        backend.setDrillMode(QStringLiteral("intervals"));
        QCOMPARE(backend.drillTitle(), QStringLiteral("Interval Trainer"));
        const QVariantList interval = backend.drillTargetNotes();
        QCOMPARE(interval.size(), 2);
        QVERIFY(!interval.contains(QVariant(61)));
        backend.simulateNoteOn(interval.at(1).toInt());
        backend.simulateNoteOff(interval.at(1).toInt());
        QVERIFY(!backend.drillSolved());
        backend.simulateNoteOn(interval.at(0).toInt());
        QVERIFY(backend.drillSolved());
        backend.simulateNoteOff(interval.at(0).toInt());
        QVERIFY(backend.drillAvgMs() >= 0);
        backend.setDrillShowHints(false);
        QCOMPARE(backend.drillHint(), QString());
        backend.setDrillShowHints(true);
        QVERIFY(!backend.drillHint().isEmpty());
    }

    void outputModeRoutesBetweenSpeakersAndKeyboard() {
        Backend backend;
        QCOMPARE(backend.outputMode(), int(Backend::OutputMode::Auto));
        const bool connected = backend.connected();
        QCOMPARE(backend.pcAudioActive(), !connected);
        QCOMPARE(backend.midiOutputActive(), connected);
        QCOMPARE(backend.synthVoiceCount(), 0);

        if (connected) {
            backend.simulateNoteOn(60);
            QCOMPARE(backend.synthVoiceCount(), 0);
            backend.simulateNoteOff(60);
        } else {
            backend.simulateNoteOn(60);
            QCOMPARE(backend.synthVoiceCount(), 1);
            backend.simulateNoteOff(60);
            QCOMPARE(backend.synthVoiceCount(), 0);
        }

        QSignalSpy modes(&backend, &Backend::outputModeChanged);
        backend.setOutputMode(int(Backend::OutputMode::PcSpeakers));
        QCOMPARE(backend.outputMode(), 1);
        QVERIFY(backend.pcAudioActive());
        QVERIFY(!backend.midiOutputActive());
        QCOMPARE(modes.count(), 1);
        backend.setOutputMode(int(Backend::OutputMode::PcSpeakers));
        QCOMPARE(modes.count(), 1);

        backend.simulateNoteOn(60);
        backend.simulateNoteOn(64);
        QCOMPARE(backend.synthVoiceCount(), 2);
        backend.simulateNoteOn(60);
        QCOMPARE(backend.synthVoiceCount(), 2);
        backend.simulatePedal(64, 80);
        backend.simulateNoteOff(60);
        QCOMPARE(backend.synthVoiceCount(), 2);
        backend.simulateNoteOff(64);
        QCOMPARE(backend.synthVoiceCount(), 2);
        backend.simulatePedal(67, 127);
        QCOMPARE(backend.synthVoiceCount(), 2);
        backend.simulatePedal(64, 0);
        QCOMPARE(backend.synthVoiceCount(), 0);
        backend.simulatePedal(67, 0);

        backend.setOutputMode(int(Backend::OutputMode::MidiKeyboard));
        QVERIFY(!backend.pcAudioActive());
        QCOMPARE(backend.midiOutputActive(), connected);
        backend.simulateNoteOn(67);
        QCOMPARE(backend.synthVoiceCount(), 0);
        backend.simulateNoteOff(67);
        if (!connected) {
            backend.sendTestChord();
            QCOMPARE(backend.actionMessage(), QStringLiteral("No MIDI keyboard is connected."));
            QCoreApplication::processEvents();
            QCOMPARE(backend.synthVoiceCount(), 0);
            backend.setView(1);
            backend.hearDrill();
            QCOMPARE(backend.actionMessage(), QStringLiteral("No MIDI keyboard is connected."));
            backend.setView(0);
        }

        backend.setOutputMode(int(Backend::OutputMode::Both));
        QVERIFY(backend.pcAudioActive());
        QCOMPARE(backend.midiOutputActive(), connected);
        backend.simulateNoteOn(69);
        QCOMPARE(backend.synthVoiceCount(), 1);

        backend.setOutputMode(int(Backend::OutputMode::PcSpeakers));
        QCOMPARE(backend.synthVoiceCount(), 1);
        backend.setOutputMode(int(Backend::OutputMode::Auto));
        if (connected)
            QCOMPARE(backend.synthVoiceCount(), 0);
        else
            QCOMPARE(backend.synthVoiceCount(), 1);
        backend.simulateNoteOff(69);
        QCOMPARE(backend.synthVoiceCount(), 0);

        backend.setOutputMode(int(Backend::OutputMode::MidiKeyboard));
        backend.simulatePedal(64, 127);
        backend.setOutputMode(int(Backend::OutputMode::PcSpeakers));
        backend.simulateNoteOn(62);
        backend.simulateNoteOff(62);
        QCOMPARE(backend.synthVoiceCount(), 1);
        backend.simulatePedal(64, 0);
        QCOMPARE(backend.synthVoiceCount(), 0);

        backend.cycleOutputMode();
        QCOMPARE(backend.outputMode(), int(Backend::OutputMode::MidiKeyboard));
        backend.cycleOutputMode();
        QCOMPARE(backend.outputMode(), int(Backend::OutputMode::Both));
        backend.cycleOutputMode();
        QCOMPARE(backend.outputMode(), int(Backend::OutputMode::Auto));
        backend.cycleOutputMode();
        QCOMPARE(backend.outputMode(), int(Backend::OutputMode::PcSpeakers));
        backend.setOutputMode(9);
        QCOMPARE(backend.outputMode(), int(Backend::OutputMode::Both));
        backend.setOutputMode(-4);
        QCOMPARE(backend.outputMode(), int(Backend::OutputMode::Auto));

        backend.setOutputMode(int(Backend::OutputMode::PcSpeakers));
        MidiSong song;
        song.durationMs = 2000;
        song.notes = {{60, 0, 500, true}, {64, 0, 500, true}};
        backend.loadSong(song);
        backend.setDemoMode(true);
        backend.setPlaying(true);
        QCOMPARE(backend.synthVoiceCount(), 2);
        backend.setOutputMode(int(Backend::OutputMode::MidiKeyboard));
        QCOMPARE(backend.synthVoiceCount(), 0);
        backend.setPlaying(false);
        backend.setDemoMode(false);

        backend.setOutputMode(int(Backend::OutputMode::PcSpeakers));
        backend.sendTestChord();
        QCOMPARE(backend.actionMessage(), QStringLiteral("Sent a C major arpeggio."));
        QCoreApplication::processEvents();
        QVERIFY(backend.synthVoiceCount() >= 1);
        backend.setView(1);
        backend.hearDrill();
        QCOMPARE(backend.actionMessage(), QString());
        QCoreApplication::processEvents();
        QVERIFY(backend.synthVoiceCount() >= 1);
        backend.setOutputMode(int(Backend::OutputMode::Auto));
    }

    void audioSynthTracksVoicesLazily() {
        const bool blocked = qEnvironmentVariable("QT_QPA_PLATFORM") == QStringLiteral("offscreen")
            || qEnvironmentVariableIsSet("KEYFLOW_NO_AUDIO");
        QVERIFY2(blocked, "the suite is offscreen, or KEYFLOW_NO_AUDIO is set");

        AudioSynth synth;
        QCOMPARE(synth.activeVoiceCount(), 0);
        QVERIFY(!synth.started());
        QVERIFY(!synth.sinkOpen());
        synth.setSustain(127);
        synth.setSoft(true);
        synth.noteOff(60);
        synth.allNotesOff();
        QVERIFY(!synth.started());
        synth.setSustain(0);
        synth.setSoft(false);

        synth.noteOn(60, 100);
        synth.noteOn(64, 90);
        synth.noteOn(67, 80);
        QCOMPARE(synth.activeVoiceCount(), 3);
        QVERIFY(synth.started());
        QVERIFY(!synth.sinkOpen());
        synth.noteOn(60, 110);
        QCOMPARE(synth.activeVoiceCount(), 3);
        synth.noteOn(-1, 100);
        synth.noteOn(128, 100);
        synth.noteOn(72, 0);
        QCOMPARE(synth.activeVoiceCount(), 3);

        synth.noteOff(64);
        QCOMPARE(synth.activeVoiceCount(), 2);
        synth.setSustain(80);
        synth.noteOff(60);
        QCOMPARE(synth.activeVoiceCount(), 2);
        synth.noteOff(67);
        QCOMPARE(synth.activeVoiceCount(), 2);
        synth.setSustain(63);
        QCOMPARE(synth.activeVoiceCount(), 0);

        synth.setSustain(64);
        synth.noteOn(72, 70);
        synth.noteOff(72);
        QCOMPARE(synth.activeVoiceCount(), 1);
        synth.noteOn(72, 70);
        QCOMPARE(synth.activeVoiceCount(), 1);
        synth.setSustain(0);
        QCOMPARE(synth.activeVoiceCount(), 1);
        synth.noteOff(72);
        QCOMPARE(synth.activeVoiceCount(), 0);

        synth.setSoft(true);
        synth.noteOn(48, 40);
        QCOMPARE(synth.activeVoiceCount(), 1);
        synth.setSoft(false);
        synth.allNotesOff();
        QCOMPARE(synth.activeVoiceCount(), 0);
        synth.noteOff(48);
        QCOMPARE(synth.activeVoiceCount(), 0);

        for (int i = 0; i < 40; ++i)
            synth.noteOn(20 + i, 100);
        QCOMPARE(synth.activeVoiceCount(), 32);
        synth.allNotesOff();
        QCOMPARE(synth.activeVoiceCount(), 0);
        synth.setSustain(200);
        synth.noteOn(60, 100);
        synth.noteOff(60);
        QCOMPARE(synth.activeVoiceCount(), 1);
        synth.setSustain(-10);
        QCOMPARE(synth.activeVoiceCount(), 0);
    }

    void musicFontUrlFollowsTheInstalledFile() {
        Backend backend;
        const QString path = QStringLiteral("/usr/share/fonts/noto/NotoMusic-Regular.ttf");
        if (QFileInfo::exists(path))
            QCOMPARE(backend.musicFontUrl(), QUrl::fromLocalFile(path));
        else
            QVERIFY(backend.musicFontUrl().isEmpty());
    }

    void midiEngineOpensGently() {
        MidiEngine engine;
        QVERIFY(!engine.statusMessage().isEmpty());
        engine.sendNoteOn(60, 80);
        engine.sendNoteOff(60);
        engine.sendTestChord();
        QVERIFY(!engine.connected() || !engine.deviceName().isEmpty());
    }

    void openMidiUsesThePicker() {
        FakePicker picker;
        Backend backend(&picker);
        backend.openMidi();
        QCOMPARE(picker.opens, 1);
    }

    void externalLibraryIsLazyAndSearchable() {
        {
            EnvVar env("KEYFLOW_MIDI_DIR", "none");
            Backend backend;
            QCOMPARE(backend.totalSongCount(), 5);
            QCOMPARE(backend.songGroup(), QStringLiteral("Built-in"));
        }
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString midiDir = root.filePath("midi");
        QVERIFY(QDir().mkpath(midiDir));
        {
            EnvVar env("KEYFLOW_MIDI_DIR", root.filePath("missing").toUtf8());
            Backend backend;
            QCOMPARE(backend.totalSongCount(), 5);
        }

        const QByteArray body = QByteArray::fromHex("00903c408360803c0000ff2f00");
        const QByteArray file = smf(0, 480, {body});
        QVERIFY(write(midiDir + "/listed.mid", file));
        QVERIFY(write(midiDir + "/also.mid", file));
        QVERIFY(write(midiDir + "/broken.mid", "not midi"));
        QVERIFY(write(midiDir + "/extra_song.mid", file));
        QVERIFY(write(midiDir + "/warm_up.midi", file));
        QVERIFY(write(midiDir + "/notes.txt", "ignore me"));
        const QByteArray manifest = QByteArrayLiteral(
            R"([{"group":"Games","title":"Listed Tune","file":"midi/listed.mid"},)"
            R"({"group":"Classical","title":"Also Tune","file":"also.mid"},)"
            R"({"group":"Missing","title":"Gone","file":"midi/gone.mid"},)"
            R"({"group":"Bad","title":"Broken Tune","file":"broken.mid"}])");
        QVERIFY(write(midiDir + "/manifest.json", manifest));

        EnvVar env("KEYFLOW_MIDI_DIR", midiDir.toUtf8());
        Backend backend;
        // Built-ins, then manifest entries whose files exist, then the other files.
        QCOMPARE(backend.totalSongCount(), 10);
        QCOMPARE(backend.songIndex(), 0);
        QCOMPARE(backend.songGroup(), QStringLiteral("Built-in"));
        QCOMPARE(backend.loadError(), QString());
        QCOMPARE(backend.songTitles().at(5), QStringLiteral("Listed Tune"));
        QCOMPARE(backend.songTitles().at(8), QStringLiteral("extra song"));
        QCOMPARE(backend.songTitles().at(9), QStringLiteral("warm up"));

        backend.setSongFilter(QStringLiteral("LiStEd GaMeS"));
        QCOMPARE(backend.filteredSongs().size(), 1);
        const QVariantMap listed = backend.filteredSongs().at(0).toMap();
        QCOMPARE(listed.value(QStringLiteral("title")).toString(), QStringLiteral("Listed Tune"));
        QCOMPARE(listed.value(QStringLiteral("group")).toString(), QStringLiteral("Games"));
        QCOMPARE(listed.value(QStringLiteral("index")).toInt(), 5);

        backend.setSongFilter(QStringLiteral("gone"));
        QCOMPARE(backend.filteredSongs().size(), 0);
        backend.setSongFilter(QStringLiteral("extra"));
        QCOMPARE(backend.filteredSongs().size(), 1);
        QCOMPARE(backend.filteredSongs().at(0).toMap().value(QStringLiteral("group")).toString(),
                 QStringLiteral("midi"));
        QCOMPARE(backend.filteredSongs().at(0).toMap().value(QStringLiteral("index")).toInt(), 8);

        // A bad file stays unread until it is chosen, and choosing it reports the error.
        backend.setSongFilter(QString());
        backend.setSongIndex(7);
        QCOMPARE(backend.songTitle(), QStringLiteral("Broken Tune"));
        QCOMPARE(backend.songGroup(), QStringLiteral("Bad"));
        QCOMPARE(backend.loadError(), QStringLiteral("Not a Standard MIDI file"));
        QVERIFY(backend.activeNotes().isEmpty());

        backend.setSongIndex(listed.value(QStringLiteral("index")).toInt());
        QCOMPARE(backend.loadError(), QString());
        QCOMPARE(backend.songTitle(), QStringLiteral("Listed Tune"));
        QCOMPARE(backend.songGroup(), QStringLiteral("Games"));
        QCOMPARE(backend.activeNotes().size(), 1);
        QCOMPARE(backend.activeNotes().at(0).toMap().value(QStringLiteral("midi")).toInt(), 60);

        backend.setSongFilter(QStringLiteral("also classical"));
        QCOMPARE(backend.filteredSongs().size(), 1);
        QCOMPARE(backend.filteredSongs().at(0).toMap().value(QStringLiteral("title")).toString(),
                 QStringLiteral("Also Tune"));
    }

    void demoModePlaysThroughWaitWithoutScoring() {
        Backend backend;
        MidiSong song;
        song.durationMs = 8000;
        song.notes = {{60, 1000, 400, true}, {64, 1000, 400, true}, {67, 2500, 300, true}};
        backend.loadSong(song);
        backend.setWaitMode(true);
        QVERIFY(!backend.demoMode());
        backend.toggleDemoMode();
        QVERIFY(backend.demoMode());
        backend.toggleDemoMode();
        QVERIFY(!backend.demoMode());

        backend.setPlaying(true);
        backend.advanceBy(5000);
        QVERIFY(closeTo(backend.songTime(), 1000, 0.01));
        QVERIFY(backend.waitingForKeys());

        backend.restart();
        backend.setDemoMode(true);
        backend.advanceBy(5000);
        QVERIFY(closeTo(backend.songTime(), 5000, 0.01));
        QVERIFY(!backend.waitingForKeys());
        QCOMPARE(backend.activeNotes().size(), 3);
        for (const QVariant &note : backend.activeNotes())
            QCOMPARE(note.toMap().value(QStringLiteral("state")).toString(), QStringLiteral("hit"));
        QCOMPARE(backend.hits(), 0);
        QCOMPARE(backend.wrongCount(), 0);
        QCOMPARE(backend.streak(), 0);
        QVERIFY(listHas(backend.flashNotes(), 60));
        QVERIFY(listHas(backend.flashNotes(), 67));
        QCOMPARE(backend.flashKind(), QStringLiteral("good"));

        backend.simulateNoteOn(72);
        QCOMPARE(backend.hits(), 0);
        QCOMPARE(backend.wrongCount(), 0);
        QCOMPARE(backend.streak(), 0);
        QCOMPARE(backend.lastFeedback(), QString());
        backend.simulateNoteOff(72);

        backend.setDemoMode(false);
        backend.restart();
        backend.setWaitMode(false);
        backend.setDemoMode(true);
        backend.advanceBy(1600);
        QCOMPARE(backend.wrongCount(), 0);
        QCOMPARE(backend.hits(), 0);
        QCOMPARE(backend.activeNotes().at(0).toMap().value(QStringLiteral("state")).toString(),
                 QStringLiteral("hit"));
        QCOMPARE(backend.activeNotes().at(2).toMap().value(QStringLiteral("state")).toString(),
                 QStringLiteral("upcoming"));
    }

    void loadMidiFileFromDisk() {
        Backend backend;
        QVERIFY(!backend.loadMidiFile(QStringLiteral("/tmp/keyflow-missing.mid")));
        QVERIFY(backend.loadError().contains(QStringLiteral("keyflow-missing.mid")));

        QTemporaryDir dir;
        const QString empty = dir.filePath("empty.mid");
        QVERIFY(write(empty, {}));
        QVERIFY(!backend.loadMidiFile(empty));
        QCOMPARE(backend.loadError(), QStringLiteral("The file is empty"));

        const QString junk = dir.filePath("notes.mid");
        QVERIFY(write(junk, "not midi"));
        QVERIFY(!backend.loadMidiFile(junk));
        QCOMPARE(backend.loadError(), QStringLiteral("Not a Standard MIDI file"));

        const QByteArray body = QByteArray::fromHex("00ff510307a12000903c408360803c0000ff2f00");
        const QString real = dir.filePath("one.mid");
        QVERIFY(write(real, smf(0, 480, {body})));
        QVERIFY(backend.loadMidiFile(real));
        QCOMPARE(backend.loadError(), QString());
        QCOMPARE(backend.songTitle(), QStringLiteral("one"));
    }

    void computerKeysFeedTheLog() {
        Backend backend;
        backend.setCaptureComputerKeys(true);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier);
        QCoreApplication::sendEvent(&backend, &press);
        // The filter is installed on the application, so deliver it there too.
        QCOMPARE(QCoreApplication::sendEvent(qApp, &press), true);
        QVERIFY(listHas(backend.pressedNotes(), 60));
        QCOMPARE(backend.midiLog().at(0).toMap().value(QStringLiteral("sourceKey")).toString(),
                 QStringLiteral("computer"));
        QKeyEvent release(QEvent::KeyRelease, Qt::Key_A, Qt::NoModifier);
        QCOMPARE(QCoreApplication::sendEvent(qApp, &release), true);
        QVERIFY(!listHas(backend.pressedNotes(), 60));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void difficultyArrangementsAreDeterministic() {
        MidiSong raw;
        raw.title = QStringLiteral("Levels");
        raw.durationMs = 4000;
        raw.notes = {
            {72, 0, 100, true},   {72, 0, 480, true}, {60, 0, 400, true},  {64, 0, 400, true},
            {67, 0, 400, true},   {76, 0, 300, true}, {48, 0, 200, false}, {36, 0, 150, false},
            {43, 0, 300, false},  {79, 40, 220, true}, {55, 40, 180, false}, {74, 100, 200, true},
            {38, 100, 80, false}, {71, 160, 200, true}, {42, 160, 90, false}, {88, 1000, 200, true},
            {30, 1000, 50, false}, {50, 1000, 200, false}, {40, 2000, 100, false}, {96, 2500, 100, true},
        };

        const MidiSong expert = arrangeForDifficulty(raw, Difficulty::Expert);
        QVERIFY(sameNotes(expert, raw));
        QCOMPARE(summarize(arrangeForDifficulty(raw, Difficulty::Normal)),
                 QStringLiteral("36@0/150L,60@0/400R,72@0/480R,55@40/180L,79@40/220R,74@100/200R,"
                                "42@160/90L,71@160/200R,30@1000/50L,50@1000/200L,88@1000/200R,"
                                "40@2000/100L,96@2500/100R"));
        QCOMPARE(summarize(arrangeForDifficulty(raw, Difficulty::Intermediate)),
                 QStringLiteral("36@0/350L,79@40/220R,30@1000/350L,88@1000/200R,40@2000/100R,96@2500/100R"));
        QCOMPARE(summarize(arrangeForDifficulty(raw, Difficulty::Beginner)),
                 QStringLiteral("79@40/220R,76@1000/200R,64@2000/100R,72@2500/100R"));

        const Difficulty levels[] = {Difficulty::Beginner, Difficulty::Intermediate, Difficulty::Normal, Difficulty::Expert};
        int previous = 0;
        for (int i = 0; i < 4; ++i) {
            const MidiSong once = arrangeForDifficulty(raw, levels[i]);
            const MidiSong twice = arrangeForDifficulty(raw, levels[i]);
            QVERIFY(sameNotes(once, twice));
            QVERIFY(previous == 0 || previous <= once.notes.size());
            previous = once.notes.size();
            if (levels[i] == Difficulty::Beginner) {
                double last = -1;
                for (const MidiNote &note : once.notes) {
                    QVERIFY(note.rightHand);
                    QVERIFY(note.midi >= 57 && note.midi <= 81);
                    if (last >= 0)
                        QVERIFY(note.startMs - last >= 220 - 0.05);
                    last = note.startMs;
                }
            }
        }
        QVERIFY(arrangeForDifficulty(raw, Difficulty::Beginner).notes.size()
                < arrangeForDifficulty(raw, Difficulty::Expert).notes.size());

        for (const MidiSong &song : MidiFile::builtInSongs()) {
            const MidiSong beginner = arrangeForDifficulty(song, Difficulty::Beginner);
            const MidiSong intermediate = arrangeForDifficulty(song, Difficulty::Intermediate);
            const MidiSong normal = arrangeForDifficulty(song, Difficulty::Normal);
            const MidiSong again = arrangeForDifficulty(song, Difficulty::Expert);
            QVERIFY(sameNotes(again, song));
            QVERIFY(sameNotes(beginner, arrangeForDifficulty(song, Difficulty::Beginner)));
            QVERIFY(sameNotes(intermediate, arrangeForDifficulty(song, Difficulty::Intermediate)));
            QVERIFY(sameNotes(normal, arrangeForDifficulty(song, Difficulty::Normal)));
            QVERIFY(beginner.notes.size() <= intermediate.notes.size());
            QVERIFY(intermediate.notes.size() <= normal.notes.size());
            QVERIFY(normal.notes.size() <= again.notes.size());
            double last = -1;
            for (const MidiNote &note : beginner.notes) {
                QVERIFY(note.rightHand);
                QVERIFY(note.midi >= 57 && note.midi <= 81);
                if (last >= 0)
                    QVERIFY(note.startMs - last >= 220 - 0.05);
                last = note.startMs;
            }
        }

        Backend backend;
        QCOMPARE(backend.difficulty(), 3);
        QCOMPARE(backend.rawNoteCount(), MidiFile::builtInSongs().at(0).notes.size());
        QCOMPARE(backend.activeNoteCount(), backend.rawNoteCount());
        backend.setWaitMode(false);
        backend.setPlaying(true);
        backend.advanceBy(800);
        QVERIFY(backend.songTime() > 0);
        backend.setDifficulty(0);
        QCOMPARE(backend.difficulty(), 0);
        QVERIFY(!backend.playing());
        QCOMPARE(backend.songTime(), 0);
        QCOMPARE(backend.hits(), 0);
        QCOMPARE(backend.wrongCount(), 0);
        QCOMPARE(backend.streak(), 0);
        QCOMPARE(backend.rawNoteCount(), MidiFile::builtInSongs().at(0).notes.size());
        QVERIFY(backend.activeNoteCount() < backend.rawNoteCount());
        QCOMPARE(backend.activeNoteCount(),
                 arrangeForDifficulty(MidiFile::builtInSongs().at(0), Difficulty::Beginner).notes.size());
        backend.setDifficulty(3);
        QCOMPARE(backend.activeNoteCount(), backend.rawNoteCount());
        backend.setDifficulty(9);
        QCOMPARE(backend.difficulty(), 3);
        backend.setDifficulty(-4);
        QCOMPARE(backend.difficulty(), 0);
    }

    void threePedalsFollowTheSp34() {
        Backend backend;
        QVERIFY(!backend.softDown());
        QVERIFY(!backend.sostenutoDown());
        QVERIFY(!backend.sustainDown());
        QCOMPARE(backend.sustainValue(), 0);

        backend.simulatePedal(67, 127);
        QVERIFY(backend.softDown());
        QVERIFY(!backend.sostenutoDown());
        QVERIFY(!backend.sustainDown());
        QCOMPARE(backend.midiLog().at(0).toMap().value(QStringLiteral("kind")).toString(), QStringLiteral("pedal"));
        QCOMPARE(backend.midiLog().at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Soft (CC67)"));
        backend.simulatePedal(67, 127);
        QCOMPARE(backend.midiLog().size(), 1);

        backend.simulatePedal(66, 64);
        QVERIFY(backend.sostenutoDown());
        QCOMPARE(backend.midiLog().at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Sostenuto (CC66)"));
        backend.simulatePedal(66, 63);
        QVERIFY(!backend.sostenutoDown());

        backend.simulatePedal(64, 83);
        QVERIFY(backend.sustainDown());
        QCOMPARE(backend.sustainValue(), 83);
        QCOMPARE(backend.midiLog().at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Sustain (CC64) 65%"));
        QVERIFY(backend.midiLog().at(0).toMap().value(QStringLiteral("sustain")).toBool());

        backend.simulatePedal(64, 40);
        QVERIFY(!backend.sustainDown());
        QCOMPARE(backend.sustainValue(), 40);
        QCOMPARE(backend.midiLog().at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Sustain (CC64) 31%"));
        const int logs = backend.midiLog().size();
        backend.simulatePedal(64, 40);
        QCOMPARE(backend.midiLog().size(), logs);
        backend.simulatePedal(1, 127);
        QCOMPARE(backend.midiLog().size(), logs);
        QVERIFY(backend.softDown());

        backend.simulatePedal(64, 200);
        QCOMPARE(backend.sustainValue(), 127);
        QVERIFY(backend.sustainDown());
        QCOMPARE(backend.midiLog().at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Sustain (CC64) 100%"));
        backend.simulatePedal(67, 0);
        QVERIFY(!backend.softDown());
    }

    void filteredSongsStayInGroups() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString midiDir = root.filePath("midi");
        QVERIFY(QDir().mkpath(midiDir));
        const QByteArray body = QByteArray::fromHex("00903c408360803c0000ff2f00");
        const QByteArray file = smf(0, 480, {body});
        QVERIFY(write(midiDir + "/a.mid", file));
        QVERIFY(write(midiDir + "/b.mid", file));
        QVERIFY(write(midiDir + "/c.mid", file));
        const QByteArray manifest = QByteArrayLiteral(
            R"([{"group":"Games","title":"Alpha Game","file":"a.mid"},)"
            R"({"group":"Classical","title":"Sonata","file":"b.mid"},)"
            R"({"group":"Games","title":"Beta Game","file":"c.mid"}])");
        QVERIFY(write(midiDir + "/manifest.json", manifest));

        EnvVar env("KEYFLOW_MIDI_DIR", midiDir.toUtf8());
        Backend backend;
        QCOMPARE(backend.totalSongCount(), 8);
        const QVariantList all = backend.filteredSongs();
        QCOMPARE(all.size(), 8);
        QStringList groups;
        QString previous;
        for (const QVariant &row : all) {
            const QString group = row.toMap().value(QStringLiteral("group")).toString();
            if (group == previous)
                continue;
            QVERIFY2(!groups.contains(group), qPrintable(group + " is split"));
            groups << group;
            previous = group;
        }
        QCOMPARE(groups, QStringList({QStringLiteral("Built-in"), QStringLiteral("Games"), QStringLiteral("Classical")}));
        QStringList games;
        for (const QVariant &row : all) {
            if (row.toMap().value(QStringLiteral("group")).toString() == QLatin1String("Games"))
                games << row.toMap().value(QStringLiteral("title")).toString();
        }
        QCOMPARE(games, QStringList({QStringLiteral("Alpha Game"), QStringLiteral("Beta Game")}));

        backend.setSongFilter(QStringLiteral("game"));
        const QVariantList found = backend.filteredSongs();
        QCOMPARE(found.size(), 2);
        QCOMPARE(found.at(0).toMap().value(QStringLiteral("title")).toString(), QStringLiteral("Alpha Game"));
        QCOMPARE(found.at(1).toMap().value(QStringLiteral("title")).toString(), QStringLiteral("Beta Game"));
        QCOMPARE(found.at(0).toMap().value(QStringLiteral("group")).toString(), QStringLiteral("Games"));
        QCOMPARE(found.at(1).toMap().value(QStringLiteral("group")).toString(), QStringLiteral("Games"));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend;

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QVERIFY(!backend.playing());
        QVERIFY(backend.waitMode());
        QCOMPARE(backend.difficulty(), 3);
        QCOMPARE(backend.activeNoteCount(), backend.rawNoteCount());
        QVERIFY(backend.rawNoteCount() > 0);
        auto *difficulty = item(window->contentItem(), "difficultyBox");
        QVERIFY(difficulty && difficulty->isVisible());
        QCOMPARE(difficulty->property("currentIndex").toInt(), 3);
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.playing());
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!backend.playing());

        // The caption reads on the accent: black on the fallback yellow.
        auto *button = item(window->contentItem(), "playButton");
        QVERIFY(button);
        QCOMPARE(button->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());
        const QPoint playAt = button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, playAt);
        QVERIFY(backend.playing());

        QTest::keyClick(window, Qt::Key_2);
        QCOMPARE(backend.view(), 1);
        auto *train = item(window->contentItem(), "trainView");
        auto *play = item(window->contentItem(), "playView");
        QVERIFY(train && train->isVisible());
        QVERIFY(play && !play->isVisible());
        QTest::keyClick(window, Qt::Key_3);
        QCOMPARE(backend.view(), 2);
        auto *midi = item(window->contentItem(), "midiView");
        QVERIFY(midi && midi->isVisible());
        auto *outputTarget = item(window->contentItem(), "outputTarget");
        QVERIFY(outputTarget && outputTarget->isVisible());
        const QString route = outputTarget->property("text").toString();
        QVERIFY(route.startsWith(QStringLiteral("Auto")));
        if (backend.connected())
            QVERIFY(route.contains(backend.deviceName()));
        else
            QVERIFY(route.contains(QStringLiteral("PC Speakers")));
        auto *pedalUnit = item(window->contentItem(), "pedalUnit");
        auto *softPedal = item(window->contentItem(), "softPedal");
        auto *sostPedal = item(window->contentItem(), "sostPedal");
        auto *sustainPedal = item(window->contentItem(), "sustainPedal");
        QVERIFY(pedalUnit && pedalUnit->isVisible());
        QVERIFY(softPedal && sostPedal && sustainPedal);
        const QColor idlePedal = softPedal->property("color").value<QColor>();
        backend.simulatePedal(67, 127);
        backend.simulatePedal(66, 96);
        backend.simulatePedal(64, 83);
        QVERIFY(backend.softDown());
        QVERIFY(backend.sostenutoDown());
        QVERIFY(backend.sustainDown());
        QCOMPARE(backend.sustainValue(), 83);
        QVERIFY(softPedal->property("color").value<QColor>() != idlePedal);
        QVERIFY(sostPedal->property("color").value<QColor>() != idlePedal);
        backend.simulatePedal(67, 0);
        backend.simulatePedal(66, 0);
        backend.simulatePedal(64, 0);
        auto *chord = item(window->contentItem(), "testChordButton");
        QVERIFY(chord);
        QTRY_VERIFY(chord->isVisible() && chord->width() > 0 && chord->height() > 0);
        QPoint chordAt;
        QTRY_VERIFY([&] {
            const QPoint now = chord->mapToScene(QPointF(chord->width() / 2, chord->height() / 2)).toPoint();
            const bool stable = now == chordAt && now.y() > 0;
            chordAt = now;
            return stable;
        }());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, chordAt);
        auto *action = item(window->contentItem(), "actionMessage");
        QVERIFY(action);
        // A plugged-in keyboard (or another Keyflow) gets the arpeggio. Otherwise
        // the button reports that no keyboard is connected.
        QTRY_VERIFY(action->property("text").toString().contains(QStringLiteral("keyboard"))
                    || action->property("text").toString().contains(QStringLiteral("arpeggio")));
        QTest::keyClick(window, Qt::Key_1);
        QCOMPARE(backend.view(), 0);
        QVERIFY(play->isVisible());

        QTest::keyClick(window, Qt::Key_W);
        QVERIFY(!backend.waitMode());
        // Wait is off and playback is still running, so pause before the popup.
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!backend.playing());

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QTest::keyClick(window, Qt::Key_C);
        QTRY_VERIFY(backend.computerKeys());
        QTRY_VERIFY(backend.captureComputerKeys());
        QTest::keyPress(window, Qt::Key_A);
        QVERIFY(listHas(backend.pressedNotes(), 60));
        QTest::keyRelease(window, Qt::Key_A);
        QVERIFY(!listHas(backend.pressedNotes(), 60));
        QTest::keyPress(window, Qt::Key_W);
        QVERIFY(listHas(backend.pressedNotes(), 61));
        QVERIFY(!backend.waitMode());
        QTest::keyRelease(window, Qt::Key_W);
        QTest::keyPress(window, Qt::Key_O);
        QVERIFY(listHas(backend.pressedNotes(), 73));
        QCOMPARE(backend.outputMode(), 0);
        QTest::keyRelease(window, Qt::Key_O);

        auto *key = item(window->contentItem(), "key60");
        QVERIFY(key);
        const QPoint keyAt = key->mapToScene(QPointF(key->width() / 2, key->height() / 2)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, keyAt);
        QVERIFY(!backend.midiLog().isEmpty());
        QCOMPARE(backend.midiLog().at(0).toMap().value(QStringLiteral("midi")).toInt(), 60);

        QTest::keyClick(window, Qt::Key_C);
        QTRY_VERIFY(!backend.computerKeys());
        QVERIFY(!backend.demoMode());
        auto *demo = item(window->contentItem(), "demoButton");
        QVERIFY(demo && demo->isVisible());
        const QPoint demoAt = demo->mapToScene(QPointF(demo->width() / 2, demo->height() / 2)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, demoAt);
        QVERIFY(backend.demoMode());
        QTest::keyClick(window, Qt::Key_D);
        QVERIFY(!backend.demoMode());

        auto *songPopup = window->findChild<QObject *>("songPopup");
        QVERIFY(songPopup);
        QTest::keyClick(window, Qt::Key_Slash);
        QTRY_VERIFY(songPopup->property("opened").toBool());
        auto *search = window->findChild<QQuickItem *>("songSearchField");
        QVERIFY(search);
        QTRY_VERIFY(search->hasActiveFocus());
        auto *popupContent = songPopup->property("contentItem").value<QQuickItem *>();
        QVERIFY(popupContent);
        QTRY_VERIFY(item(popupContent, "songSection"));
        QCOMPARE(item(popupContent, "songSection")->property("section").toString(), QStringLiteral("Built-in"));
        const bool playingNow = backend.playing();
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(backend.playing(), playingNow);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!songPopup->property("visible").toBool());

        QTest::keyClick(window, Qt::Key_Slash);
        QTRY_VERIFY(songPopup->property("opened").toBool());
        QTRY_VERIFY(search->hasActiveFocus());
        for (char letter : {'t', 'w', 'i', 'n', 'k', 'l', 'e'})
            QTest::keyClick(window, letter);
        QCOMPARE(backend.songFilter(), QStringLiteral("twinkle"));
        QCOMPARE(backend.filteredSongs().size(), 1);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!songPopup->property("opened").toBool());
        QCOMPARE(backend.songTitle(), QStringLiteral("Twinkle Twinkle (Warmup)"));
        QTRY_VERIFY(!songPopup->property("visible").toBool());

        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::keyClick(window, Qt::Key_H);
        auto *hum = window->findChild<QObject *>("humDialog");
        QVERIFY(hum);
        QTRY_VERIFY(hum->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!hum->property("visible").toBool());

        QCOMPARE(backend.outputMode(), 0);
        auto *outputBox = item(window->contentItem(), "outputBox");
        QVERIFY(outputBox && outputBox->isVisible());
        QCOMPARE(outputBox->property("currentIndex").toInt(), 0);
        QTest::keyClick(window, Qt::Key_O);
        QCOMPARE(backend.outputMode(), 1);
        QCOMPARE(outputBox->property("currentIndex").toInt(), 1);
        QTest::keyClick(window, Qt::Key_O);
        QTest::keyClick(window, Qt::Key_O);
        QTest::keyClick(window, Qt::Key_O);
        QCOMPARE(backend.outputMode(), 0);
        QCOMPARE(outputBox->property("currentIndex").toInt(), 0);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void transcribesAudioFileIntoMidiAndHarmony() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray body = QByteArray::fromHex("00903c408360803c0000ff2f00");
        const QByteArray midi = smf(0, 480, {body});
        const QString bin = fakeAudio2Midi(dir.path(), midi);
        EnvVar tool("KEYFLOW_AUDIO2MIDI_BIN", bin.toUtf8());
        EnvVar midiDir("KEYFLOW_MIDI_DIR", dir.filePath("midi").toUtf8());
        QVERIFY(QDir().mkpath(dir.filePath("midi")));
        const QString wav = dir.filePath("song.wav");
        QVERIFY(write(wav, "RIFF"));

        Backend backend;
        QCOMPARE(backend.totalSongCount(), 5);
        backend.transcribeAudioFile(wav, false, true);
        QTRY_VERIFY(!backend.transcribing());
        QCOMPARE(backend.loadError(), QString());
        QCOMPARE(backend.detectedKey(), QStringLiteral("C Major"));
        QVERIFY(closeTo(backend.detectedBpm(), 108.0, 0.01));
        QCOMPARE(backend.detectedScale(),
                 QStringList({QStringLiteral("C"), QStringLiteral("D"), QStringLiteral("E"), QStringLiteral("F"),
                              QStringLiteral("G"), QStringLiteral("A"), QStringLiteral("B")}));
        QCOMPARE(backend.recommendedChords().size(), 2);
        const QVariantMap first = backend.recommendedChords().at(0).toMap();
        QCOMPARE(first.value(QStringLiteral("bar")).toInt(), 1);
        QCOMPARE(first.value(QStringLiteral("chord")).toString(), QStringLiteral("C"));
        QCOMPARE(first.value(QStringLiteral("notes")).toStringList(),
                 QStringList({QStringLiteral("C3"), QStringLiteral("E3"), QStringLiteral("G3")}));
        QCOMPARE(first.value(QStringLiteral("alternatives")).toStringList(),
                 QStringList({QStringLiteral("Am"), QStringLiteral("Em")}));
        QVERIFY(backend.hasHarmonyInfo());
        QCOMPARE(backend.view(), 0);
        QCOMPARE(backend.songTitle(), QStringLiteral("song"));
        QCOMPARE(backend.activeNoteCount(), 1);
        QCOMPARE(backend.activeNotes().at(0).toMap().value(QStringLiteral("midi")).toInt(), 60);

        FakePicker picker;
        picker.audioPath = wav;
        Backend imported(&picker);
        imported.importAudio(true);
        QCOMPARE(picker.audioPicks, 1);
        QTRY_VERIFY(!imported.transcribing());
        QCOMPARE(imported.detectedKey(), QStringLiteral("C Major"));
        QVERIFY(imported.hasHarmonyInfo());

        imported.clearHarmonyInfo();
        QVERIFY(!imported.hasHarmonyInfo());
        QCOMPARE(imported.detectedKey(), QString());
        QVERIFY(imported.recommendedChords().isEmpty());
    }

    void missingAudio2MidiReportsError() {
        EnvVar tool("KEYFLOW_AUDIO2MIDI_BIN", "/no/such/audio2midi");
        Backend backend;
        backend.transcribeAudioFile(QStringLiteral("song.wav"), false, true);
        QVERIFY(!backend.transcribing());
        QVERIFY(backend.loadError().contains(QStringLiteral("audio2midi")));
        QVERIFY(!backend.hasHarmonyInfo());
    }

    void recordingRoundTripTranscribes() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray body = QByteArray::fromHex("00903c408360803c0000ff2f00");
        const QByteArray midi = smf(0, 480, {body});
        EnvVar tool("KEYFLOW_AUDIO2MIDI_BIN", fakeAudio2Midi(dir.path(), midi).toUtf8());
        EnvVar rec("KEYFLOW_PW_RECORD_BIN", fakePwRecord(dir.path()).toUtf8());
        EnvVar midiDir("KEYFLOW_MIDI_DIR", dir.filePath("midi").toUtf8());
        QVERIFY(QDir().mkpath(dir.filePath("midi")));

        Backend backend;
        backend.startRecording(false);
        QTRY_VERIFY(backend.recording());
        QCOMPARE(backend.recordingSeconds(), 0);
        backend.stopRecordingAndTranscribe(true);
        QTRY_VERIFY(!backend.recording());
        QTRY_VERIFY(!backend.transcribing());
        QCOMPARE(backend.loadError(), QString());
        QCOMPARE(backend.detectedKey(), QStringLiteral("C Major"));
        QVERIFY(backend.hasHarmonyInfo());
        QCOMPARE(backend.view(), 0);
        QCOMPARE(backend.activeNoteCount(), 1);

        Backend missing;
        EnvVar gone("KEYFLOW_PW_RECORD_BIN", "/no/such/pw-record");
        missing.startRecording(false);
        QVERIFY(!missing.recording());
        QVERIFY(missing.loadError().contains(QStringLiteral("pw-record")));
    }

    void humDialogOpensFromShortcut() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend;

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QTest::keyClick(window, Qt::Key_H);
        auto *hum = window->findChild<QObject *>("humDialog");
        QVERIFY(hum);
        QTRY_VERIFY(hum->property("opened").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!hum->property("visible").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void playlistLoopsAndAdvances() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray body = QByteArray::fromHex("00903c408360803c0000ff2f00");
        const QByteArray midi = smf(0, 480, {body});
        for (const char *name : {"jingle.mid", "silent.mid"}) {
            QFile f(dir.filePath(QString::fromLatin1(name)));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(midi);
        }
        QFile mf(dir.filePath(QStringLiteral("manifest.json")));
        QVERIFY(mf.open(QIODevice::WriteOnly));
        mf.write(R"([
            {"group":"Christmas Piano Classics","title":"Jingle Bells","file":"jingle.mid"},
            {"group":"Christmas Piano Classics","title":"Silent Night","file":"silent.mid"}
        ])");
        mf.close();

        EnvVar midiDir("KEYFLOW_MIDI_DIR", dir.path().toUtf8());
        Backend backend;
        // Christmas playlist is promoted right after Single Song
        QVERIFY(backend.playlistNames().size() >= 4);
        QVERIFY(backend.playlistNames().at(1).contains(QStringLiteral("Christmas")));
        QVERIFY(backend.startPlaylistByName(QStringLiteral("Christmas"), true));
        QVERIFY(backend.playlistActive());
        QVERIFY(backend.loopEnabled());
        QVERIFY(backend.demoMode());
        QVERIFY(backend.playing());
        QCOMPARE(backend.songTitle(), QStringLiteral("Jingle Bells"));
        QCOMPARE(backend.playlistPositionLabel(), QStringLiteral("1 / 2"));

        // Finishing track 1 advances to track 2 automatically and keeps playing
        backend.advanceBy(backend.songDuration() + 700.0);
        QCOMPARE(backend.songTitle(), QStringLiteral("Silent Night"));
        QCOMPARE(backend.playlistPositionLabel(), QStringLiteral("2 / 2"));
        QVERIFY(backend.playing());

        // Finishing track 2 loops back to track 1
        backend.advanceBy(backend.songDuration() + 700.0);
        QCOMPARE(backend.songTitle(), QStringLiteral("Jingle Bells"));
        QCOMPARE(backend.playlistPositionLabel(), QStringLiteral("1 / 2"));
        QVERIFY(backend.playing());

        // Previous wraps to last track when loop is enabled
        backend.previousTrack();
        QCOMPARE(backend.songTitle(), QStringLiteral("Silent Night"));
        QCOMPARE(backend.playlistPositionLabel(), QStringLiteral("2 / 2"));

        // Turning off loop stops at the end of the last track
        backend.setLoopEnabled(false);
        backend.advanceBy(backend.songDuration() + 700.0);
        QVERIFY(!backend.playing());
    }

    void casioToneTableMatchesTheCdpS150Guide() {
        QCOMPARE(kCasioToneCount, 10);
        const int programs[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
        const char *names[] = {
            "Grand Piano Standard", "Grand Piano Mellow", "Grand Piano Bright",
            "Elec. Piano 1", "Elec. Piano 2", "Elec. Piano 3",
            "Harpsichord", "Strings", "Pipe Organ", "Jazz Organ",
        };
        for (int i = 0; i < 10; ++i) {
            QCOMPARE(casioToneAt(i).program, programs[i]);
            QCOMPARE(casioToneAt(i).bankMsb, 0);
            QCOMPARE(QString::fromLatin1(casioToneAt(i).name), QString::fromLatin1(names[i]));
        }
        QCOMPARE(casioToneIndexById(QStringLiteral("organ")), 8);
        QCOMPARE(casioToneIndexById(QStringLiteral("piano")), 0);
        QCOMPARE(casioToneIndexById(QStringLiteral("jazz-organ")), 9);
        QCOMPARE(casioToneIndexById(QStringLiteral("nope")), -1);
        QCOMPARE(casioToneForGmProgram(0), 0);
        QCOMPARE(casioToneForGmProgram(4), 3);
        QCOMPARE(casioToneForGmProgram(19), 8);
        QCOMPARE(casioToneForGmProgram(33), 8);
        QCOMPARE(casioToneForGmProgram(40), 7);
        QCOMPARE(casioToneForGmProgram(48), 7);
    }

    void parserKeepsChannelsProgramsAndDrumNotes() {
        // Format 1: piano on ch 1 with program 0, bass on ch 2 with program 33,
        // drums on ch 10. Delta 0, note on, 500 ticks later note off.
        const QByteArray piano = QByteArray::fromHex("00c00000903c408360803c0000ff2f00");
        const QByteArray bass = QByteArray::fromHex("00c12100912440836081240000ff2f00");
        const QByteArray drums = QByteArray::fromHex("00992440836089240000ff2f00");
        const MidiSong song = MidiFile::parse(smf(1, 480, {piano, bass, drums}), QStringLiteral("band"));
        QCOMPARE(song.error, MidiError::Ok);
        QCOMPARE(song.notes.size(), 2);
        QCOMPARE(song.drumNotes.size(), 1);
        QCOMPARE(song.drumNotes.at(0).midi, 36);
        QCOMPARE(song.drumNotes.at(0).channel, 9);
        bool sawPiano = false;
        bool sawBass = false;
        for (const MidiNote &note : song.notes) {
            if (note.midi == 60) {
                sawPiano = true;
                QCOMPARE(note.channel, 0);
                QCOMPARE(note.program, 0);
            }
            if (note.midi == 36) {
                sawBass = true;
                QCOMPARE(note.channel, 1);
                QCOMPARE(note.program, 33);
            }
        }
        QVERIFY(sawPiano);
        QVERIFY(sawBass);
        QCOMPARE(pianoChannelOf(song), 0);
        QCOMPARE(notesOnChannel(song, 0).notes.size(), 1);
        QCOMPARE(notesOnChannel(song, 1).notes.size(), 1);
    }

    void toneChangeSendsBankSelectAndProgramChange() {
        Backend backend;
        backend.setOutputMode(int(Backend::OutputMode::MidiKeyboard));
        backend.clearMidiOutgoing();
        backend.setToneIndex(8);
        QCOMPARE(backend.toneIndex(), 8);
        QCOMPARE(backend.toneName(), QStringLiteral("Pipe Organ"));
        const QVector<MidiOutEvent> events = backend.midiOutgoing();
        QVERIFY(events.size() >= 3);
        QCOMPARE(events.at(0).kind, MidiOutEvent::Control);
        QCOMPARE(events.at(0).channel, 0);
        QCOMPARE(events.at(0).data1, 0);
        QCOMPARE(events.at(0).data2, 0);
        QCOMPARE(events.at(1).kind, MidiOutEvent::Control);
        QCOMPARE(events.at(1).data1, 32);
        QCOMPARE(events.at(1).data2, 0);
        QCOMPARE(events.at(2).kind, MidiOutEvent::Program);
        QCOMPARE(events.at(2).data1, 8);

        backend.clearMidiOutgoing();
        QVERIFY(backend.setToneByName(QStringLiteral("organ")));
        backend.cycleTone();
        QCOMPARE(backend.toneIndex(), 9);

        MidiSong song;
        song.durationMs = 1000;
        song.notes = {{60, 0, 400, true}};
        backend.loadSong(song);
        backend.setDemoMode(true);
        backend.clearMidiOutgoing();
        backend.setPlaying(true);
        backend.setPlaying(false);
        bool sawAllNotesOff = false;
        bool sawPianoProgram = false;
        for (const MidiOutEvent &event : backend.midiOutgoing()) {
            if (event.kind == MidiOutEvent::Control && event.data1 == 123)
                sawAllNotesOff = true;
            if (event.kind == MidiOutEvent::Program && event.channel == 0 && event.data1 == 0)
                sawPianoProgram = true;
        }
        QVERIFY(sawAllNotesOff);
        QVERIFY(sawPianoProgram);
        QCOMPARE(backend.toneIndex(), 9);
    }

    void bandModeKeepsThePianoPartForTraining() {
        const QByteArray piano = QByteArray::fromHex("00c00000903c408360803c0000ff2f00");
        const QByteArray bass = QByteArray::fromHex("00c12100912440836081240000ff2f00");
        const QByteArray drums = QByteArray::fromHex("00992440836089240000ff2f00");
        MidiSong song = MidiFile::parse(smf(1, 480, {piano, bass, drums}), QStringLiteral("band"));
        QCOMPARE(song.notes.size(), 2);

        Backend backend;
        backend.setOutputMode(int(Backend::OutputMode::MidiKeyboard));
        backend.loadSong(song);
        QCOMPARE(backend.rawNoteCount(), 2);
        backend.setBandMode(true);
        QVERIFY(backend.bandMode());
        QCOMPARE(backend.pianoChannel(), 0);
        QCOMPARE(backend.rawNoteCount(), 1);
        QCOMPARE(backend.activeNotes().at(0).toMap().value(QStringLiteral("midi")).toInt(), 60);
        QCOMPARE(backend.bandParts().size(), 2);

        backend.setWaitMode(false);
        backend.clearMidiOutgoing();
        backend.setDemoMode(true);
        backend.advanceBy(10);
        bool pianoOnBacking = false;
        bool pianoOnLive = false;
        bool bassOnCh2 = false;
        bool bassProgram = false;
        bool drumNote = false;
        for (const MidiOutEvent &event : backend.midiOutgoing()) {
            if (event.kind == MidiOutEvent::NoteOn && event.channel == 15 && event.data1 == 60)
                pianoOnBacking = true;
            if (event.kind == MidiOutEvent::NoteOn && event.channel == 0 && event.data1 == 60)
                pianoOnLive = true;
            if (event.kind == MidiOutEvent::NoteOn && event.channel == 1 && event.data1 == 36)
                bassOnCh2 = true;
            if (event.kind == MidiOutEvent::Program && event.channel == 1 && event.data1 == 8)
                bassProgram = true;
            if (event.kind == MidiOutEvent::NoteOn && event.channel == 9)
                drumNote = true;
        }
        QVERIFY(pianoOnBacking);
        QVERIFY(!pianoOnLive);
        QVERIFY(bassOnCh2);
        QVERIFY(bassProgram);
        QVERIFY(!drumNote);

        backend.setPartTone(1, 7);
        QCOMPARE(backend.bandParts().at(1).toMap().value(QStringLiteral("toneIndex")).toInt(), 7);
        backend.setPlaying(false);
        backend.setBandMode(false);
        QCOMPARE(backend.rawNoteCount(), 2);
    }

    void handsFollowNamedTracksThenSplitPoint() {
        auto namedTrack = [](const QByteArray &name, int midi) {
            QByteArray body;
            body.append(char(0x00));
            body.append(char(0xff));
            body.append(char(0x03));
            body.append(char(name.size()));
            body.append(name);
            body.append(char(0x00));
            body.append(char(0x90));
            body.append(char(midi));
            body.append(char(0x40));
            body.append(QByteArray::fromHex("8360"));
            body.append(char(0x80));
            body.append(char(midi));
            body.append(char(0x00));
            body.append(QByteArray::fromHex("00ff2f00"));
            return body;
        };
        const MidiSong named = MidiFile::parse(smf(1, 480, {namedTrack("Piano right", 48), namedTrack("Piano left", 72)}));
        QCOMPARE(named.error, MidiError::Ok);
        QVERIFY(named.handsFromFile);
        QCOMPARE(named.notes.size(), 2);
        for (const MidiNote &note : named.notes) {
            if (note.midi == 48)
                QVERIFY(note.rightHand);
            if (note.midi == 72)
                QVERIFY(!note.rightHand);
        }

        const QByteArray high = QByteArray::fromHex("00904840836080480000ff2f00");
        const QByteArray low = QByteArray::fromHex("00903040836080300000ff2f00");
        MidiSong split = MidiFile::parse(smf(0, 480, {high}));
        QCOMPARE(split.notes.size(), 1);
        QVERIFY(!split.handsFromFile);
        QVERIFY(split.notes.at(0).rightHand);
        assignHands(split, 80);
        QVERIFY(!split.notes.at(0).rightHand);
        assignHands(split, 60);
        QVERIFY(split.notes.at(0).rightHand);

        const MidiSong two = MidiFile::parse(smf(1, 480, {high, low}));
        QVERIFY(two.handsFromFile);
        for (const MidiNote &note : two.notes) {
            if (note.midi == 72)
                QVERIFY(note.rightHand);
            if (note.midi == 48)
                QVERIFY(!note.rightHand);
        }
    }

    void playbackVolumeScalesDemoAndLeavesLiveNotes() {
        Backend backend;
        QCOMPARE(backend.playbackVolume(), 65);
        backend.setOutputMode(int(Backend::OutputMode::MidiKeyboard));
        backend.setPlaybackVolume(50);
        QCOMPARE(backend.playbackVolume(), 50);

        MidiSong song;
        song.durationMs = 1000;
        song.notes = {{60, 0, 400, true, 0, 0, 100}};
        backend.loadSong(song);
        backend.clearMidiOutgoing();
        backend.setDemoMode(true);
        int demoVelocity = -1;
        int demoChannel = -1;
        int demoCc7 = -1;
        int demoCc11 = -1;
        int liveCc7 = -1;
        for (const MidiOutEvent &event : backend.midiOutgoing()) {
            if (event.kind == MidiOutEvent::NoteOn && event.data1 == 60) {
                demoVelocity = event.data2;
                demoChannel = event.channel;
            }
            if (event.kind == MidiOutEvent::Control && event.channel == 1 && event.data1 == 7)
                demoCc7 = event.data2;
            if (event.kind == MidiOutEvent::Control && event.channel == 1 && event.data1 == 11)
                demoCc11 = event.data2;
            if (event.kind == MidiOutEvent::Control && event.channel == 0 && event.data1 == 7)
                liveCc7 = event.data2;
        }
        QCOMPARE(demoVelocity, 50);
        QCOMPARE(demoChannel, 1);
        QCOMPARE(demoCc7, 64);
        QCOMPARE(demoCc11, 64);
        QCOMPARE(liveCc7, 127);

        backend.clearMidiOutgoing();
        backend.setPlaybackVolume(40);
        int movedCc7 = -1;
        for (const MidiOutEvent &event : backend.midiOutgoing()) {
            if (event.kind == MidiOutEvent::Control && event.channel == 1 && event.data1 == 7)
                movedCc7 = event.data2;
        }
        QCOMPARE(movedCc7, 51);

        backend.clearMidiOutgoing();
        backend.setToneIndex(8);
        bool toneOnDemo = false;
        bool volumeAfterTone = false;
        for (const MidiOutEvent &event : backend.midiOutgoing()) {
            if (event.kind == MidiOutEvent::Program && event.channel == 1 && event.data1 == 8)
                toneOnDemo = true;
            if (event.kind == MidiOutEvent::Control && event.channel == 1 && event.data1 == 7 && event.data2 == 51)
                volumeAfterTone = true;
        }
        QVERIFY(toneOnDemo);
        QVERIFY(volumeAfterTone);

        backend.clearMidiOutgoing();
        backend.setPlaying(false);
        int restoredCc7 = -1;
        int restoredLive = -1;
        for (const MidiOutEvent &event : backend.midiOutgoing()) {
            if (event.kind == MidiOutEvent::Control && event.channel == 1 && event.data1 == 7)
                restoredCc7 = event.data2;
            if (event.kind == MidiOutEvent::Control && event.channel == 0 && event.data1 == 7)
                restoredLive = event.data2;
        }
        QCOMPARE(restoredCc7, 127);
        QCOMPARE(restoredLive, 127);
        backend.setPlaybackVolume(50);

        backend.setDemoMode(false);
        backend.clearMidiOutgoing();
        backend.simulateNoteOn(64);
        int liveVelocity = -1;
        int liveNoteChannel = -1;
        for (const MidiOutEvent &event : backend.midiOutgoing()) {
            if (event.kind == MidiOutEvent::NoteOn && event.data1 == 64) {
                liveVelocity = event.data2;
                liveNoteChannel = event.channel;
            }
        }
        QCOMPARE(liveVelocity, 96);
        QCOMPARE(liveNoteChannel, 0);
        backend.simulateNoteOff(64);

        Backend remembered;
        QCOMPARE(remembered.playbackVolume(), 50);
        remembered.setPlaybackVolume(65);
    }

    void leftOnlyDemoLeavesTheRightHandForWaitMode() {
        MidiSong song;
        song.durationMs = 4000;
        song.notes = {{48, 1000, 400, false}, {72, 1000, 400, true}};
        Backend backend;
        backend.loadSong(song);
        backend.setDemoHands(1);
        backend.setDemoMode(true);
        backend.setWaitMode(true);
        backend.setPlaying(true);
        backend.advanceBy(2000);
        QVERIFY(closeTo(backend.songTime(), 1000, 0.01));
        QVERIFY(backend.waitingForKeys());
        QCOMPARE(backend.waitingLabel(), QStringLiteral("C5"));
        QCOMPARE(backend.activeNotes().at(0).toMap().value(QStringLiteral("state")).toString(),
                 QStringLiteral("hit"));
        QCOMPARE(backend.activeNotes().at(1).toMap().value(QStringLiteral("state")).toString(),
                 QStringLiteral("upcoming"));
        backend.simulateNoteOn(72);
        QVERIFY(!backend.waitingForKeys());
        QCOMPARE(backend.hits(), 1);
        backend.setPlaying(false);
        backend.setDemoHands(0);
    }

    void playRestartsAFinishedSongAndDemoStartsDirectly() {
        Backend backend;
        MidiSong song;
        song.durationMs = 800;
        song.notes = {{60, 0, 300, true}, {64, 400, 300, true}};
        backend.loadSong(song);
        backend.setWaitMode(false);
        backend.setDemoMode(true);
        QVERIFY(backend.playing());
        backend.advanceBy(2000);
        QVERIFY(!backend.playing());
        QVERIFY(backend.songTime() >= backend.songDuration());

        backend.setPlaying(true);
        QVERIFY(backend.playing());
        QVERIFY(closeTo(backend.songTime(), 0, 0.01));
        QCOMPARE(backend.activeNotes().at(0).toMap().value(QStringLiteral("state")).toString(),
                 QStringLiteral("hit"));

        backend.setPlaying(false);
        backend.setDemoMode(false);
        backend.restart();
        backend.setDemoMode(true);
        QVERIFY(backend.playing());
        QVERIFY(backend.demoMode());
        backend.setPlaying(false);
    }

    void repeatSongRestartsAndSectionLoopReturnsToA() {
        Backend backend;
        MidiSong song;
        song.durationMs = 1000;
        song.notes = {{60, 0, 200, true}, {64, 400, 200, true}, {67, 800, 150, true}};
        backend.loadSong(song);
        backend.setWaitMode(false);
        backend.setDemoMode(true);
        backend.setSongLoop(true);
        QVERIFY(backend.songLoop());
        backend.advanceBy(1800);
        QVERIFY(backend.playing());
        QVERIFY(backend.songTime() < backend.songDuration());
        QCOMPARE(backend.songLoopCount(), 1);
        QCOMPARE(backend.activeNotes().at(0).toMap().value(QStringLiteral("state")).toString(),
                 QStringLiteral("hit"));

        backend.setPlaying(false);
        backend.restart();
        backend.setPlaying(true);
        QVERIFY(backend.playing());
        backend.advanceBy(450);
        backend.setLoopPointA();
        backend.advanceBy(400);
        backend.setLoopPointB();
        QVERIFY(backend.sectionLoop());
        const double start = backend.loopStart();
        backend.advanceBy(400);
        QVERIFY(closeTo(backend.songTime(), start, 1.0));
        QVERIFY(backend.songLoopCount() >= 1);
        backend.clearSectionLoop();
        QVERIFY(!backend.sectionLoop());
        backend.setPlaying(false);
        backend.setSongLoop(false);
        backend.setDemoMode(false);
    }

    void trainStaffLightsHeldChordNotes() {
        Backend backend;
        backend.setView(1);
        backend.setDrillMode(QStringLiteral("chords"));
        const QVariantList chord = backend.drillTargetNotes();
        QVERIFY(chord.size() >= 3);
        QCOMPARE(backend.drillStaffMarks().size(), chord.size());
        QCOMPARE(backend.drillStaffMarks().at(0).toMap().value(QStringLiteral("state")).toString(),
                 QStringLiteral("pending"));
        backend.simulateNoteOn(chord.at(0).toInt());
        bool lit = false;
        for (const QVariant &mark : backend.drillStaffMarks()) {
            if (mark.toMap().value(QStringLiteral("midi")).toInt() == chord.at(0).toInt()) {
                QCOMPARE(mark.toMap().value(QStringLiteral("state")).toString(), QStringLiteral("held"));
                lit = true;
            }
        }
        QVERIFY(lit);
        backend.simulateNoteOff(chord.at(0).toInt());
        for (const QVariant &mark : backend.drillStaffMarks()) {
            if (mark.toMap().value(QStringLiteral("midi")).toInt() == chord.at(0).toInt())
                QCOMPARE(mark.toMap().value(QStringLiteral("state")).toString(), QStringLiteral("held"));
        }
        backend.simulateNoteOn(chord.at(0).toInt() == 61 ? 62 : 61);
        QCOMPARE(backend.drillStatusKind(), QStringLiteral("bad"));
    }

    void handSpanMovesAnImpossibleLeftHandChord() {
        MidiSong song;
        song.durationMs = 2000;
        // F#2, C#3, F#3, A#3 together: a major tenth, wider than a ninth.
        const int pitches[] = {42, 49, 54, 58};
        for (int midi : pitches) {
            MidiNote note;
            note.midi = midi;
            note.startMs = 0;
            note.durationMs = 800;
            note.rightHand = false;
            song.notes.append(note);
        }
        MidiNote later;
        later.midi = 56; // G#3, while the earlier left-hand notes are still down
        later.startMs = 400;
        later.durationMs = 300;
        later.rightHand = false;
        song.notes.append(later);

        repairHandSpans(song, 14);
        applySongFingering(song);

        int leftLow = 128;
        int leftHigh = -1;
        bool movedOuter = false;
        for (const MidiNote &note : song.notes) {
            if (note.startMs > 0)
                continue;
            if (note.midi == 58)
                movedOuter = note.rightHand;
            if (!note.rightHand) {
                leftLow = qMin(leftLow, note.midi);
                leftHigh = qMax(leftHigh, note.midi);
            }
            QVERIFY(!note.roll);
        }
        QVERIFY(movedOuter);
        QVERIFY(leftHigh - leftLow <= 14);

        // One finger never holds two keys at once.
        for (int i = 0; i < song.notes.size(); ++i) {
            for (int j = i + 1; j < song.notes.size(); ++j) {
                const MidiNote &a = song.notes.at(i);
                const MidiNote &b = song.notes.at(j);
                if (a.rightHand != b.rightHand || a.finger != b.finger || a.midi == b.midi)
                    continue;
                const bool overlap = a.startMs < b.startMs + b.durationMs && b.startMs < a.startMs + a.durationMs;
                QVERIFY(!overlap);
            }
        }

        MidiSong chord;
        chord.notes = {
            {60, 0, 500, true},
            {64, 0, 500, true},
            {67, 0, 500, true},
            {48, 0, 500, false},
            {55, 0, 500, false},
        };
        repairHandSpans(chord, 14);
        applySongFingering(chord);
        for (const MidiNote &note : chord.notes) {
            QVERIFY(!note.roll);
            if (note.midi >= 60)
                QVERIFY(note.rightHand);
            else
                QVERIFY(!note.rightHand);
        }
        QCOMPARE(chord.notes.at(0).finger, 1);
        QCOMPARE(chord.notes.at(1).finger, 3);
        QCOMPARE(chord.notes.at(2).finger, 5);
        QCOMPARE(chord.notes.at(3).finger, 5);
        QCOMPARE(chord.notes.at(4).finger, 1);

        MidiSong octave;
        octave.notes = {{48, 0, 400, false}, {60, 0, 400, false}};
        repairHandSpans(octave, 14);
        QVERIFY(!octave.notes.at(0).rightHand);
        QVERIFY(!octave.notes.at(1).rightHand);
        QVERIFY(!octave.notes.at(0).roll);

        MidiSong named;
        named.handsFromFile = true;
        named.notes = song.notes;
        for (MidiNote &note : named.notes)
            note.rightHand = false;
        repairHandSpans(named, 14);
        for (const MidiNote &note : named.notes) {
            if (note.startMs == 0)
                QVERIFY(!note.rightHand);
        }
        QVERIFY(named.notes.at(0).roll);
    }

    void fingeringHintsFollowTheHintsSwitch() {
        QCOMPARE(fingerFromText(QStringLiteral("3")), 3);
        QCOMPARE(fingerFromText(QStringLiteral("R2")), 2);
        QCOMPARE(fingerFromText(QStringLiteral("nope")), 0);
        const QVector<FingerHint> triad = chordFingering({60, 64, 67}, true);
        QCOMPARE(triad.size(), 3);
        QCOMPARE(triad.at(0).finger, 1);
        QCOMPARE(triad.at(1).finger, 3);
        QCOMPARE(triad.at(2).finger, 5);
        const QVector<FingerHint> left = chordFingering({48, 52, 55}, false);
        QCOMPARE(left.at(0).finger, 5);
        QCOMPARE(left.at(2).finger, 1);
        const QVector<FingerHint> scale = scaleFingering(0, {60, 62, 64, 65, 67, 69, 71, 72});
        QCOMPARE(scale.at(0).finger, 1);
        QCOMPARE(scale.at(3).finger, 1);
        QCOMPARE(scale.at(7).finger, 5);

        Backend backend;
        backend.setView(1);
        backend.setDrillMode(QStringLiteral("chords"));
        QVERIFY(backend.drillShowHints());
        QVERIFY(!backend.fingerHints().isEmpty());
        QVERIFY(backend.handPlacement().contains(QStringLiteral("thumb")));
        backend.setDrillShowHints(false);
        QVERIFY(backend.fingerHints().isEmpty());
        QVERIFY(backend.handPlacement().isEmpty());
        backend.setDrillShowHints(true);

        // Lyric "4" on the same tick as C4 becomes a file finger and is kept.
        QByteArray body;
        body.append(char(0x00));
        body.append(char(0xff));
        body.append(char(0x05));
        body.append(char(0x01));
        body.append(char('4'));
        body.append(QByteArray::fromHex("00903c408360803c0000ff2f00"));
        const MidiSong song = MidiFile::parse(smf(0, 480, {body}));
        QCOMPARE(song.notes.size(), 1);
        QCOMPARE(song.notes.at(0).finger, 4);
        QVERIFY(song.notes.at(0).fingerFromFile);
    }

    void trainLoopRepeatsTheSameDrill() {
        Backend backend;
        backend.setView(1);
        backend.setDrillMode(QStringLiteral("chords"));
        const QString prompt = backend.drillPrompt();
        const QVariantList chord = backend.drillTargetNotes();
        backend.setDrillLoop(true);
        QVERIFY(backend.drillLoop());
        for (int i = chord.size() - 1; i >= 0; --i) {
            backend.simulateNoteOn(chord.at(i).toInt());
            backend.simulateNoteOff(chord.at(i).toInt());
        }
        QVERIFY(!backend.drillSolved());
        QCOMPARE(backend.drillPrompt(), prompt);
        QCOMPARE(backend.drillLoopCount(), 1);
        QVERIFY(backend.drillLoopLabel().contains(QStringLiteral("Loop")));
        QVERIFY(!backend.fingerHints().isEmpty());
        QCOMPARE(backend.drillStaffMarks().at(0).toMap().value(QStringLiteral("state")).toString(),
                 QStringLiteral("pending"));

        backend.setDrillMode(QStringLiteral("scales"));
        backend.setDrillLoop(true);
        const QVariantList scale = backend.drillTargetNotes();
        QVERIFY(scale.size() >= 13);
        QCOMPARE(scale.first().toInt(), scale.last().toInt());
        QVERIFY(backend.fingerHints().size() == scale.size());

        backend.setDrillLoopSet(true);
        QVERIFY(backend.drillLoopSet());
        const QString first = backend.drillPrompt();
        const QVariantList item = backend.drillTargetNotes();
        for (const QVariant &step : item) {
            backend.simulateNoteOn(step.toInt());
            backend.simulateNoteOff(step.toInt());
        }
        QVERIFY(backend.drillPrompt() != first || backend.drillLoopCount() >= 1);
        backend.setDrillLoop(false);
        QVERIFY(!backend.drillLoop());
    }
};

QTEST_MAIN(KeyflowTests)
#include "keyflow_tests.moc"
