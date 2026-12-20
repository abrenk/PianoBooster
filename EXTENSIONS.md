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
