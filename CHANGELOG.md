# Changelog

All notable changes to Keyflow are listed here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses [Semantic Versioning](https://semver.org/).

## [0.2.2] - 2027-01-02

### Fixed

- Hand assignment now counts notes that are still sounding and keeps each hand within a playable span. A left-hand stretch such as F#2, C#3, F#3, and A#3 moves the outer note to the free hand. If the other hand cannot take it, or the file already named the hands, the chord is marked with a roll. One finger is not given two keys that are held at the same time.

### Added

- Hand span setting in Practice: Small, Medium, or Large (12, 14, or 16 semitones). The default is Medium. The choice is remembered between runs.

## [0.2.1] - 2027-01-02

### Fixed

- Playback volume now changes the Casio demo and band backing. Pipe Organ and other tones that ignore velocity were stuck at one level because the slider only scaled note velocity, and non-band demo notes stayed on MIDI channel 1 at CC7 127. Backing now plays on a separate channel, and the slider sends CC7 and CC11 on that channel, including while the song is playing and after a tone change. Channel 1 and the Casio's local keyboard stay at full volume. Stop and quit restore full volume.

### Changed

- In Practice, the Hints switch sits at the right end of the score row.
- The Playback slider is about three times longer, with a larger handle that is easier to grab from the piano bench.

## [0.2.0] - 2026-12-31

### Added

- Casio CDP-S150 tone selection. The Tone control, the `I` key, and `--tone` send Bank Select MSB 0, Bank Select LSB 0, and Program Change so the piano changes sound. See [#1](https://github.com/Rexion-ehf/keyflow/pull/1).
- Band mode (`B`, the Band button, or `--band`) keeps each song part on its own MIDI channel and maps General MIDI programs to the closest of the Casio's 10 tones. Drums stay off the Casio unless `--drums-pc` or the MIDI-page switch sends them to the PC synth. The MIDI page can override each part's tone. See [#1](https://github.com/Rexion-ehf/keyflow/pull/1).
- Playback volume slider for demo and band accompaniment, default 65%, with `-` / `=` and `--volume`. Live playing stays at full level. See [#1](https://github.com/Rexion-ehf/keyflow/pull/1).
- Demo Hands: Both, Left only, or Right only (`M`, or `--hands`). The hand you play stays on the highway and still uses Wait Mode and scoring. See [#1](https://github.com/Rexion-ehf/keyflow/pull/1).
- Train staff notes turn green and glow while the correct key is held. A wrong key turns the staff red. See [#1](https://github.com/Rexion-ehf/keyflow/pull/1).
- Finger-number hints (1 = thumb to 5 = pinky) on the staff, the on-screen keys, and falling notes, with a hand-placement label. Toggle them with Hints. See [#1](https://github.com/Rexion-ehf/keyflow/pull/1).
- Train Loop (`L` in Train, or `--train-loop`) repeats the current note, chord, scale, or interval. Set cycles a small group. The panel shows the repetition count and accuracy. See [#1](https://github.com/Rexion-ehf/keyflow/pull/1).
- Repeat song, next to Play, repeats the current song when it ends, including during a playlist. See [#3](https://github.com/Rexion-ehf/keyflow/pull/3).
- A-B section loop: Set A and Set B mark the current position, the bar under the controls shows the region, and Clear A-B removes it. A repeat count is shown while a loop is on. See [#3](https://github.com/Rexion-ehf/keyflow/pull/3).
- `--version` prints the application version.

### Changed

- The header view buttons are Practice, Train, and MIDI. Play / Pause is the transport control. See [#2](https://github.com/Rexion-ehf/keyflow/pull/2).
- Loop playlist stays the playlist control and is labeled separately from Repeat song. Repeat song takes precedence over advancing the playlist. See [#3](https://github.com/Rexion-ehf/keyflow/pull/3).
- Practice puts the score, Hints switch, and pedals on their own row so Play, Repeat song, and the A-B buttons stay visible.
- When playback stops or Keyflow quits, every channel gets All Notes Off and Program Change 0, then channel 1 returns to the selected practice tone. See [#1](https://github.com/Rexion-ehf/keyflow/pull/1).

### Fixed

- Play after a song has finished starts it again from the beginning, and turning Demo on starts playback if the song is stopped. See [#2](https://github.com/Rexion-ehf/keyflow/pull/2).

## [0.1.0] - 2026-12-22

Initial public version: falling-note practice, Wait Mode, Train drills, USB-MIDI, playlists, and the built-in PC synth.
