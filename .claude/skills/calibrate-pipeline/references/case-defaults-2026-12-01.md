# The defaults of 2026-12-01, scored on the two calibration tracks

On 2026-12-01 the user changed the built-in defaults, having found other values better across a wider range of tracks
than the two this skill calibrates on, and made constantQ the default pipeline. This is the score of that configuration
against the earlier calibrated defaults. Nothing was swept.

## The changes

| Setting | Calibrated | Now |
|---|---|---|
| Default pipeline (first in `BuiltInPipelines()`) | hps | constantQ |
| constantQ `PeakExtractor.MIN_SNR_DB` | 4.5 dB | 7 dB |
| constantQ `PeakExtractor.MAX_FREQ` | 1000 Hz | 2000 Hz |
| `CQTHarmonicSuppressor.HARMONICS` (stage default) | 4 (3rd, 5th) | 7 (3rd, 5th, 6th, 7th; octaves still off) |
| `CQTHarmonicSuppressor.MATCH_CENTS` | 8 ¢ | 30 ¢ |
| `CQTHarmonicSuppressor.ROOT_DB` | 24 dB | 12 dB |
| `KeyGate.ADJACENT_KEYS` (stage default, both pipelines) | 0 | 1 |

hps's overlay is unchanged. It never set the calibration's `HPSDownsamplerProcessor.HARMONICS` 3 (fb98968), and once
these scores were in, the user chose to keep the stage's 2.

