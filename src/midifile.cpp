#include "midifile.h"

#include "casiotone.h"
#include "fingering.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <algorithm>
#include <cmath>

namespace {

int read16(const QByteArray &data, int i) {
    return (static_cast<unsigned char>(data.at(i)) << 8) | static_cast<unsigned char>(data.at(i + 1));
}

quint32 read32(const QByteArray &data, int i) {
    return (quint32(static_cast<unsigned char>(data.at(i))) << 24)
        | (quint32(static_cast<unsigned char>(data.at(i + 1))) << 16)
        | (quint32(static_cast<unsigned char>(data.at(i + 2))) << 8)
        | quint32(static_cast<unsigned char>(data.at(i + 3)));
}

// A MIDI variable-length quantity. False when the bytes run out or never end.
bool readVlq(const QByteArray &data, int end, int &i, int &value) {
    value = 0;
    for (int n = 0; n < 4; ++n) {
        if (i >= end)
            return false;
        const int byte = static_cast<unsigned char>(data.at(i++));
        value = (value << 7) | (byte & 0x7f);
        if ((byte & 0x80) == 0)
            return true;
    }
    return false;
}

int dataLength(int status) {
    switch (status & 0xf0) {
    case 0x80:
    case 0x90:
    case 0xA0:
    case 0xB0:
    case 0xE0:
        return 2;
    case 0xC0:
    case 0xD0:
        return 1;
    default:
        return -1;
    }
}

struct TempoPoint {
    int tick = 0;
    int usPerQuarter = 500000;
};

double ticksToMs(int tick, int tpq, const QVector<TempoPoint> &tempos) {
    double us = 0;
    int prev = 0;
    int usq = 500000;
    for (const TempoPoint &point : tempos) {
        if (point.tick >= tick)
            break;
        us += (point.tick - prev) * (double(usq) / tpq);
        prev = point.tick;
        usq = point.usPerQuarter;
    }
    us += (tick - prev) * (double(usq) / tpq);
    return us / 1000.0;
}

struct OpenNote {
    int midi = 0;
    int channel = 0;
    int program = 0;
    int velocity = 88;
    int track = 0;
    int finger = 0;
    int startTick = 0;
};

struct PendingNote {
    int midi = 0;
    int channel = 0;
    int program = 0;
    int velocity = 88;
    int track = 0;
    int finger = 0;
    int startTick = 0;
    int endTick = 0;
};

struct FingerMark {
    int tick = 0;
    int track = 0;
    int finger = 0;
};

void closeNote(QVector<OpenNote> &open, QVector<PendingNote> &notes, int midi, int channel, int tick) {
    for (int n = 0; n < open.size(); ++n) {
        if (open.at(n).midi == midi && open.at(n).channel == channel) {
            const OpenNote held = open.at(n);
            notes.append({held.midi, held.channel, held.program, held.velocity, held.track, held.finger, held.startTick, tick});
            open.removeAt(n);
            return;
        }
    }
}

// One track. Tempos and notes are appended to the shared lists. Running status
// is per track, and a meta event does not cancel it. Program changes are kept
// per channel so a later note on that channel uses the last program.
bool parseTrack(const QByteArray &data, int &pos, int trackEnd, QVector<TempoPoint> &tempos,
                QVector<PendingNote> &notes, QVector<PendingNote> &drums, int program[16], int track,
                QString &trackName, QVector<FingerMark> &fingers, int &lastTick) {
    int status = 0;
    int tick = 0;
    QVector<OpenNote> open;
    QVector<OpenNote> openDrums;
    while (pos < trackEnd) {
        int delta = 0;
        if (!readVlq(data, trackEnd, pos, delta))
            return false;
        tick += delta;
        if (pos >= trackEnd)
            return false;
        const int lead = static_cast<unsigned char>(data.at(pos));
        if (lead == 0xff) {
            ++pos;
            if (pos >= trackEnd)
                return false;
            const int type = static_cast<unsigned char>(data.at(pos++));
            int length = 0;
            if (!readVlq(data, trackEnd, pos, length) || pos + length > trackEnd)
                return false;
            if (type == 0x2f) {
                pos += length;
                lastTick = std::max(lastTick, tick);
                break;
            }
            if (type == 0x51 && length == 3) {
                const int us = (static_cast<unsigned char>(data.at(pos)) << 16)
                    | (static_cast<unsigned char>(data.at(pos + 1)) << 8)
                    | static_cast<unsigned char>(data.at(pos + 2));
                tempos.append({tick, us > 0 ? us : 500000});
            }
            if ((type == 0x03 || type == 0x04) && length > 0 && trackName.isEmpty())
                trackName = QString::fromLatin1(data.mid(pos, length)).trimmed();
            if ((type == 0x01 || type == 0x05) && length > 0) {
                const int finger = fingerFromText(QString::fromLatin1(data.mid(pos, length)));
                if (finger > 0)
                    fingers.append({tick, track, finger});
            }
            pos += length;
        } else if (lead == 0xf0 || lead == 0xf7) {
            ++pos;
            int length = 0;
            if (!readVlq(data, trackEnd, pos, length) || pos + length > trackEnd)
                return false;
            pos += length;
            status = 0;
        } else if (lead >= 0xf0) {
            // System common messages that occasionally appear in a file.
            ++pos;
            const int extra = lead == 0xf2 ? 2 : (lead == 0xf1 || lead == 0xf3) ? 1 : 0;
            if (pos + extra > trackEnd)
                return false;
            pos += extra;
            status = 0;
        } else {
            int current = status;
            if (lead & 0x80) {
                current = lead;
                status = lead;
                ++pos;
            }
            const int length = dataLength(current);
            if (length < 0 || status == 0 || pos + length > trackEnd)
                return false;
            const int d1 = static_cast<unsigned char>(data.at(pos));
            const int d2 = length == 2 ? static_cast<unsigned char>(data.at(pos + 1)) : 0;
            pos += length;
            const int command = current & 0xf0;
            const int channel = current & 0x0f;
            if (command == 0xc0) {
                program[channel] = d1 & 0x7f;
            } else if (channel == kCasioDrumChannel && command == 0x90 && d2 > 0) {
                openDrums.append({d1, channel, program[channel], d2, track, 0, tick});
            } else if (channel == kCasioDrumChannel && (command == 0x80 || (command == 0x90 && d2 == 0))) {
                closeNote(openDrums, drums, d1, channel, tick);
            } else if (channel != kCasioDrumChannel && command == 0x90 && d2 > 0) {
                open.append({d1, channel, program[channel], d2, track, 0, tick});
            } else if (channel != kCasioDrumChannel && (command == 0x80 || (command == 0x90 && d2 == 0))) {
                closeNote(open, notes, d1, channel, tick);
            }
        }
        lastTick = std::max(lastTick, tick);
    }
    for (const OpenNote &held : open)
        notes.append({held.midi, held.channel, held.program, held.velocity, held.track, held.finger, held.startTick, std::max(held.startTick, lastTick)});
    for (const OpenNote &held : openDrums)
        drums.append({held.midi, held.channel, held.program, held.velocity, held.track, held.finger, held.startTick, std::max(held.startTick, lastTick)});
    return true;
}

void writeVlq(QByteArray &out, int value) {
    quint32 v = quint32(std::max(0, value));
    quint32 buffer = v & 0x7f;
    while ((v >>= 7) != 0) {
        buffer <<= 8;
        buffer |= (v & 0x7f) | 0x80;
    }
    while (true) {
        out.append(char(buffer & 0xff));
        if (buffer & 0x80)
            buffer >>= 8;
        else
            break;
    }
}

void write16(QByteArray &out, int value) {
    out.append(char((value >> 8) & 0xff));
    out.append(char(value & 0xff));
}

void write32(QByteArray &out, quint32 value) {
    out.append(char((value >> 24) & 0xff));
    out.append(char((value >> 16) & 0xff));
    out.append(char((value >> 8) & 0xff));
    out.append(char(value & 0xff));
}

struct RawEvent {
    int tick = 0;
    int status = 0;
    int data1 = 0;
    int data2 = 0;
};

QByteArray renderFormat0(QVector<RawEvent> events) {
    std::stable_sort(events.begin(), events.end(), [](const RawEvent &a, const RawEvent &b) {
        if (a.tick != b.tick)
            return a.tick < b.tick;
        return a.status < b.status;
    });
    QByteArray track;
    int last = 0;
    for (const RawEvent &event : events) {
        writeVlq(track, event.tick - last);
        last = event.tick;
        if (event.status == 0x51) {
            track.append(char(0xff));
            track.append(char(0x51));
            track.append(char(0x03));
            track.append(char((event.data1 >> 16) & 0xff));
            track.append(char((event.data1 >> 8) & 0xff));
            track.append(char(event.data1 & 0xff));
        } else {
            track.append(char(event.status));
            track.append(char(event.data1));
            track.append(char(event.data2));
        }
    }
    writeVlq(track, 0);
    track.append(char(0xff));
    track.append(char(0x2f));
    track.append(char(0x00));

    constexpr int tpq = 480;
    QByteArray file;
    file.append("MThd");
    write32(file, 6);
    write16(file, 0);
    write16(file, 1);
    write16(file, tpq);
    file.append("MTrk");
    write32(file, quint32(track.size()));
    file.append(track);
    return file;
}

void addNote(QVector<RawEvent> &events, int start, int midi, int duration) {
    const int end = start + std::max(1, duration);
    events.append({start, 0x90, midi, 78});
    events.append({end, 0x80, midi, 0});
}

MidiSong songFrom(const QString &title, const QVector<RawEvent> &events) {
    QVector<RawEvent> withTempo = events;
    withTempo.prepend({0, 0x51, 500000, 0});
    MidiSong song = MidiFile::parse(renderFormat0(withTempo), title);
    song.title = title;
    return song;
}

MidiSong odeToJoy() {
    QVector<RawEvent> events;
    constexpr int q = 480;
    constexpr int e = 240;
    constexpr int dq = 720;
    constexpr int h = 960;
    constexpr int bar = 1920;
    int t = 0;
    auto rh = [&](int midi, int dur) {
        addNote(events, t, midi, dur);
        t += dur;
    };
    rh(64, q); rh(64, q); rh(65, q); rh(67, q);
    rh(67, q); rh(65, q); rh(64, q); rh(62, q);
    rh(60, q); rh(60, q); rh(62, q); rh(64, q);
    rh(64, dq); rh(62, e); rh(62, h);
    rh(64, q); rh(64, q); rh(65, q); rh(67, q);
    rh(67, q); rh(65, q); rh(64, q); rh(62, q);
    rh(60, q); rh(60, q); rh(62, q); rh(64, q);
    rh(62, dq); rh(60, e); rh(60, h);
    addNote(events, 0 * bar, 48, bar);
    addNote(events, 1 * bar, 43, bar);
    addNote(events, 2 * bar, 48, bar / 2);
    addNote(events, 2 * bar + bar / 2, 43, bar / 2);
    addNote(events, 3 * bar, 48, bar);
    addNote(events, 4 * bar, 48, bar);
    addNote(events, 5 * bar, 43, bar);
    addNote(events, 6 * bar, 48, bar / 2);
    addNote(events, 6 * bar + bar / 2, 43, bar / 2);
    addNote(events, 7 * bar, 48, bar);
    return songFrom("Ode to Joy (Two Hands)", events);
}

MidiSong furElise() {
    QVector<RawEvent> events;
    constexpr int e = 240;
    int t = 0;
    auto seq = [&](std::initializer_list<int> notes) {
        for (int midi : notes) {
            if (midi > 0)
                addNote(events, t, midi, e - 20);
            t += e;
        }
    };
    seq({76, 75, 76, 75, 76, 71, 74, 72, 69});
    t += e;
    seq({60, 64, 69});
    t += e;
    seq({71});
    t += e;
    seq({64, 68, 71});
    t += e;
    seq({72});
    seq({76, 75, 76, 75, 76, 71, 74, 72, 69});
    t += e;
    seq({60, 64, 69});
    t += e;
    seq({71});
    t += e;
    seq({64, 72, 71, 69});
    for (int b = 0; b + 1440 <= t; b += 1440) {
        addNote(events, b, 45, 720);
        addNote(events, b + 720, 40, 700);
    }
    return songFrom("Für Elise (Opening Theme)", events);
}

MidiSong twinkle() {
    QVector<RawEvent> events;
    constexpr int q = 480;
    constexpr int h = 960;
    int t = 0;
    auto add = [&](int midi, int dur) {
        addNote(events, t, midi, dur);
        t += dur;
    };
    auto line = [&](int a, int b, int c, int d) {
        add(a, q); add(a, q); add(b, q); add(b, q); add(c, q); add(c, q); add(d, h);
    };
    line(60, 67, 69, 67);
    line(65, 64, 62, 60);
    line(67, 65, 64, 62);
    line(67, 65, 64, 62);
    line(60, 67, 69, 67);
    line(65, 64, 62, 60);
    const int roots[] = {48, 48, 53, 48, 48, 43, 48, 43, 48, 48, 53, 48};
    for (int i = 0; i < 12; ++i)
        addNote(events, i * 1920, roots[i], 1900);
    return songFrom("Twinkle Twinkle (Warmup)", events);
}

MidiSong cMajorScale() {
    QVector<RawEvent> events;
    constexpr int step = 240;
    const int right[] = {60, 62, 64, 65, 67, 69, 71, 72, 72, 71, 69, 67, 65, 64, 62, 60};
    const int left[] = {36, 38, 40, 41, 43, 45, 47, 48, 48, 47, 45, 43, 41, 40, 38, 36};
    for (int i = 0; i < 16; ++i) {
        addNote(events, i * step, right[i], step - 20);
        addNote(events, i * step, left[i], step - 20);
    }
    return songFrom("C Major Two-Hand Scale", events);
}

MidiSong canon() {
    QVector<RawEvent> events;
    constexpr int e = 240;
    struct Chord {
        int bass;
        int a;
        int b;
        int c;
    };
    const Chord chords[] = {
        {50, 62, 66, 69}, {45, 61, 64, 69}, {47, 71, 74, 78}, {42, 66, 69, 73},
        {43, 67, 71, 74}, {50, 62, 66, 69}, {43, 67, 71, 74}, {45, 64, 69, 73},
    };
    int t = 0;
    for (const Chord &chord : chords) {
        addNote(events, t, chord.bass, e * 4 - 20);
        addNote(events, t, chord.a, e - 20);
        addNote(events, t + e, chord.b, e - 20);
        addNote(events, t + 2 * e, chord.c, e - 20);
        addNote(events, t + 3 * e, chord.b, e - 20);
        t += e * 4;
    }
    return songFrom("Canon in D (Arpeggio)", events);
}

} // namespace

