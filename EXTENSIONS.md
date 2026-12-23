# Extensions in this fork

Branch `extensions` collects additions on top of upstream `develop`.

## Audio track played in sync with the song

If an audio file with the same base name lies next to the MIDI file
(`song.mid` + `song.flac` / `.wav` / `.ogg` / `.opus` / `.mp3`), Piano Booster
plays it along with the song — e.g. the original recording, to play along with
it while the notes are shown.

- MIDI time 0 is audio time 0. The tempo map of the MIDI file defines where the
  beats are in the audio, so a MIDI file whose tempo follows the recording bar
  by bar stays aligned for the whole song.
- Play/pause, start bar, the speed control (pitch is preserved) and the latency
  fix apply to the audio as well. In Follow You mode the audio pauses while
  Piano Booster waits for you; Play Along works best.
- Playback uses [mpv](https://mpv.io) as a child process, controlled through its
  JSON IPC socket. Piano Booster's real playing rate is measured and the audio
  follows it; small drift is corrected by adjusting the speed slightly, large
  drift by a seek.

Environment variables:

| Variable | Meaning |
|---|---|
| `PB_MPV` | path to mpv (default: `mpv` from `PATH`) |
| `PB_MPV_ARGS` | extra mpv options, e.g. `--volume=70 --audio-device=pulse/my-sink` |
| `PB_AUDIO_DEBUG` | log the measured drift between audio and song |

Code: `src/AudioTrack.{h,cpp}`, hooks in `Conductor` and `Song`.

## Following an external MIDI clock

Piano Booster follows MIDI beat clock arriving at its MIDI input, so a drum
machine, groovebox or DAW (e.g. a Maschine+ or Bitwig) can run the song while
Piano Booster shows the notes — for recording on the other device while reading
the falling notes.

- **Start** (0xFA) plays from the start bar, **Continue** (0xFB) from where the
  song stopped, **Stop** (0xFC) stops. Without a clock for a second Piano Booster
  stops as well.
- While the clock runs the song advances by the clocks (24 per quarter note); the
  tempo of the MIDI file and the speed control do not apply. Between two clocks
  the notes move on at the measured clock rate, never past the next clock.
- Follow You and Rhythm Tapping behave like Play Along while the clock runs (an
  external clock cannot wait for the pianist). Use Play Along or Listen.
- Song Position Pointer is not supported: start the other device from its
  beginning. Bar 1 of the other device is the start bar set in Piano Booster.
- The audio track (above) follows the clock rate too.
- The clock must arrive on the MIDI input selected in Piano Booster (merge it
  with the keyboard in a MIDI router if both are needed).

Environment variable `PB_MIDI_CLOCK=0` turns this off.

Code: `CConductor::handleClockInput()` and `clockTicks()`, used in
`realTimeEngine()`; transport in `CSong::task()`.

