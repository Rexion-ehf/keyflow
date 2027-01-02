<p align="center">
  <img src="assets/keyflow-logo.svg" alt="Keyflow" width="240">
</p>

# Keyflow

![Practice with Play, Repeat song, and an A-B loop on the timeline](screenshots/keyflow.png)

![Train chord with held notes in green and finger-number hints](screenshots/train.png)

![MIDI page with the Casio tone control and band mode](screenshots/midi.png)

Current version: 0.2.2. See [CHANGELOG.md](CHANGELOG.md). `keyflow --version` prints the same number.

Keyflow is a piano practice app for the Casio CDP-S150 and any class-compliant USB-MIDI keyboard. Notes fall toward the keys. Wait Mode holds the song at the hit line until you play the notes that are due, and grades each one Perfect, Good, Early, Late, Miss, or Wrong Note. Four drills cover note sight-reading, chords, scales, and intervals. The on-screen keyboard and the PC keys do the same job as the Casio when no keyboard is plugged in.

Five songs are built in. Keyflow also loads `.mid` and `.midi` files from `~/.local/share/keyflow/midi` and `~/Music/midi` when those folders exist. Set `KEYFLOW_MIDI_DIR` to scan one folder, or `none` to skip them. A `manifest.json` in the folder supplies the title and group; anything else in the folder is added from its file name. Press `/` to search the library. Open any other `.mid` file from the header to practice it.

Import Audio transcribes MP3, WAV, FLAC, OGG, M4A, or Opus through `audio2midi` and adds the result to the library. Hum / Sing (`H`) records from the microphone or desktop audio with `pw-record`, then transcribes humming or singing into MIDI with a detected key, tempo, and recommended chords.

The Practice, Train, and MIDI buttons only change the view. The Play button, or Space, starts and pauses the song. Repeat song, next to Play, repeats the current song when it ends, including during a playlist. Loop playlist still repeats the playlist and is a separate button. Set A and Set B mark a section at the current position; the bar under the controls shows that region, and Clear A-B removes it. Play after a song has finished starts it again from the beginning. Demo Listen plays the song for you, including through a connected keyboard. Turning Demo on starts playback if the song is stopped. With Hands set to Both, jam along without Wait Mode or scoring. Left only or Right only (`M`, or `--hands left`) plays that hand and leaves the other hand as guide notes, with Wait Mode, scoring, and difficulty still applied to the hand you play. Keyflow uses separate left/right tracks or channels when the file has them (as piano-midi.de files usually do) and otherwise splits at middle C. The Split slider moves that point when the file has one piano track. Hand span, Small / Medium / Large, limits each hand to 12, 14, or 16 semitones, counting notes that are still held. The default is Medium, about a ninth. If one hand would have to stretch farther, the outer note moves to the other hand when that hand is free. If it cannot, or the file already named the hands, the notes show a roll mark (~). The setting is remembered between runs.

The Playback slider sets how loud demo and band accompaniment are. The default is 65%. The Casio CDP-S150 receives CC7 volume and CC11 expression, and organ tones barely follow note velocity, so the slider sends both controllers on the backing channels and also scales demo velocity. Demo notes leave MIDI channel 1, which stays at full volume for PC keys and the test chord. The Casio's own keyboard tone is a separate local part and is not turned down. Moving the slider during playback updates the Casio immediately. Stopping or quitting restores full volume. `-` and `=` nudge the slider. The value is remembered between runs. `--volume 50` sets it at launch.

The Output control plays through the PC speakers, the MIDI keyboard, both, or Auto, which follows whether a keyboard is plugged in. Press `O` to cycle.

The Tone control picks the Casio CDP-S150 sound. Keyflow sends Bank Select MSB 0, Bank Select LSB 0, then Program Change on MIDI channel 1. Press `I` to cycle tones, or start with `--tone organ`. When playback stops or Keyflow quits, every channel gets All Notes Off and Program Change 0 (Grand Piano Standard), then channel 1 is set back to the tone you picked so live playing still matches the Tone control.