MidiSong MidiFile::parse(const QByteArray &data, const QString &title) {
    MidiSong song;
    song.title = title;
    if (data.isEmpty()) {
        song.error = MidiError::Empty;
        return song;
    }
    if (data.size() < 4 || data.left(4) != "MThd") {
        song.error = MidiError::NotMidi;
        return song;
    }
    if (data.size() < 14) {
        song.error = MidiError::Truncated;
        return song;
    }
    const quint32 headerLength = read32(data, 4);
    if (headerLength < 6 || data.size() < 8 + int(headerLength)) {
        song.error = MidiError::Truncated;
        return song;
    }
    const int format = read16(data, 8);
    const int tracks = read16(data, 10);
    const int division = read16(data, 12);
    if (format != 0 && format != 1) {
        song.error = MidiError::UnsupportedFormat;
        return song;
    }
    if (division & 0x8000) {
        song.error = MidiError::Smpte;
        return song;
    }
    if (division == 0 || tracks <= 0) {
        song.error = MidiError::BadTrack;
        return song;
    }

    int pos = 8 + int(headerLength);
    QVector<TempoPoint> tempos{{0, 500000}};
    QVector<PendingNote> pending;
    QVector<PendingNote> pendingDrums;
    QVector<FingerMark> fingers;
    int program[16] = {};
    int lastTick = 0;
    for (int track = 0; track < tracks; ++track) {
        if (pos + 8 > data.size() || data.mid(pos, 4) != "MTrk") {
            song.error = MidiError::BadTrack;
            return song;
        }
        const int length = int(read32(data, pos + 4));
        pos += 8;
        if (length < 0 || pos + length > data.size()) {
            song.error = MidiError::Truncated;
            return song;
        }
        const int trackEnd = pos + length;
        QString trackName;
        if (!parseTrack(data, pos, trackEnd, tempos, pending, pendingDrums, program, track, trackName, fingers, lastTick)) {
            song.error = MidiError::BadTrack;
            return song;
        }
        song.trackNames.append(trackName);
        pos = trackEnd;
    }

    std::stable_sort(tempos.begin(), tempos.end(), [](const TempoPoint &a, const TempoPoint &b) {
        return a.tick < b.tick;
    });
    auto appendTimed = [&](const QVector<PendingNote> &source, QVector<MidiNote> &dest) {
        for (const PendingNote &note : source) {
            const double start = ticksToMs(note.startTick, division, tempos);
            double end = ticksToMs(std::max(note.endTick, note.startTick), division, tempos);
            if (end < start)
                end = start;
            double duration = end - start;
            if (duration < 1)
                duration = 100;
            dest.append({note.midi, start, duration, note.midi >= 60, note.channel, note.program, note.velocity, note.track, note.finger, note.finger > 0});
            song.durationMs = std::max(song.durationMs, start + duration);
        }
        std::stable_sort(dest.begin(), dest.end(), [](const MidiNote &a, const MidiNote &b) {
            if (a.startMs != b.startMs)
                return a.startMs < b.startMs;
            if (a.channel != b.channel)
                return a.channel < b.channel;
            return a.midi < b.midi;
        });
    };
    for (PendingNote &note : pending) {
        for (const FingerMark &mark : fingers) {
            if (mark.track == note.track && mark.tick == note.startTick) {
                note.finger = mark.finger;
                break;
            }
        }
    }
    appendTimed(pending, song.notes);
    appendTimed(pendingDrums, song.drumNotes);
    for (int ch = 0; ch < 16; ++ch)
        song.channelProgram[ch] = program[ch];
    assignHands(song, 60);
    applySongFingering(song);
    return song;
}

