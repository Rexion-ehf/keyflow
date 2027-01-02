#include "fingering.h"

#include <QRegularExpression>
#include <algorithm>

int fingerFromText(const QString &text, bool *rightHand) {
    const QString trimmed = text.trimmed();
    static const QRegularExpression pattern(
        QStringLiteral("^(?:(RH|LH|R|L)\\s*)?([1-5])$"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = pattern.match(trimmed);
    if (!match.hasMatch())
        return 0;
    if (rightHand && !match.captured(1).isEmpty()) {
        const QString hand = match.captured(1).toUpper();
        *rightHand = hand.startsWith(QLatin1Char('R'));
    }
    return match.captured(2).toInt();
}

static FingerHint makeHint(int midi, int finger, bool rightHand, bool fromFile = false) {
    FingerHint hint;
    hint.midi = midi;
    hint.finger = finger;
    hint.rightHand = rightHand;
    hint.fromFile = fromFile;
    return hint;
}

QVector<FingerHint> chordFingering(const QVector<int> &pitches, bool rightHand) {
    QVector<int> sorted = pitches;
    std::sort(sorted.begin(), sorted.end());
    QVector<FingerHint> hints;
    const int n = sorted.size();
    for (int i = 0; i < n; ++i) {
        int finger = 1;
        if (rightHand) {
            // Close triads: 1-3-5. Four-note chords: 1-2-3-5.
            if (n <= 3)
                finger = i == 0 ? 1 : (i == n - 1 ? 5 : 3);
            else
                finger = i == 0 ? 1 : (i == n - 1 ? 5 : i + 1);
        } else {
            if (n <= 3)
                finger = i == 0 ? 5 : (i == n - 1 ? 1 : 3);
            else
                finger = i == 0 ? 5 : (i == n - 1 ? 1 : 5 - i);
        }
        hints.append(makeHint(sorted.at(i), finger, rightHand));
    }
    return hints;
}

QVector<FingerHint> scaleFingering(int scaleId, const QVector<int> &pitches) {
    // Train scales ascend one octave in the right hand.
    static const int cMajor[] = {1, 2, 3, 1, 2, 3, 4, 5};
    static const int gMajor[] = {1, 2, 3, 1, 2, 3, 4, 5};
    static const int aMinor[] = {1, 2, 3, 1, 2, 3, 4, 5};
    static const int blues[] = {1, 2, 3, 1, 2, 3, 5};
    const int *fingers = cMajor;
    int count = 8;
    if (scaleId == 1)
        fingers = gMajor;
    else if (scaleId == 2)
        fingers = aMinor;
    else if (scaleId == 3) {
        fingers = blues;
        count = 7;
    }
    QVector<FingerHint> hints;
    for (int i = 0; i < pitches.size(); ++i) {
        int finger = 0;
        if (i < count) {
            finger = fingers[i];
        } else if (count > 1) {
            // Descending return: mirror the ascending fingering, top note once.
            const int down = i - count;
            const int mirror = count - 2 - down;
            finger = mirror >= 0 ? fingers[mirror] : fingers[0];
        }
        hints.append(makeHint(pitches.at(i), finger, true));
    }
    return hints;
}

QVector<FingerHint> intervalFingering(const QVector<int> &pitches) {
    QVector<FingerHint> hints;
    if (pitches.isEmpty())
        return hints;
    hints.append(makeHint(pitches.first(), 1, pitches.first() >= 60));
    if (pitches.size() > 1) {
        const int span = qAbs(pitches.last() - pitches.first());
        int finger = 3;
        if (span >= 12)
            finger = 5;
        else if (span >= 7)
            finger = 5;
        else if (span >= 5)
            finger = 4;
        else if (span >= 3)
            finger = 3;
        else
            finger = 2;
        hints.append(makeHint(pitches.last(), finger, pitches.last() >= 60));
    }
    return hints;
}

FingerHint noteFingering(int midi, bool rightHand) {
    return makeHint(midi, rightHand ? 1 : 5, rightHand);
}

int handSpanSemitones(int handSpan) {
    if (handSpan <= 0)
        return 12;
    if (handSpan >= 2)
        return 16;
    return 14;
}

static bool soundingAt(const MidiNote &note, double timeMs) {
    return note.startMs <= timeMs + 0.01 && note.startMs + note.durationMs > timeMs + 0.01;
}

void repairHandSpans(MidiSong &song, int maxSpan) {
    maxSpan = qBound(12, maxSpan, 16);
    for (MidiNote &note : song.notes)
        note.roll = false;

    QVector<double> onsets;
    for (const MidiNote &note : song.notes) {
        bool seen = false;
        for (double onset : onsets) {
            if (qAbs(onset - note.startMs) <= 20.0) {
                seen = true;
                break;
            }
        }
        if (!seen)
            onsets.append(note.startMs);
    }
    std::sort(onsets.begin(), onsets.end());

    for (double onset : onsets) {
        for (int hand = 0; hand < 2; ++hand) {
            const bool right = hand == 1;
            auto spanOf = [&](bool whichRight) {
                int low = 128;
                int high = -1;
                for (const MidiNote &note : song.notes) {
                    if (note.rightHand != whichRight || !soundingAt(note, onset))
                        continue;
                    low = qMin(low, note.midi);
                    high = qMax(high, note.midi);
                }
                return high < 0 ? 0 : high - low;
            };
            auto otherBusy = [&]() {
                for (const MidiNote &note : song.notes) {
                    if (note.rightHand == right || !soundingAt(note, onset))
                        continue;
                    return true;
                }
                return false;
            };

            if (spanOf(right) <= maxSpan)
                continue;

            if (!song.handsFromFile && !otherBusy()) {
                // Move current-onset outer notes to the free hand until the
                // held shape fits. A note that started earlier stays put.
                bool moved = true;
                while (spanOf(right) > maxSpan && moved) {
                    moved = false;
                    int pick = -1;
                    for (int i = 0; i < song.notes.size(); ++i) {
                        const MidiNote &note = song.notes.at(i);
                        if (note.rightHand != right || !soundingAt(note, onset))
                            continue;
                        if (qAbs(note.startMs - onset) > 20.0)
                            continue;
                        if (pick < 0)
                            pick = i;
                        else if (right ? note.midi < song.notes.at(pick).midi
                                       : note.midi > song.notes.at(pick).midi)
                            pick = i;
                    }
                    if (pick < 0)
                        break;
                    song.notes[pick].rightHand = !right;
                    if (!song.notes[pick].fingerFromFile)
                        song.notes[pick].finger = 0;
                    moved = true;
                }
            }

            if (spanOf(right) > maxSpan) {
                for (MidiNote &note : song.notes) {
                    if (note.rightHand == right && soundingAt(note, onset)
                        && qAbs(note.startMs - onset) <= 20.0)
                        note.roll = true;
                }
            }
        }
    }
}

void applySongFingering(MidiSong &song) {
    struct Held {
        int midi = 0;
        int finger = 0;
        double endMs = 0;
    };
    struct HandState {
        int lastMidi = -1;
        int lastFinger = 0;
        QVector<Held> held;
    };
    HandState hands[2];
    // Walk in time order. File fingers stay when that finger is free.
    // A finger already holding another key is not reused.
    QVector<int> order;
    for (int i = 0; i < song.notes.size(); ++i)
        order.append(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        if (song.notes.at(a).startMs != song.notes.at(b).startMs)
            return song.notes.at(a).startMs < song.notes.at(b).startMs;
        return song.notes.at(a).midi < song.notes.at(b).midi;
    });

    auto releaseEnded = [](HandState &state, double timeMs) {
        for (int i = state.held.size() - 1; i >= 0; --i) {
            if (state.held.at(i).endMs <= timeMs + 0.01)
                state.held.removeAt(i);
        }
    };
    auto fingerBusy = [](const HandState &state, int finger, int midi) {
        for (const Held &held : state.held) {
            if (held.finger == finger && held.midi != midi)
                return true;
        }
        return false;
    };
    auto hold = [](HandState &state, const MidiNote &note) {
        state.held.append({note.midi, note.finger, note.startMs + note.durationMs});
        state.lastMidi = note.midi;
        state.lastFinger = note.finger;
    };
    auto freeFinger = [&](const HandState &state, bool right, int midi, int preferred) {
        if (preferred >= 1 && preferred <= 5 && !fingerBusy(state, preferred, midi))
            return preferred;
        int best = 0;
        int bestDist = 99;
        for (int finger = 1; finger <= 5; ++finger) {
            if (fingerBusy(state, finger, midi))
                continue;
            // Thumb stays off a distant key while the hand is already holding notes.
            if (finger == 1 && !state.held.isEmpty() && state.lastMidi >= 0
                && qAbs(midi - state.lastMidi) > 7)
                continue;
            const int dist = qAbs(finger - preferred);
            if (best == 0 || dist < bestDist) {
                best = finger;
                bestDist = dist;
            }
        }
        if (best == 0) {
            for (int finger = 1; finger <= 5; ++finger) {
                if (!fingerBusy(state, finger, midi))
                    return finger;
            }
            return qBound(1, preferred, 5);
        }
        Q_UNUSED(right);
        return best;
    };

    int i = 0;
    while (i < order.size()) {
        const double start = song.notes.at(order.at(i)).startMs;
        QVector<int> chord;
        while (i < order.size() && qAbs(song.notes.at(order.at(i)).startMs - start) <= 20.0) {
            chord.append(order.at(i));
            ++i;
        }
        for (int hand = 0; hand < 2; ++hand) {
            HandState &state = hands[hand];
            releaseEnded(state, start);
            QVector<int> group;
            for (int index : chord) {
                if (song.notes.at(index).rightHand == (hand == 1))
                    group.append(index);
            }
            if (group.isEmpty())
                continue;
            std::sort(group.begin(), group.end(), [&](int a, int b) {
                return song.notes.at(a).midi < song.notes.at(b).midi;
            });
            const bool right = hand == 1;
            const bool holding = !state.held.isEmpty();
            if (!holding && group.size() >= 2) {
                QVector<int> pitches;
                bool allFiled = true;
                for (int index : group) {
                    pitches.append(song.notes.at(index).midi);
                    if (song.notes.at(index).finger <= 0)
                        allFiled = false;
                }
                if (!allFiled) {
                    const QVector<FingerHint> shaped = chordFingering(pitches, right);
                    for (int g = 0; g < group.size(); ++g) {
                        MidiNote &note = song.notes[group.at(g)];
                        if (note.finger <= 0)
                            note.finger = shaped.at(g).finger;
                    }
                }
                for (int index : group)
                    hold(state, song.notes.at(index));
                continue;
            }
            for (int index : group) {
                MidiNote &note = song.notes[index];
                int preferred = note.finger;
                if (preferred <= 0) {
                    preferred = right ? 1 : 5;
                    if (state.lastMidi >= 0) {
                        const int delta = note.midi - state.lastMidi;
                        if (delta == 0)
                            preferred = state.lastFinger;
                        else if (right) {
                            preferred = state.lastFinger + (delta > 0 ? 1 : -1);
                            if (preferred > 5)
                                preferred = 1;
                            if (preferred < 1)
                                preferred = 3;
                        } else {
                            preferred = state.lastFinger + (delta > 0 ? -1 : 1);
                            if (preferred < 1)
                                preferred = 5;
                            if (preferred > 5)
                                preferred = 3;
                        }
                    }
                }
                if (note.fingerFromFile && note.finger > 0 && !fingerBusy(state, note.finger, note.midi))
                    preferred = note.finger;
                else
                    note.finger = freeFinger(state, right, note.midi, preferred);
                hold(state, note);
            }
        }
    }
}

QString fingerLabel(const FingerHint &hint) {
    if (hint.finger < 1)
        return {};
    return QString(hint.rightHand ? QLatin1String("R") : QLatin1String("L")) + QString::number(hint.finger);
}

QString handPlacementHint(const QVector<FingerHint> &hints) {
    if (hints.isEmpty())
        return {};
    const FingerHint *thumb = nullptr;
    for (const FingerHint &hint : hints) {
        if (hint.finger == 1) {
            thumb = &hint;
            break;
        }
    }
    if (!thumb)
        thumb = &hints.first();
    static const char *names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int midi = thumb->midi;
    const QString key = QString::fromLatin1(names[midi % 12]) + QString::number(midi / 12 - 1);
    return QStringLiteral("%1 thumb on %2")
        .arg(thumb->rightHand ? QStringLiteral("Right") : QStringLiteral("Left"), key);
}
