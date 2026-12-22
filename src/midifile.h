#pragma once

#include <QString>
#include <QVector>

// One note from a Standard MIDI File, timed in milliseconds at the file's tempo.
struct MidiNote {
    int midi = 0;
    double startMs = 0;
    double durationMs = 0;
    // Middle C and above is the right hand. Below middle C is the left hand.
    bool rightHand = true;
};

enum class MidiError {
    Ok = 0,
    Empty,
    NotMidi,
    Truncated,
    UnsupportedFormat,
    Smpte,
    BadTrack
};

struct MidiSong {
    QString title;
    MidiError error = MidiError::Ok;
    QVector<MidiNote> notes;
    double durationMs = 0;
    bool ok() const { return error == MidiError::Ok; }
};

// Practice reductions of one performance. Expert is the song itself.
enum class Difficulty { Beginner = 0, Intermediate = 1, Normal = 2, Expert = 3 };

// Pure: the same input and level always produce the same notes.
MidiSong arrangeForDifficulty(const MidiSong &raw, Difficulty difficulty);

// Standard MIDI File reader (format 0 and format 1) plus the five built-in songs.
class MidiFile {
public:
    static MidiSong parse(const QByteArray &data, const QString &title = {});
    static MidiSong loadFile(const QString &path);
    static QVector<MidiSong> builtInSongs();
};