namespace {

int handFromName(const QString &name) {
    const QString lower = name.toLower();
    if (lower.contains(QLatin1String("right")) || lower.contains(QLatin1String("treble"))
        || lower.contains(QLatin1String("upper")) || lower.contains(QLatin1String("rh")))
        return 1;
    if (lower.contains(QLatin1String("left")) || lower.contains(QLatin1String("bass"))
        || lower.contains(QLatin1String("lower")) || lower.contains(QLatin1String("lh")))
        return 0;
    return -1;
}

double meanPitch(const QVector<MidiNote> &notes, int track, int channel, bool byTrack) {
    double sum = 0;
    int count = 0;
    for (const MidiNote &note : notes) {
        if (byTrack ? note.track != track : note.channel != channel)
            continue;
        sum += note.midi;
        ++count;
    }
    return count > 0 ? sum / count : -1;
}

} // namespace

void assignHands(MidiSong &song, int splitPoint) {
    splitPoint = qBound(21, splitPoint, 108);
    song.handsFromFile = false;
    QVector<int> tracks;
    QVector<int> channels;
    for (const MidiNote &note : song.notes) {
        if (!tracks.contains(note.track))
            tracks.append(note.track);
        if (!channels.contains(note.channel))
            channels.append(note.channel);
    }

    QHash<int, int> trackHand;
    bool named = false;
    for (int track : tracks) {
        if (track < 0 || track >= song.trackNames.size())
            continue;
        const int hand = handFromName(song.trackNames.at(track));
        if (hand >= 0) {
            trackHand.insert(track, hand);
            named = true;
        }
    }
    if (named && trackHand.size() >= 1) {
        bool haveLeft = false;
        bool haveRight = false;
        for (int hand : trackHand) {
            haveLeft = haveLeft || hand == 0;
            haveRight = haveRight || hand == 1;
        }
        if (haveLeft && haveRight) {
            for (MidiNote &note : song.notes) {
                if (trackHand.contains(note.track))
                    note.rightHand = trackHand.value(note.track) == 1;
                else
                    note.rightHand = note.midi >= splitPoint;
            }
            song.handsFromFile = true;
            return;
        }
    }

    auto assignByMean = [&](bool byTrack, const QVector<int> &ids) {
        if (ids.size() != 2)
            return false;
        const double a = meanPitch(song.notes, ids.at(0), ids.at(0), byTrack);
        const double b = meanPitch(song.notes, ids.at(1), ids.at(1), byTrack);
        if (a < 0 || b < 0 || qAbs(a - b) < 3.0)
            return false;
        const int rightId = a > b ? ids.at(0) : ids.at(1);
        for (MidiNote &note : song.notes)
            note.rightHand = (byTrack ? note.track : note.channel) == rightId;
        song.handsFromFile = true;
        return true;
    };
    if (assignByMean(true, tracks) || assignByMean(false, channels))
        return;

    for (MidiNote &note : song.notes)
        note.rightHand = note.midi >= splitPoint;
}