The user's observation on frames: hps does better at 4096, and constantQ needs 8192 for the low notes. The frame is
app-wide, so after these scores the user made 8192 its default (`protocol.json`'s `frameLengthDefault`, was 4096).

## Setup

The usual two workspaces (`examples/how-deep-is-your-love`, `examples/take-on-me`), A4 441 and 437, hop 64, stepped
runs via `multitrack/pair.py`, with the metric of `references/metric.md` unchanged. Both earlier calibrations reproduced
exactly in the same build: constantQ 0.8665 / 0.8736 and hps 0.8748 / 0.8768.

## Results

| Pipeline | Config | Frame | Mean | HDIYL | TOM | Melody | Harmony | Precision | Chord | Key | n/f |
|---|---|---|---|---|---|---|---|---|---|---|---|
| constantQ | **as built** | 8192 | **0.846** | 0.842 | 0.850 | 0.860 | 0.853 | 0.867 | 0.797 | 0.839 | 11.0 / 10.6 |
| constantQ | as built | 4096 | 0.812 | 0.794 | 0.830 | 0.858 | 0.771 | 0.869 | 0.727 | 0.812 | 10.5 / 9.8 |
| constantQ | calibrated | 8192 | 0.870 | 0.8665 | 0.8736 | 0.885 | 0.883 | 0.887 | 0.798 | 0.908 | 10.9 / 10.3 |
| hps | **as built** | 4096 | **0.862** | 0.876 | 0.848 | 0.928 | 0.934 | 0.805 | 0.784 | 0.792 | 15.9 / 15.9 |
| hps | as built | 8192 | 0.859 | 0.878 | 0.840 | 0.932 | 0.952 | 0.787 | 0.766 | 0.780 | 16.4 / 16.6 |
| hps | + HARMONICS 3 | 4096 | 0.866 | 0.871 | 0.861 | 0.917 | 0.922 | 0.850 | 0.766 | 0.832 | 15.7 / 15.2 |
| hps | + HARMONICS 3 | 8192 | 0.873 | 0.874 | 0.873 | 0.927 | 0.947 | 0.829 | 0.776 | 0.850 | 16.4 / 16.2 |
| hps | calibrated (HARMONICS 3, gate 0) | 8192 | 0.876 | 0.8748 | 0.8768 | 0.927 | 0.946 | 0.843 | 0.775 | 0.850 | 16.1 / 15.8 |

Components are two-track means. n/f is notes a frame, per track.

Real-time playback (`realtime.py`) of the two "as built" rows in bold came within 0.001 of the stepped runs: constantQ
0.841 / 0.849 and hps 0.875 / 0.847. Every run had 6 underruns, the same on both pipelines.

## What it shows

- **constantQ needs 8192**, as observed: at 4096 it loses 0.034, nearly all in harmony (bass) and chords.
- **The new constantQ set costs 0.024 on these tracks**, at the same notes a frame. Against the calibrated run,
  `diagnose.py` shows it reporting a sixth octave (C6 and up: 9.5k notes on HDIYL, 14.9k on TOM), almost all false,
  where neither melody goes above 1 kHz (G5, B5). Those notes take slots from the lower octaves: HDIYL's melody exact
  falls 75% → 67%, and TOM's bass exact 49% → 41%. TOM's key wavers between A major and F♯ minor (57 / 43%, was 84 / 16%).
  The wider suppressor does cut 3rd-harmonic false notes (56% → 49% of HDIYL's), but not enough to show. The four changes
  were not separated. Do that one at a time (4 configs × 2 tracks, ~16 min) before moving any of them.
- **hps: 4096 beats 8192 only by 0.003 as built**, and only on TOM. With the calibration's 3 harmonics, 8192 wins by
  0.007. 3 harmonics add 0.004 at 4096 and 0.015 at 8192, mostly on TOM (its key and precision). The Key Gate's 1
  adjacent key costs hps 0.0025 at 8192.
- Both calibration tracks are where the old values were fitted, so they favour them. A third track would show whether
  the new set's losses here are the price of its gains elsewhere.

## Since 2026-12-04: Harmonic Rolloff 9 dB and chord roots in the key

Two more changes, made together on 2026-12-04:

- `CQTHarmonicSuppressor.ROLLOFF_DB` 12 → 9 dB (stage default). This was the user's middle ground: 6 dB took the harmonics
  out of 1/k test tones but took real notes from the recordings too.
- KeyDetector's new `CHORD_ROOT_WEIGHT`, 1. The root ChordPredictor named in the previous frame is counted in source
  seconds and decayed like the notes. Its share then decides between the key found and that key's relative, in both
  algorithms.

The roots came from offline replays of the key on these runs (the mode study's "recordings" section). Adding them to
the scale sums, or to every Krumhansl key, cost TOM, whose chart spends more beats on B minor than on A.

Same setup as above, stepped runs, one per track. Every "roots 0" row is the new build with the weight at 0. It
reproduced the old build's 9 dB runs frame for frame (7,502 and 8,582 frames).

| Pipeline | Config | Mean | HDIYL | TOM | Key HDIYL | Key TOM | n/f |
|---|---|---|---|---|---|---|---|
| constantQ | 1 Dec: 12 dB, no roots | 0.846 | 0.842 | 0.850 | 0.896 | 0.783 | 11.0 / 10.6 |
| constantQ | 9 dB, roots 0 | 0.840 | 0.831 | 0.849 | 0.898 | 0.851 | 9.7 / 10.2 |
| constantQ | **as built: 9 dB, roots 1** | **0.847** | 0.833 | 0.861 | 0.913 | 0.969 | 9.7 / 10.2 |
| constantQ | Krumhansl, roots 0 | 0.816 | 0.823 | 0.809 | 0.814 | 0.466 | 9.7 / 10.2 |
| constantQ | Krumhansl, roots 1 | 0.816 | 0.823 | 0.810 | 0.814 | 0.480 | 9.7 / 10.2 |
| hps (8192) | roots 0 | 0.859 | 0.878 | 0.840 | 0.911 | 0.650 | 16.4 / 16.6 |
| hps (8192) | **as built: roots 1** | **0.859** | 0.878 | 0.840 | 0.911 | 0.654 | 16.4 / 16.6 |

What it shows:

- **Only the key column moves with the roots.** A key and its relative carry the same scale, so KeyGate passes the same
  notes either way, and every other column is identical to four decimals. A replay of the key alone (KeyGate opened, so
  the event's notes are its input) is therefore exact for this setting.
- **9 dB costs 0.006 against 12**, almost all of it on HDIYL. The roots more than recover it. TOM's key, which wavered
  between A major and F♯ minor, now scores 0.969, and the as-built set is level with 1 Dec's.
- **Krumhansl** gains 0.014 on TOM's key and nothing on HDIYL's: its mistakes on these tracks are other keys, not the
  relative. Scale Match stays both built-ins' algorithm.
- Not measured: real-time playback (the roots work frame by frame, the same in both modes) and a third track.

## Since 2026-12-04, later: the CQT window is Hann

`CQTProcessor`'s `WINDOW` default moved from Hamming to Hann, at the user's request, after the mode study traced a side
peak (C3 → E♭3, 25% of the note's weight at 8192) to Hamming's slowly falling sidelobes against the kernels'
`SPARSITY_THRESHOLD` cut. Measured with `WINDOW` Hann set on the as-built defaults above (the same engine), stepped,
frame 8192, hop 64:

| Config | Mean | HDIYL | TOM | Key HDIYL | Key TOM | n/f |
|---|---|---|---|---|---|---|
| Hamming (the defaults above) | 0.847 | 0.833 | 0.861 | 0.913 | 0.969 | 9.7 / 10.2 |
| **Hann** | **0.844** | 0.828 | 0.860 | 0.909 | 0.969 | 9.5 / 9.5 |

Harmony (the bass) loses 0.009–0.018 and precision gains 0.003–0.008. On *Cariño* (`case-carino-key.md`) the key
moves from 0.609 to 0.603 and the mode readings don't change. The as-built default has not been run on its own:
a run of the new build with only `"a4"` should reproduce the Hann row exactly.
