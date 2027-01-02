#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// One note from a Standard MIDI File, timed in milliseconds at the file's tempo.
struct MidiNote {
    int midi = 0;
    double startMs = 0;
    double durationMs = 0;
    // Middle C and above is the right hand. Below middle C is the left hand.
    bool rightHand = true;
    int channel = 0;
    int program = 0;
    int velocity = 88;
    int track = 0;
    int finger = 0; // 1-5 when a lyric/text finger was present or later assigned
    bool fingerFromFile = false;
    bool roll = false; // chord cannot be held inside the hand-span limit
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
    QVector<MidiNote> drumNotes;
    double durationMs = 0;
    int channelProgram[16] = {};
    QStringList trackNames;
    // True when hands came from track names or two separated piano tracks/channels.
    bool handsFromFile = false;
    bool ok() const { return error == MidiError::Ok; }
};

// Practice reductions of one performance. Expert is the song itself.
enum class Difficulty { Beginner = 0, Intermediate = 1, Normal = 2, Expert = 3 };

// Pure: the same input and level always produce the same notes.
MidiSong arrangeForDifficulty(const MidiSong &raw, Difficulty difficulty);

// Channel the player is learning. Prefers a GM piano-family part, then the
// channel with the most notes. Returns -1 when the song has no pitched notes.
int pianoChannelOf(const MidiSong &song);

// Notes on one channel. Channel < 0 keeps every pitched note.
MidiSong notesOnChannel(const MidiSong &song, int channel);

// Assign left/right from track names or two separated parts, else split at splitPoint.
void assignHands(MidiSong &song, int splitPoint = 60);

// Standard MIDI File reader (format 0 and format 1) plus the five built-in songs.
class MidiFile {
public:
    static MidiSong parse(const QByteArray &data, const QString &title = {});
    static MidiSong loadFile(const QString &path);
    static QVector<MidiSong> builtInSongs();
};