int pianoChannelOf(const MidiSong &song) {
    int counts[16] = {};
    int pianoCounts[16] = {};
    int programs[16];
    for (int ch = 0; ch < 16; ++ch)
        programs[ch] = song.channelProgram[ch];
    for (const MidiNote &note : song.notes) {
        if (note.channel < 0 || note.channel > 15)
            continue;
        ++counts[note.channel];
        programs[note.channel] = note.program;
        if (gmProgramIsPianoFamily(note.program))
            ++pianoCounts[note.channel];
    }
    int bestPiano = -1;
    int bestPianoCount = 0;
    int bestAny = -1;
    int bestAnyCount = 0;
    for (int ch = 0; ch < 16; ++ch) {
        if (pianoCounts[ch] > bestPianoCount) {
            bestPianoCount = pianoCounts[ch];
            bestPiano = ch;
        }
        if (counts[ch] > bestAnyCount) {
            bestAnyCount = counts[ch];
            bestAny = ch;
        }
    }
    if (bestPiano >= 0)
        return bestPiano;
    if (bestAny >= 0)
        return bestAny;
    return -1;
}

MidiSong notesOnChannel(const MidiSong &song, int channel) {
    if (channel < 0)
        return song;
    MidiSong out = song;
    out.notes.clear();
    out.durationMs = 0;
    for (const MidiNote &note : song.notes) {
        if (note.channel != channel)
            continue;
        out.notes.append(note);
        out.durationMs = std::max(out.durationMs, note.startMs + note.durationMs);
    }
    if (out.durationMs <= 0)
        out.durationMs = song.durationMs;
    return out;
}

