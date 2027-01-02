#pragma once

#include <QString>
#include <QVector>

#include "midifile.h"

struct FingerHint {
    int midi = 0;
    int finger = 0; // 1 thumb .. 5 pinky
    bool rightHand = true;
    bool fromFile = false;
};

// Lyric/text such as "3", "R2", "LH 5". Returns 0 when the text is not a finger.
int fingerFromText(const QString &text, bool *rightHand = nullptr);

QVector<FingerHint> chordFingering(const QVector<int> &pitches, bool rightHand);
QVector<FingerHint> scaleFingering(int scaleId, const QVector<int> &pitches);
QVector<FingerHint> intervalFingering(const QVector<int> &pitches);
FingerHint noteFingering(int midi, bool rightHand);

// Uses file fingers when present, otherwise a per-hand greedy fingering.
void applySongFingering(MidiSong &song);

// Semitone limit for small / medium / large: 12 / 14 / 16.
int handSpanSemitones(int handSpan);

// After hands are assigned, keep each hand inside maxSpan, counting notes
// that are still sounding. Notes move to the other hand only when the file
// did not already name the hands. Otherwise the chord is marked as a roll.
void repairHandSpans(MidiSong &song, int maxSpan);

QString fingerLabel(const FingerHint &hint);
QString handPlacementHint(const QVector<FingerHint> &hints);
