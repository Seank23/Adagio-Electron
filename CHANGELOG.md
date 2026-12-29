# Changelog

All notable changes to Adagio are recorded here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and Adagio uses [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added

- **Beats, bars, tempo and meter.** A few seconds after a track opens, the transport bar shows the bar and beat at the playhead, the tempo around it and the meter. The meter is chosen between 3 and 4 beats a bar. Clicking it corrects the beats for that track: 2 to 7 beats a bar, half or double tempo, or a tempo range. The timeline's ruler can count bars instead of time.

## [0.3.1]

### Added

- **Neural Constant-Q pipeline**: CQT → Neural Harmonic Suppressor → Peak Extractor → Presence Filter → Note Detector → Key Detector → Key Gate → Chord Predictor. It is Constant-Q, but a small neural network decides which peaks are another note's harmonics, where Constant-Q uses a fixed rule. The network has about 137,000 weights and is built into the engine. It was trained only on synthetic music, so no recording was used, including the calibration tracks. When a track opens, the network reads the whole track once in the background. Every 32 ms, from 55 Hz to 4 kHz, it estimates how much of each pitch is a note of its own and how much is a harmonic. It looks 128 ms ahead and at the track's level over 3 s either side, so it runs ahead of playback rather than frame by frame. This takes a few seconds and uses up to four cores (half the machine's). Playback starts at once. A frame played before the map reaches it is analysed without suppression, and a paused or stepped frame waits for its part of the map. If the map can't be built, the spectrum passes through unchanged. It is built on load and on switching to the pipeline, and is independent of the analysis preferences.
  - **Neural Harmonic Suppressor**, its new stage, looks for a peak that sits on a harmonic of a lower peak. By default it checks the 2nd to 8th harmonics, octaves included (**Number of Harmonics**, **Suppress Octaves**). The lower peak must be **Root Threshold** (3 dB) over the spectrum's median and within **Match Tolerance** (50 ¢) of the right pitch. The stage lowers such a peak toward its valleys by how little of it the network's map calls a note: it is removed below **Remove Below** (0.05), kept whole above **Keep Above** (0.3), and lowered in proportion between them. **Suppression Strength** (1) scales the effect, and 0 turns it off. The CQT Harmonic Suppressor decides from the lower note's level alone, so a chord's 3rd, which is also its root's 5th harmonic, could be removed with the harmonics. The network judges each peak from the spectrum around it in pitch and time.
  - Its other stages take the values that a calibration on four recordings found best for Constant-Q, except **Max Frequency**, which stays at 2 kHz. The values are **Min Prominence** 0.7, **Max Depth Under Neighbour** 15 dB, **Presence Window** 0.3 s, **Octave Hold** 0.5 s, **Adjacent Keys** 0, and a 0.7 s chord window with **Note Cost** 0.06 and **Bass Bonus** 1.5 below 200 Hz. Constant-Q's defaults are unchanged.
  - The four recordings were the two calibration recordings, *Cariño*, and Carole King's *It's Too Late*. Scores are on the calibration metric as revised on 10 December. It scores notes as an F1, so extra notes no longer pay, and its scores are lower than, and not comparable with, those elsewhere in this file. With its defaults, the pipeline scores 0.756, against 0.737 with the suppressor off and 0.725 for Constant-Q's defaults. Lowering Max Frequency to 1 kHz would gain only 0.002 on these four recordings, whose melodies all stop below 1 kHz, so it stays at 2 kHz for music that goes higher. Against Constant-Q's best calibrated values (0.753, at 1 kHz), most of the gain is real notes kept: on the ballad, the melody scored 0.79 against Constant-Q's 0.69. In offline tests, at the same number of real notes found, it reported fewer false notes than the rule on all four recordings, raising precision by about 0.03. On *It's Too Late*, which was transcribed after the network was fixed, false notes fell from 1.5 to 1.0 a frame. The key is detected less reliably: 0.754 on average against 0.821 with the suppressor off, almost all of it on the synth-pop track and *Cariño*. Where a recording's scale is nearly tied with its neighbour's, the harmonics the network removes had been tipping Scale Match toward the sharper scale, and on some recordings that was the right one.

- **Chord roots in the key.** The Key Detector now also counts the roots of the chords the Chord Predictor names, over the same window as the notes, and uses them to choose between the key it found and that key's relative: C major or A minor, A major or F♯ minor. **Chord Root Weight** (1 by default, 0 for the notes alone) sets how much they count, with either algorithm. On the two calibration recordings, with Scale Match, the key scored higher on both: from 0.90 to 0.91 on the ballad, and from 0.85 to 0.97 on the synth-pop track, which had wavered between A major and F♯ minor. The notes and chords are unchanged, since a key and its relative share their notes. Krumhansl gains little, because its mistakes on those recordings are other keys, not the relative. Scale Match stays the default in both built-in pipelines.

- **Modes.** In the Constant-Q pipeline the Key Detector now names modes: Dorian, Phrygian, Lydian and Mixolydian. Once 30 s of a track have been heard (**Mode Warm-Up**), another note of the detected scale can take over as the tonic when it is clearly the centre of the notes (**Tonic Margin**), and its mode is named only when the note that sets that mode apart is clearly heard (**Mode Note Ratio**). The Key panel shows the mode after the key, as in "C Minor / G Phrygian", and highlights the mode's tonic among the pitch classes; the scale and the notes the Key Gate passes are unchanged. After the scale changes, as at a key change, the key waits **Scale Change Hold** (15 s) before looking for another tonic. **Detect Modes** turns it off; it is off in Harmonic Product Spectrum. On *Cariño* by The Marías, in G Phrygian, the tonic was found on 68% of the track after the first 30 s, against 28% before, at a small cost on the two major-key calibration recordings.

### Changed

- **Neural Constant-Q is the default pipeline**, in place of Constant-Q, so a first launch starts on it. If you have already switched pipelines or changed a setting, your `pipelines.json` keeps the pipeline you were using. Otherwise you move to the new one. Constant-Q and Harmonic Product Spectrum are still available, and their defaults are unchanged.
- **The engine is about 0.5 MB larger**, because it carries the network's weights.
- **The CQT Harmonic Suppressor's Harmonic Rolloff is 9 dB an octave** (was 12), so it takes more of each note's harmonics. At 6 dB it took nearly all of them out of test tones, but on the two calibration recordings it took real notes too (0.819, against 0.846 at 12); 9 scores 0.840 there and takes more of the harmonics than 12. With the chord roots above, the Constant-Q defaults score 0.847 on those recordings, against 0.846 before these two changes. A value you changed keeps your value.
- **The CQT stage's Window is Hann** (was Hamming). With Hamming, a few low notes leaked a ghost note three semitones above: on a test tone C3 put a quarter of its weight on E♭3, enough to make a single C read as C minor. Hann leaves no note more than 5% of another's weight from E2 to E5. It also keeps fewer than half as many values in each transform, so the transform does about half the work. On the two calibration recordings the Constant-Q defaults score 0.844 with it, against 0.847, at a few tenths of a note a frame fewer, and the key and modes on a third, modal recording are unchanged. A window you changed keeps your value.

### Fixed

- **The analysis is in time with the music.** The notes, spectrum, key and chords ran behind playback, by 23 ms for a 44.1 kHz file and 21 ms for a 48 kHz one, because the resampler's own delay was left in the analysis stream. The same delay cut that much off the end of the track's analysis.

### Tests

- Engine unit tests for the network: it gives the same answers as the PyTorch model it was exported from, on a saved fixture, and the same answers in chunks as in one run, and a damaged model file is refused.
- Engine unit tests for the Neural Harmonic Suppressor. The stage asks for a map. It changes nothing without a map or at strength 0. It lowers a 3rd harmonic by the map's share. It leaves a peak with no root below it alone, and leaves octaves alone when told to. It lowers nothing at 0 harmonics, and treats crossed mask settings as a step. Unit tests for the map: it builds for an empty track, a short track and silence; it rates a note's root above its 3rd harmonic; and it leaves frequencies outside its range alone.
- Engine unit tests for the CQT stage outside a pipeline, as the map uses it: the network's settings give its 223 bins, and two stages on different threads with different windows don't disturb each other. The window used to be shared by every CQT stage. The stage-name test covers the new pipeline.
- `smoke.ps1` expects Neural Constant-Q as the default and first in the pipeline list. With it active, a load cleared at once and two loads in a row must leave the engine working. A switch to it while playing must answer within a second, with analysis events still coming and no underruns.

## [0.3.0] - 2026-12-02

### Added

- **Constant-Q pipeline**, the default: CQT → CQT Harmonic Suppressor → Peak Extractor → Presence Filter → Note Detector → Key Detector → Key Gate → Chord Predictor. Its spectrum comes from a constant-Q transform, so its bins are equally spaced in pitch and higher notes are measured over shorter windows. The new **CQT** stage sets the window, the frequency range, the bins per octave (12, 24, 36 or 48) and a filter scale. The spectrum view draws its log-spaced bins in place. Its defaults began as a calibration against two transcribed recordings, a ballad and a synth-pop track: peak picking with no score threshold and a gate on side peaks, a wider note-tuning tolerance, a longer octave hold, a 50 s Scale Match key and a half-second chord window. They were then adjusted for a wider range of tracks: a peak has to stand 7 dB over the spectrum around it (**Min SNR Above Local Floor**, was 4.5), and notes are reported up to 2 kHz (**Max Frequency**, was 1 kHz). It needs a frame of 8192 at 8 kHz (or 4096 at 4 kHz), now the default: a shorter frame loses notes below about 100 Hz. On its spectrum the Peak Extractor reads each peak's pitch and level from a fit in decibels and measures how far it stands out down to the valleys either side, so a note scores the same however the track is tuned. Before, a note between two bins lost up to a third of its weight in the key and chord, read up to 2 cents off, and could be missed altogether.
- **CQT Harmonic Suppressor** in the Constant-Q pipeline, before the Peak Extractor: it lowers each note's harmonics in the spectrum, so they stop being reported as notes of their own. How much of a harmonic it takes is predicted from the note's own level, falling by **Harmonic Rolloff** (12 dB an octave by default) up the series. A note played on a harmonic keeps whatever rises above that prediction, so a sung 5th over a chord's root is kept, where the chord's other notes would have hidden it. By default it takes each note's 3rd, 5th, 6th and 7th harmonics, from any note 12 dB over the spectrum's median and within 30 cents of where each harmonic should be, and leaves its octaves alone. (The calibration on the two recordings took only the 3rd and 5th, within 8 cents of notes 24 dB up; the wider defaults did better across more tracks.)
- **Key Gate** in every built-in pipeline, after the Key Detector: a note outside the detected key is held back until it has sounded for **Out-of-Key Hold** (0.3 s by default), so the short-lived wrong notes a busy mix throws up no longer reach the chords or the screen, while a chromatic note that lasts still shows, a little late. **Adjacent Keys** also lets through the notes of the keys either side on the circle of fifths: at 1, in C major, the F♯ of G major and the B♭ of F major. At 3 every note passes. The Key Detector still hears every note, so a wrong key can't hide the notes that would correct it. Its hold was calibrated on the same two recordings, and with the gate Constant-Q's Peak Extractor lets slightly weaker peaks through (**Min Prominence** 0.9, was 1): together they raised its score on those recordings from 0.846 to 0.862, at about half a note a frame fewer. It lets one adjacent key through by default, which did better across a wider range of tracks, though on those two recordings, in both pipelines, the key's own scale alone scored higher.
- **The Chord Predictor chooses chords by template**, in every pipeline. It picks among the chord shapes it knows, on every root, so a stray note in the window no longer turns the chord into something like "Abm7b5 (b9)": a note joins the chord only if it carries more of the window than **Note Cost** (9%) and fits a shape. A root that is the window's strongest bass note (below **Bass Below**, 160 Hz) is favoured by **Bass Bonus**, and the chord already showing by **Chord Hold**. On the two calibration recordings it named the right root 6–8% more often, and raised Constant-Q's scores from 0.858 to 0.867 and from 0.866 to 0.874; Harmonic Product Spectrum gained too. The old way of naming chords, and its **Score Threshold**, are gone; a threshold you had changed is ignored.
- **Neighbour Span** and **Max Depth Under Neighbour** in the Peak Extractor drop a peak that sits far below a louder one close beside it, such as the side peaks a strong note leaves in the Constant-Q spectrum about two semitones away. Off by default; on in the Constant-Q pipeline (2.5 semitones, 10 dB).

### Fixed

- Changing a setting that alters the number of spectrum bins while playing (such as the HPS interpolation factor) could make spectrum smoothing read past the end of older frames. Smoothing now starts over when the size changes.
- The status bar's frame size was twice the spectrum's bin count, which is the frame only for an FFT: on Constant-Q at 8192 it read "382 pt". It now shows the frame size in force.

### Changed

- **Constant-Q is the default pipeline**, in place of Harmonic Product Spectrum: a first launch starts on it.
- **The default frame size is 8192** (was 4096), because Constant-Q needs it to hear the bass. Harmonic Product Spectrum does better at 4096, so set that in Preferences when you switch to it: the frame size applies to both pipelines. If you have changed any analysis preference before, your saved frame size is kept, so Preferences → Restore defaults (or 8192) brings the new one.
- **The spectrum opens in decibels**, and dB is now the first option in its scale toggle, left of Linear.
- **Each built-in pipeline can have its own defaults.** A built-in pipeline can now override a stage's default settings, and the Settings tab's changed dot, ↺ button and **Reset all** follow the pipeline's defaults.
- **Harmonic Product Spectrum has new defaults**, calibrated on the same two recordings as Constant-Q. On those recordings its score rises from 0.557 to 0.859 at a frame of 8192, and to 0.862 at 4096.
  - Its Peak Extractor has no score threshold. At 0.25 it passed only about two notes a frame; now it reports up to its 16 peaks.
  - **Min Prominence** is 0.75 and **Min SNR Above Local Floor** 3 dB.
  - The HPS still multiplies 2 harmonics. The calibration preferred 3 on these recordings (0.873 at 8192), almost all of it on one of them.
  - The Chord Predictor favours the bass note more strongly (**Bass Bonus** 2.5, **Bass Below** 127 Hz).
  - A 50 cent note-tuning tolerance and a 50 s Scale Match key, as in Constant-Q.
  - It was calibrated at a frame of 8192.
  - A setting you changed keeps your value.
- **`pipelines.json` keeps only the settings you changed** (file version 2), so a future change to a default reaches every setting you left alone. Setting a value back to its default, by ↺ or by typing it, removes it from the file. 0.2.0's file is converted on first launch: values equal to their default are dropped and the rest are kept. A file from a newer Adagio is set aside as `pipelines.json.bad` rather than misread.
- **The Peak Extractor no longer depends on how loud the recording is.** Its thresholds and scores are now measured against the spectrum around each peak, so a quieter recording, a different frame size or another pipeline's spectrum finds the same peaks. Before, a quiet recording lost its weaker notes, and a peak scored lower when something elsewhere in the spectrum got busier. **Min SNR Above Local Floor** is now in decibels (default 6 dB, 7 dB in Constant-Q), and a value you changed under the old scale is ignored rather than misread. Every built-in pipeline's defaults have been recalibrated for this.

### Removed

- **The Partial Tracking pipeline**, with its Partial Extractor, Harmonic Grouper and Note Selector stages. Calibrated on the same two recordings, it scored 0.822, against 0.876 for Harmonic Product Spectrum and about 0.87 for Constant-Q. A `pipelines.json` from an earlier version still lists it, so on first launch the file is set aside as `pipelines.json.bad` and both pipelines start from their defaults, with Constant-Q in force.

### Tests

- Engine unit tests for the Chord Predictor's templates: a note too weak to pay its cost is left out, each shape in the table is named when its notes sound over its root (these replace the old interval-table tests), the bass note decides between two readings of the same notes (Am7 and C6), the chord already showing wins a tie, and the chords come best first with probabilities summing to 1. The stage-name tests and `smoke.ps1` expect the Key Gate in every pipeline.
- The A10 note-selection tests went with Partial Tracking; the C-F-G-C key test and the same-key-at-every-speed test run on the default pipeline, now Constant-Q. `smoke.ps1` and the end-to-end settings test start on Constant-Q and switch to Harmonic Product Spectrum; the smoke cases that read a linear spectrum's bins stay on it. The end-to-end tuning test runs on Harmonic Product Spectrum with a 25 cent tolerance: at 50 cents every pitch is near enough to some note, and Constant-Q names a pure tone's leakage in digital silence as notes.
- With 8192 the default frame, the end-to-end preference tests change it to 4096, `smoke.ps1` halves the frame mid-play rather than doubling it, and the engine's parameter test sets 2048. The About test reads the version from `package.json` rather than expecting 0.1.0. The spectrum scale tests check it opens in dB, offered first, and switch to Linear.
- Engine unit tests for the Key Gate: the pitch classes each number of adjacent keys allows, an out-of-key note let through once it has sounded for the hold, a break or a seek starting the hold again, no key and a hold of 0 letting everything through, and a minor key using its relative major's neighbours while the Key Detector still counts the notes held back.
- Engine unit tests for the CQT Harmonic Suppressor: a harmonic's share comes from its own note's level and the rolloff, not from chord tones beside it, and a tone with only odd harmonics loses them. The tests through the Constant-Q pipeline set the rolloff to their tones' 6 dB an octave, and check that its neighbour gate drops the transform's side peak two semitones above a note. Peak Extractor tests for dropping a peak under a louder neighbour, in semitones on either axis.
- Engine unit tests for the Peak Extractor on a log spectrum: a tone moved from a bin to halfway to the next keeps its score, its level and its pitch to within a cent, a broad peak counts on a log axis and still doesn't on a linear one, and the valley and dB-fit helpers. A spectrum 80 dB quieter gives the same peaks and scores on either axis, and a peak's score doesn't change when the spectrum far from it does.
- Engine unit tests for the log spectrum frame's header and the Constant-Q pipeline's stage names; `smoke.ps1` switches to it while playing, checks it sends log spectrum frames, and changes its bins per octave mid-play.
- UI tests for placing linear and log bins, decoding `startHz`, and routing a log spectrum frame.
- Engine unit tests for pipeline defaults (schema, first frame, resets, refused defaults including the per-track A4, erase-on-default with widened floats, switching) and for `pipelines.json` versions (converting a version 1 file, leaving a version 2 file alone, setting aside a newer one, and never saving defaults).
- `smoke.ps1` and the end-to-end Reset all test now check that an unchanged setting is absent from the file.

## [0.2.0] - 2026-11-05

### Added

- **Settings tab.** The sidebar's Settings tab, disabled in 0.1.0, now works. It lets you choose the analysis pipeline and tune every stage in it while the track plays.
  - The form is built from the schema the engine sends. Each stage is a numbered section, in the order it runs, and you open it by clicking its header. Each setting gets a number field with a slider, a switch, or a choice of options, with its unit (Hz, s, dB, st, bins, ¢) shown beside it.
  - A change applies between frames, and the form shows it only once the engine has accepted it. A value outside the setting's range is refused, with the reason in the status bar. While paused, the current frame is analysed again so you can see the effect.
  - A dot on a stage's header means one of its settings differs from its default. The ↺ button next to a changed setting restores that setting, and hovering over it shows the default. **Reset all** returns every setting in the pipeline to its default, A4 included.
  - Which stage sections are open is remembered.
- **Partial Tracking pipeline**, alongside the existing Harmonic Product Spectrum pipeline (still the default): FFT → Spectrum Filter → Partial Extractor → Harmonic Grouper → Note Selector → Presence Filter → Note Detector → Key Detector → Chord Predictor. It finds individual partials, groups them into harmonic series and picks notes by salience. It comes with three new stages:
  - `PartialExtractor`: picks spectral peaks above a gate (in dB) over a local median, with parabolic interpolation.
  - `HarmonicGrouper`: groups partials into harmonic series within a cents tolerance.
  - `NoteSelector`: chooses up to a set number of notes by harmonic salience inside a frequency range, and stops once candidates fall a set number of dB below the strongest.
- **Presence Filter stage**, in both pipelines. It keeps the detected notes steady from frame to frame: a note has to persist across a presence window before it is reported, an octave hold stops notes jumping between octaves, and an optional spectral mask can be turned on.
- **Key detection algorithm setting.** The Key Detector can match key profiles (Krumhansl–Kessler, the new default) or score against scales (**Scale Match**, 0.1.0's method).
- **Saved analysis settings.** The engine keeps each pipeline's settings and the active pipeline in `%APPDATA%\Adagio\pipelines.json`, and they persist across launches. The file is written 500 ms after the last change and again at shutdown. A file the engine cannot read is set aside as `pipelines.json.bad`, and the built-in defaults load in its place. The A4 reference is the exception: it belongs to the track, so every file still opens at 440 Hz, and switching pipelines keeps it.
- **Protocol:** new `switchPipeline` and `restorePipelineDefaults` commands. `getAnalysisSchema` now also returns `activePipeline` and a `pipelines` list, and schema entries can carry a `unit` and a `persistent` flag.
- **Engine:** a `--pipelines=<path>` command-line option. The app passes its own `userData` file, and an engine started by hand uses `pipelines.json` beside its executable, so a development engine's settings stay separate from the installed app's.

### Changed

- **Harmonic Product Spectrum pipeline order.** The Spectrum Filter now runs before the HPS downsampler, and the new Presence Filter sits between the Peak Extractor and the Note Detector: FFT → Spectrum Filter → HPS Downsampler → Peak Extractor → Presence Filter → Note Detector → Key Detector → Chord Predictor.
- **Default key algorithm** is now Krumhansl–Kessler profile matching, where 0.1.0 used scale matching.
- **Chord score threshold** raised from 0.05 to 0.1, so fewer weak chord candidates are shown.
- **Setting names** no longer include their unit (for example, "Minimum Frequency (Hz)" is now "Minimum Frequency"). The unit appears beside the field instead.
- **Analysis stages** moved to `engine/src/Analysis/Stages/`. Shared spectral helpers (median, dB conversion, normalisation above the noise floor, parabolic interpolation) are now in `AnalysisUtils.h`. The stages are built from a `PipelineStore` registry instead of a hard-coded list.
- **README** rewritten: a screenshot, a Settings tab section, how the pipelines work, and a comparison with MusicAnalyser, Adagio's predecessor.

### Tests

- Engine unit tests for `PipelineStore` (loading, saving, recovery from a bad file, custom pipelines), the stage names in each built-in pipeline, and regression cases for the new note-selection stages.
- `smoke.ps1` covers pipeline switching and restoring defaults over the socket. `smoke.ps1` and `stress.ps1` each run on their own `pipelines.json`, so they start from the defaults and don't touch the one beside the engine.
- UI tests for the Settings tab, and an end-to-end test of switching pipelines during playback and keeping settings across a restart until Reset all.

## [0.1.0] - 2026-10-16

First release.

[0.3.1]: https://github.com/Seank23/Adagio-Electron/releases/tag/0.3.1
[0.1.0]: https://github.com/Seank23/Adagio-Electron/releases/tag/0.1.0
[0.3.0]: https://github.com/Seank23/Adagio-Electron/releases/tag/0.3.0