MidiSong MidiFile::loadFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        MidiSong song;
        song.error = MidiError::Empty;
        song.title = QFileInfo(path).completeBaseName();
        return song;
    }
    const QString title = QFileInfo(path).completeBaseName();
    MidiSong song = parse(file.readAll(), title);
    if (song.title.isEmpty())
        song.title = title;
    return song;
}

QVector<MidiSong> MidiFile::builtInSongs() {
    return {odeToJoy(), furElise(), twinkle(), cMajorScale(), canon()};
}

namespace {

int comfortablePitch(int midi) {
    midi = std::clamp(midi, 0, 127);
    while (midi > 81)
        midi -= 12;
    while (midi < 57)
        midi += 12;
    return midi;
}

QVector<MidiNote> dedupedLongest(const QVector<MidiNote> &cluster) {
    QVector<MidiNote> unique;
    for (const MidiNote &note : cluster) {
        int found = -1;
        for (int i = 0; i < unique.size(); ++i) {
            if (unique.at(i).midi == note.midi) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            unique.append(note);
            continue;
        }
        MidiNote &kept = unique[found];
        if (note.durationMs > kept.durationMs || (note.durationMs == kept.durationMs && note.startMs < kept.startMs))
            kept = note;
    }
    return unique;
}

QVector<MidiNote> byPitch(QVector<MidiNote> notes) {
    std::stable_sort(notes.begin(), notes.end(), [](const MidiNote &a, const MidiNote &b) {
        if (a.midi != b.midi)
            return a.midi < b.midi;
        return a.startMs < b.startMs;
    });
    return notes;
}

// lowest, and when more than two survive, the middle pitch and the highest.
QVector<MidiNote> keepExtremes(const QVector<MidiNote> &notes, int limit) {
    if (notes.isEmpty() || limit <= 0)
        return {};
    const QVector<MidiNote> sorted = byPitch(notes);
    if (sorted.size() <= limit) {
        if (limit == 1)
            return {sorted.last()};
        return sorted;
    }
    if (limit == 1)
        return {sorted.last()};
    if (limit == 2)
        return {sorted.first(), sorted.last()};
    return {sorted.first(), sorted.at(sorted.size() / 2), sorted.last()};
}

double attackOf(const QVector<MidiNote> &notes) {
    double attack = notes.first().startMs;
    for (const MidiNote &note : notes)
        attack = std::min(attack, note.startMs);
    return attack;
}

bool farEnough(double attack, double previous, double minimum) {
    return previous < 0 || attack - previous >= minimum - 1e-4;
}

} // namespace

