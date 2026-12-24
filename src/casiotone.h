#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// Casio CDP-S150 built-in tones. Program Change and Bank Select MSB values
// come from the CDP-S150 User's Guide, Tone List (page EN-27):
//   https://support.casio.com/global/en/emi/manual/CDP-S150/
// Bank Select LSB is 0. The MIDI Implementation says the LSB is sent as 00H
// and ignored on receive. A tone changes only after Bank Select plus Program
// Change (CDP-S100/CDP-S150/EP-S120 MIDI Implementation, sections 8.1 and 9).
struct CasioTone {
    int index = 0;
    const char *id = "";
    const char *name = "";
    int program = 0;
    int bankMsb = 0;
};

constexpr int kCasioToneCount = 10;
constexpr int kCasioBankLsb = 0;
constexpr int kCasioDrumChannel = 9; // General MIDI channel 10, 0-based.

const CasioTone *casioTones();
const CasioTone &casioToneAt(int index);
int casioToneIndexById(const QString &id);
QStringList casioToneIds();
QStringList casioToneNames();

// Closest CDP-S150 tone for a General MIDI program (0..127). The mapping is a
// table in casiotone.cpp so a wrong row is easy to correct.
int casioToneForGmProgram(int gmProgram);

// Piano-family GM programs (0..7) and the harpsichord/clavinet neighbours.
bool gmProgramIsPianoFamily(int gmProgram);
