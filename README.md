# Adagio

Adagio is a Windows desktop app that helps musicians and music enthusiasts transcribe, or better understand, a piece of music. It slows a track down to as little as 20% of its speed without changing its pitch, and shows the spectrum, notes, key and chords as it plays. The analysis won't always be right, so treat it as a guide for your ears rather than a finished transcription.

It is the spiritual successor to [MusicAnalyser](https://github.com/Seank23/MusicAnalyser), [rebuilt from scratch](#improvements-over-musicanalyser). [CHANGELOG.md](CHANGELOG.md) lists what's new in each version.

<img width="2377" height="1332" alt="Adagio playing a track, with the timeline, spectrum, note activity keyboard and analysis sidebar" src="https://github.com/user-attachments/assets/ddb111f9-f2f3-494f-b2fb-788b0b017e0d" />

## Install

Download `Adagio Setup <version>.exe` from the [releases page](https://github.com/Seank23/Adagio-Electron/releases) and run it. It installs for the current user and needs no administrator rights. The installer isn't code-signed, so SmartScreen will warn you: choose **More info**, then **Run anyway**.

You need Windows 10 or 11 (x64), a CPU with AVX2 (Intel since 2013, AMD since 2015) and an audio output device.

## Using Adagio

Open a WAV, MP3 or FLAC file with **Open…** or Ctrl+O, or drop one on the window.

- **Playback**: any speed from 20% to 100% at the original pitch, with volume and repeat.
- **Timeline**: click the waveform to seek. On the overview, drag up or down to zoom and sideways to pan. **Follow** keeps the playhead in view. **Time / Bars** switches the ruler to bar numbers once the beats are found.
- **Beats**: the bar and beat at the playhead, the tempo around it and the meter, found a few seconds after a track opens. The meter is chosen between 3 and 4 beats a bar. If the beats are wrong, click the meter to set 2 to 7 beats a bar, halve or double the tempo, or narrow the tempo range. Corrections last until the track is closed.
- **Spectrum**: the live spectrum on a log frequency axis, in decibels or linear, with the detected notes marked and the likeliest chord in the corner.
- **Note activity**: a piano keyboard lined up under the spectrum, lit by the notes heard in the last moment.
- **Key**: the detected key and how strongly each pitch class has sounded, weighted towards the last 50 seconds. With either Constant-Q pipeline it also names modes (Dorian, Phrygian, Lydian and Mixolydian) once it has heard 30 seconds.
- **Chords**: the likeliest chords with their probabilities.
- **Tuning**: for a recording that isn't at A4 = 440 Hz, drag the A4 readout or use − and + to set it from 415 to 466 Hz (hold Shift for finer steps, double-click for 440). The figure beside it is the average tuning error of the notes heard, in cents. Every track opens at 440.
- **Step and reset**: while paused or stopped, step through the analysis one frame at a time. Reset clears the key and chords to start afresh.

| Key | Action |
|---|---|
| Space | Play or pause |
| ← / → | Seek 5 seconds |
| `.` | Step one analysis frame, while paused or stopped |
| Ctrl+O | Open a file |
| Ctrl+, | Preferences |

### Analysis pipelines

A pipeline is the chain of stages that turns audio into notes, key and chords. Choose one in the sidebar's **Settings** tab:

| Pipeline | How it works | Frame size |
|---|---|---|
| **Neural Constant-Q** (default) | A constant-Q transform, whose bins are equally spaced in pitch, and a small neural network that tells real notes from the harmonics of lower ones. | 8192 |
| **Constant-Q** | The same transform, with a fixed rule for harmonics instead of the network. | 8192 |
| **Harmonic Product Spectrum** | Multiplies downsampled copies of an FFT so that fundamentals stand out. The original approach, from MusicAnalyser. | 4096 |

- **Set the frame size to match**, in Preferences, when you switch to or from Harmonic Product Spectrum. It applies to every pipeline. At the default 8 kHz sample rate, the Constant-Q pipelines miss notes below about 100 Hz with a 4096 frame, including most of the bass line.
- **Neural Constant-Q prepares each track in the background** for a few seconds after it opens. You can play straight away, but harmonics aren't suppressed in any part it hasn't reached yet. The network runs on your own machine.
- **If the key looks wrong**, try Constant-Q. The neural pipeline is better at picking out notes, but less reliable on the key of some recordings.

### Tuning a pipeline

Under the pipeline, the Settings tab lists each stage in the order it runs, with all of its settings. Changes apply immediately, even while paused.

A dot marks a stage you've changed. ↺ resets one setting, and **Reset all** resets the whole pipeline, A4 included. Adagio saves each pipeline's settings between sessions, except A4, which belongs to the track.

### Preferences

Preferences (Ctrl+,) apply to the whole app:

- **Theme**: System, Light or Dark.
- **Sample rate** (4, 8 or 16 kHz): higher reaches higher notes.
- **Hop size** (32 to 256 samples): smaller follows fast notes better.
- **Frame size** (2048, 4096 or 8192 samples): longer separates low notes better, but reacts more slowly.
- **Spectrum smoothing** (1 to 10 frames): steadies the displayed spectrum only, not the notes.

A higher sample rate, a smaller hop and a longer frame all use more CPU.

Adagio keeps its files in `%APPDATA%\Adagio`: `preferences.json`, and `pipelines.json` for the pipeline settings.

## How it works

Adagio is two programs: an Electron and React app (`app/`) for the window, and a C++20 engine (`engine/`) that decodes, plays, time-stretches and analyses the audio. They talk over a local, authenticated WebSocket, described in `protocol/protocol.json`.

The engine analyses its own copy of the track, mixed to mono and resampled. Each frame passes through these stages:

1. **Spectrum**: a constant-Q transform or an FFT.
2. **Harmonics**: the neural suppressor, the rule-based suppressor, or a spectrum filter and harmonic product spectrum.
3. **Peak Extractor**: picks the peaks that stand out from the spectrum around them.
4. **Presence Filter**: steadies the notes from frame to frame.
5. **Note Detector**: names the notes against the A4 reference.
6. **Key Detector**: finds the key from the notes and the roots of recent chords.
7. **Key Gate**: holds back notes outside the key until they remain detected after some time.
8. **Chord Predictor**: matches the recent notes against known chord shapes.

Analysis runs at a fixed rate, 62.5 frames a second by default, so slower playback samples the music more finely.

For more detail, see [CLAUDE.md](CLAUDE.md) for the architecture and [NEURAL-SUPPRESSOR.md](NEURAL-SUPPRESSOR.md) for the network, which was trained only on synthetic music.

## Improvements over MusicAnalyser

MusicAnalyser was a C# WinForms app that did the same job. Adagio keeps the idea and rebuilds everything around it:

- **A native engine in its own process**, so a slow analysis frame no longer holds up the interface, or the other way round.
- **Steady analysis**, up to 500 frames a second, at a rate that doesn't depend on how fast the machine is.
- **Key and chords weighted by musical time**, so they don't change with the frame rate or playback speed.
- **New analysis**: the two Constant-Q pipelines, modes, and chords matched by shape. Every stage can be tuned live.
- **Adjustable resolution**: the sample rate, frame and hop can be changed mid-track, where the frame was fixed at 4096.
- **A spectrum laid out like a keyboard**, in place of a linear frequency axis.
- **A wider tuning range**: a semitone either side of 440 Hz, up from 50 cents.
- **FLAC support**, and RubberBand time-stretching in place of SoundTouch.
- **A proper installer**, a build that works from a clean checkout, and automated tests.

Some MusicAnalyser features are still to come: recording from an input device, the spectrogram viewer, reordering or adding stages, presets, the note highlight filter, pitch shifting and section looping.

## Build from source

You need Windows 10 or 11 (x64) and:

- **Visual Studio 2022 or later** with the *Desktop development with C++* workload
- **CMake 3.20 or later**
- **Git**
- **Node.js 22 or later**
- **PowerShell 7**, for the engine's socket tests

Run every command below from the repository root. Build the engine first; the first configure takes a few minutes while CMake downloads the C++ dependencies. Clone to a short path, since a long one can exceed Windows' 260-character limit.

```powershell
cmake -S engine -B engine/build
cmake --build engine/build --config Release

npm install --prefix app
npm install --prefix app/ui
```

### Run

```powershell
$env:ADAGIO_ENGINE_PATH = "$PWD\engine\build\Release\AdagioEngine.exe"
npm run dev --prefix app
```

This starts Vite on port 5173, then Electron, which starts the engine. If `ADAGIO_ENGINE_PATH` isn't set, start the engine yourself first, or the status bar will read "Disconnected".

### Package

```powershell
npm run build --prefix app
```

This rebuilds the engine and the UI, and puts the installer in `app/release/`. The version comes from `app/package.json`. Everything in `app/engine-bin/` is packaged, so keep anything but the engine out of it.

Pushing a version tag creates a GitHub release with that version's notes from `CHANGELOG.md`. The installer has to be attached by hand.

### Test

```powershell
ctest --test-dir engine/build -C Release   # engine unit tests
pwsh engine/tests/smoke.ps1                # a real engine, driven over its socket
pwsh engine/tests/stress.ps1               # load, play and clear on a long track
npm test --prefix app/ui                   # UI unit and component tests
npm run lint --prefix app/ui
npm run test:e2e --prefix app              # the real app and engine, driven by Playwright
```

The smoke test's playback cases need an audio output device. The end-to-end tests need a Release engine build and port 9001 free; see [app/e2e/README.md](app/e2e/README.md). CI runs the engine's unit and smoke tests and the UI lint on pull requests and pushes to `main`.

## Layout

```
app/electron/      Electron main process: window, engine launch, preferences
app/ui/src/        React front end
app/ui/test/       UI unit and component tests
app/e2e/           end-to-end tests
engine/src/
  Core/            application loop, transport state, WebSocket server, PCM feeder
  IO/              file loading, playback, waveform peaks
  Analysis/        the pipelines, with their stages in Stages/ and the network in Neural/
  Buffers/         the ring buffers between threads
engine/models/     the network's weights, built into the engine
engine/tests/      unit tests, smoke.ps1 and stress.ps1
protocol/          protocol.json, read by both sides
asset/             the logo and the app icon
.claude/skills/calibrate-pipeline/
                   scripts that score a pipeline against transcribed recordings
```

## Licence

Adagio is free software under the GNU General Public License, version 3 or (at your option) any later version: see [LICENSE](LICENSE). RubberBand and kfr, which the engine links, are also under the GPL.

The installer includes the licences of everything Adagio ships, in `THIRD-PARTY-NOTICES.txt`. The UI build adds the npm packages automatically, but `engine/THIRD-PARTY-NOTICES.txt` is kept by hand, so update it whenever an engine library changes.