MidiSong arrangeForDifficulty(const MidiSong &raw, Difficulty difficulty) {
    if (difficulty == Difficulty::Expert)
        return raw;

    const double window = difficulty == Difficulty::Beginner ? 90.0 : difficulty == Difficulty::Intermediate ? 70.0 : 50.0;
    const double rightGap = difficulty == Difficulty::Beginner ? 220.0 : difficulty == Difficulty::Intermediate ? 110.0 : 60.0;
    const double leftGap = difficulty == Difficulty::Intermediate ? 400.0 : 140.0;
    const bool beginner = difficulty == Difficulty::Beginner;
    const bool intermediate = difficulty == Difficulty::Intermediate;

    QVector<MidiNote> ordered = raw.notes;
    std::stable_sort(ordered.begin(), ordered.end(), [](const MidiNote &a, const MidiNote &b) {
        if (a.startMs != b.startMs)
            return a.startMs < b.startMs;
        return a.midi < b.midi;
    });

    QVector<QVector<MidiNote>> clusters;
    for (const MidiNote &note : ordered) {
        if (clusters.isEmpty() || note.startMs - clusters.last().first().startMs > window + 1e-4)
            clusters.append(QVector<MidiNote>());
        clusters.last().append(note);
    }

    MidiSong song;
    song.title = raw.title;
    song.error = raw.error;
    song.durationMs = raw.durationMs;
    double lastRight = -1;
    double lastLeft = -1;

    for (const QVector<MidiNote> &cluster : clusters) {
        const QVector<MidiNote> notes = dedupedLongest(cluster);
        QVector<MidiNote> right;
        QVector<MidiNote> left;
        if (beginner) {
            right = keepExtremes(notes, 1);
            if (!right.isEmpty()) {
                right[0].midi = comfortablePitch(right[0].midi);
                right[0].rightHand = true;
            }
        } else if (intermediate) {
            right = keepExtremes(notes, 1);
            if (!right.isEmpty())
                right[0].rightHand = true;
            const int melody = right.isEmpty() ? -1 : right.first().midi;
            QVector<MidiNote> roots;
            for (const MidiNote &note : notes) {
                if (note.midi < 60 && note.midi != melody)
                    roots.append(note);
            }
            if (!roots.isEmpty()) {
                left = {byPitch(roots).first()};
                left[0].rightHand = false;
                if (left[0].durationMs < 350)
                    left[0].durationMs = 350;
            }
        } else {
            QVector<MidiNote> rh;
            QVector<MidiNote> lh;
            for (const MidiNote &note : notes) {
                const bool right = raw.handsFromFile ? note.rightHand : note.midi >= 60;
                if (right)
                    rh.append(note);
                else
                    lh.append(note);
            }
            right = keepExtremes(rh, 3);
            left = keepExtremes(lh, 2);
            for (MidiNote &note : right)
                note.rightHand = true;
            for (MidiNote &note : left)
                note.rightHand = false;
        }

        if (!right.isEmpty() && farEnough(attackOf(right), lastRight, rightGap)) {
            lastRight = attackOf(right);
            song.notes += right;
        }
        if (!beginner && !left.isEmpty() && farEnough(attackOf(left), lastLeft, leftGap)) {
            lastLeft = attackOf(left);
            song.notes += left;
        }
    }

    std::stable_sort(song.notes.begin(), song.notes.end(), [](const MidiNote &a, const MidiNote &b) {
        if (a.startMs != b.startMs)
            return a.startMs < b.startMs;
        return a.midi < b.midi;
    });
    for (const MidiNote &note : song.notes)
        song.durationMs = std::max(song.durationMs, note.startMs + note.durationMs);
    return song;
}