Band mode (`B`, the Band button, or `--band`) keeps each song part on its own MIDI channel and maps the file's General MIDI program to the closest of the Casio's 10 tones. The falling-note view stays on the piano part. Drums stay off the Casio. `--drums-pc` (or the MIDI-page switch) plays the drum channel on the PC synth, which still has one piano voice. The MIDI page can override the tone of each part.

Casio tone numbers below are from the CDP-S150 User's Guide Tone List (EN-27) and the CDP-S100/CDP-S150/EP-S120 MIDI Implementation (Bank Select 8.1, Program Change 9):

| Tone | Program Change | Bank Select MSB |
| --- | --- | --- |
| Grand Piano Standard | 0 | 0 |
| Grand Piano Mellow | 1 | 0 |
| Grand Piano Bright | 2 | 0 |
| Elec. Piano 1 | 3 | 0 |
| Elec. Piano 2 | 4 | 0 |
| Elec. Piano 3 | 5 | 0 |
| Harpsichord | 6 | 0 |
| Strings | 7 | 0 |
| Pipe Organ | 8 | 0 |
| Jazz Organ | 9 | 0 |

`--tone` names: `grand` (or `piano`), `mellow`, `bright`, `epiano`, `epiano2`, `epiano3`, `harpsichord`, `strings`, `organ` (Pipe Organ), `jazz-organ`.

General MIDI programs map to those tones in `src/casiotone.cpp` (`kGmToCasio`). Pianos stay pianos, organs go to Pipe or Jazz Organ, bass to Pipe Organ, strings and pads to Strings, guitars to Elec. Piano or Harpsichord. Edit that table if a mapping sounds wrong.

The built-in PC synth still has one piano voice. Band-mode accompaniment on the speakers is that same piano sound. Only the Casio receives the per-part tones.

In Train, Loop (`L` while the Train view is open) repeats the same note, chord, scale, or interval instead of waiting for Next. A looped scale runs up and back down. Set, with Loop on, cycles a handful of items of the current exercise. The Train panel shows the repetition count and accuracy for the current loop. Staff colours and fingering hints stay on during the loop.

In Train, each staff note turns green and glows while that correct key is held, and a chord note stays green after it has been accepted. A wrong key turns the staff red. The Hints switch also shows piano fingering: 1 is the thumb and 5 is the pinky, with L or R for the hand, on the staff and on the on-screen keys, plus where the thumb goes. Train chords use RH 1-3-5 (LH 5-3-1), and the four train scales use the usual thumb-under fingerings. Song practice uses a finger written in a MIDI lyric or text event when the file has one (`1`–`5`, or `R3` / `L2`). Otherwise Keyflow guesses a fingering from the hand and the previous note. That guess is a practice aid, not an edition: it does not know the printed fingering, and busy chords or leaps can be wrong.

```
keyflow --help
keyflow --version
keyflow --tone organ
keyflow --band --demo song.mid
keyflow --playlist Christmas --demo --band
keyflow --demo --hands left --volume 50 song.mid
keyflow --train-loop
```

## Shortcuts

| Key | Action |
| --- | --- |
| / | Search songs |
| Space | Play or pause |
| R | Restart the song |
| W | Toggle Wait Mode |
| D | Toggle Demo Listen |
| 1 2 3 | Practice, Train, and MIDI views |
| N | Next drill |
| T | Send a test chord |
| C | Toggle PC piano keys |
| O | Cycle audio output |
| I | Cycle Casio tone |
| B | Toggle band mode |
| M | Cycle demo hands |
| - = | Playback volume down or up |
| L | Toggle playlist loop, or train loop in Train |
| — | Repeat song, Set A, Set B, and Clear A-B are Practice buttons |
| H | Hum or sing to MIDI |
| ? | Show or hide the shortcuts |
| Q | Quit |
| A S D F G H J K L ; | White keys from C4, when PC keys are on |
| W E T Y U O P | Black keys, when PC keys are on |

While PC keys are on, W, D, T, H, and O are piano keys. Wait Mode, Demo, the test chord, Hum / Sing, and audio output stay on the buttons. Repeat song and the A-B buttons sit next to Play. Press `?` in the app for the same list.
