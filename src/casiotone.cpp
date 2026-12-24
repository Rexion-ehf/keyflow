#include "casiotone.h"

#include <QtGlobal>

namespace {

// CDP-S150 User's Guide EN-27. Do not guess these numbers.
const CasioTone kTones[kCasioToneCount] = {
    {0, "grand", "Grand Piano Standard", 0, 0},
    {1, "mellow", "Grand Piano Mellow", 1, 0},
    {2, "bright", "Grand Piano Bright", 2, 0},
    {3, "epiano", "Elec. Piano 1", 3, 0},
    {4, "epiano2", "Elec. Piano 2", 4, 0},
    {5, "epiano3", "Elec. Piano 3", 5, 0},
    {6, "harpsichord", "Harpsichord", 6, 0},
    {7, "strings", "Strings", 7, 0},
    {8, "organ", "Pipe Organ", 8, 0},
    {9, "jazz-organ", "Jazz Organ", 9, 0},
};

// General MIDI program -> CDP-S150 tone index. Edit this table if a mapping
// sounds wrong; the numbers on the right are Casio tone indexes, not GM.
const int kGmToCasio[128] = {
    // 0-7 pianos
    0, 2, 2, 2, 3, 4, 6, 6,
    // 8-15 chromatic percussion
    6, 6, 6, 3, 6, 6, 8, 6,
    // 16-23 organs
    9, 9, 9, 8, 8, 9, 9, 9,
    // 24-31 guitars
    6, 6, 3, 3, 3, 3, 3, 3,
    // 32-39 bass -> pipe organ (sustained low)
    8, 8, 8, 8, 8, 8, 8, 8,
    // 40-47 strings
    7, 7, 7, 7, 7, 6, 6, 8,
    // 48-55 ensemble
    7, 7, 7, 7, 7, 7, 7, 2,
    // 56-63 brass
    9, 9, 9, 9, 9, 9, 9, 9,
    // 64-71 reed
    9, 9, 9, 9, 9, 9, 9, 9,
    // 72-79 pipe
    8, 8, 8, 8, 8, 8, 8, 8,
    // 80-87 synth lead
    3, 4, 8, 8, 3, 7, 7, 8,
    // 88-95 synth pad
    7, 7, 7, 7, 7, 7, 7, 7,
    // 96-103 synth effects
    7, 7, 7, 7, 7, 7, 7, 7,
    // 104-111 ethnic
    6, 6, 6, 6, 6, 8, 7, 9,
    // 112-119 percussive
    6, 6, 6, 6, 6, 6, 6, 8,
    // 120-127 sound effects
    7, 7, 7, 7, 7, 7, 7, 7,
};

QString normalizedId(QString id) {
    id = id.trimmed().toLower();
    id.replace(QLatin1Char('_'), QLatin1Char('-'));
    id.replace(QLatin1Char(' '), QLatin1Char('-'));
    return id;
}

} // namespace

const CasioTone *casioTones() {
    return kTones;
}

const CasioTone &casioToneAt(int index) {
    if (index < 0 || index >= kCasioToneCount)
        return kTones[0];
    return kTones[index];
}

int casioToneIndexById(const QString &id) {
    const QString key = normalizedId(id);
    if (key.isEmpty())
        return -1;
    if (key == QLatin1String("piano") || key == QLatin1String("grand-piano")
        || key == QLatin1String("standard") || key == QLatin1String("grand-piano-standard"))
        return 0;
    if (key == QLatin1String("grand-piano-mellow") || key == QLatin1String("mellow-piano"))
        return 1;
    if (key == QLatin1String("grand-piano-bright") || key == QLatin1String("bright-piano"))
        return 2;
    if (key == QLatin1String("e-piano") || key == QLatin1String("electric")
        || key == QLatin1String("electric-piano") || key == QLatin1String("epiano1")
        || key == QLatin1String("e-piano-1"))
        return 3;
    if (key == QLatin1String("e-piano-2") || key == QLatin1String("electric-piano-2"))
        return 4;
    if (key == QLatin1String("e-piano-3") || key == QLatin1String("electric-piano-3"))
        return 5;
    if (key == QLatin1String("pipe") || key == QLatin1String("pipe-organ"))
        return 8;
    if (key == QLatin1String("jazz") || key == QLatin1String("jazzorgan"))
        return 9;
    for (int i = 0; i < kCasioToneCount; ++i) {
        if (key == QLatin1String(kTones[i].id))
            return i;
    }
    bool ok = false;
    const int number = key.toInt(&ok);
    if (ok && number >= 0 && number < kCasioToneCount)
        return number;
    return -1;
}

QStringList casioToneIds() {
    QStringList ids;
    for (int i = 0; i < kCasioToneCount; ++i)
        ids << QString::fromLatin1(kTones[i].id);
    return ids;
}

QStringList casioToneNames() {
    QStringList names;
    for (int i = 0; i < kCasioToneCount; ++i)
        names << QString::fromLatin1(kTones[i].name);
    return names;
}

int casioToneForGmProgram(int gmProgram) {
    gmProgram = qBound(0, gmProgram, 127);
    return kGmToCasio[gmProgram];
}

bool gmProgramIsPianoFamily(int gmProgram) {
    return gmProgram >= 0 && gmProgram <= 7;
}
