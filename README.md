<p align="center">
  <img src="assets/keyflow-logo.svg" alt="Keyflow" width="240">
</p>

# Keyflow

![Keyflow practicing Ode to Joy, waiting for C3 and E4](screenshots/keyflow.png)

Keyflow is a piano practice app for the Casio CDP-S150 and any class-compliant USB-MIDI keyboard. Notes fall toward the keys. Wait Mode holds the song at the hit line until you play the notes that are due, and grades each one Perfect, Good, Early, Late, Miss, or Wrong Note. Four drills cover note sight-reading, chords, scales, and intervals. The on-screen keyboard and the PC keys do the same job as the Casio when no keyboard is plugged in.

Five songs are built in. Keyflow also loads `.mid` and `.midi` files from `~/.local/share/keyflow/midi` and `~/Music/midi` when those folders exist. Set `KEYFLOW_MIDI_DIR` to scan one folder, or `none` to skip them. A `manifest.json` in the folder supplies the title and group; anything else in the folder is added from its file name. Press `/` to search the library. Open any other `.mid` file from the header to practice it.

Import Audio transcribes MP3, WAV, FLAC, OGG, M4A, or Opus through `audio2midi` and adds the result to the library. Hum / Sing (`H`) records from the microphone or desktop audio with `pw-record`, then transcribes humming or singing into MIDI with a detected key, tempo, and recommended chords.

Demo Listen plays the song for you, including through a connected keyboard, and lets you jam along without Wait Mode or scoring.

The Output control plays through the PC speakers, the MIDI keyboard, both, or Auto, which follows whether a keyboard is plugged in. Press `O` to cycle.

## Shortcuts

| Key | Action |
| --- | --- |
| / | Search songs |
| Space | Play or pause |
| R | Restart the song |
| W | Toggle Wait Mode |
| D | Toggle Demo Listen |
| 1 2 3 | Play, Train, and MIDI views |
| N | Next drill |
| T | Send a test chord |
| C | Toggle PC piano keys |
| O | Cycle audio output |
| H | Hum or sing to MIDI |
| ? | Show or hide the shortcuts |
| Q | Quit |
| A S D F G H J K L ; | White keys from C4, when PC keys are on |
| W E T Y U O P | Black keys, when PC keys are on |

While PC keys are on, W, D, T, H, and O are piano keys. Wait Mode, Demo, the test chord, Hum / Sing, and audio output stay on the buttons. Press `?` in the app for the same list.
