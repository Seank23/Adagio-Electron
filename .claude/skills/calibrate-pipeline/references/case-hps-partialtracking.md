# Case study: hps and partialTracking on both tracks, with the Key Gate (2026-11-30)

partialTracking, and its PartialExtractor, HarmonicGrouper and NoteSelector stages, were removed from the engine on
2026-12-01: at 0.822 it scored below hps (0.876) and constantQ on both tracks. Its sections here are kept as a record.

The two older pipelines, calibrated on the same two recordings as constantQ (`case-hdiyl-constantq.md`,
`case-takeonme-constantq.md`), each config run on both tracks and ranked by the mean of the two totals. Before it the
Key Gate went into both pipelines, after KeyDetector as in constantQ, and ChordPredictor had become template-only (the
Rotations algorithm and its `SCORE_THRESHOLD` were removed).

## Setup

- The tracks, truths, grids and engine (8 kHz / 8192 / hop 64) of the constantQ cases; A4 441 for How Deep Is Your Love
  (HDIYL) and 437 for Take On Me (TOM), the values constantQ settled on.
- One workspace per pipeline and track, and three helpers in the scratchpad: `pair.py` runs a batch on both tracks, each
  at its own A4 (port 9001 allows one engine, so one after the other); `both.py` joins the two logs by config name and
  ranks by the mean; `mk.py` writes a batch varying a base, as `sweep.py` does. A config costs ~3 min of engine time (75-125 s
  a track; hps runs faster than constantQ).
- hps: 53 configs, partialTracking: 42, then 6 verification configs each and real-time playback: about 210 engine
  runs. Batches alternated between the pipelines so each one's results could be read while the other ran.
- **Chord settings were tuned offline**, on the saved notes of each pipeline's best runs, with a vectorised replay of
  `chordsim.py` (~3 min for 1,000+ settings on both tracks; the column alone is rescored, with each frame's chart chords
  found once). The replica matched the engine on 100% of frames on both pipelines.

## hps (Harmonic Product Spectrum)

| Config | Mean | HDIYL | TOM | Melody | Precision | Chord | Key | n/f (HDIYL / TOM) |
|---|---|---|---|---|---|---|---|---|
| Defaults (gate on) | 0.557 | 0.539 | 0.575 | 0.346 | 0.965 | 0.649 | 0.447 | 1.7 / 1.9 |
| Defaults, gate off | 0.559 | 0.542 | 0.577 | 0.359 | 0.957 | 0.641 | 0.447 | 1.7 / 2.0 |
| `SCORE_THRESHOLD` 0 | 0.811 | 0.834 | 0.788 | 0.862 | 0.855 | 0.749 | 0.538 | 13.5 / 11.6 |
| + `MIN_PROMINENCE` 0.75, `MIN_SNR_DB` 3 | 0.818 | 0.844 | 0.792 | 0.890 | 0.824 | 0.739 | 0.531 | 14.4 / 13.7 |
| + Scale Match, 50 s | 0.850 | 0.870 | 0.830 | 0.896 | 0.828 | 0.746 | 0.795 | 14.4 / 13.8 |
| + `ERROR_THRESHOLD` 50 | 0.858 | 0.876 | 0.841 | 0.932 | 0.808 | 0.744 | 0.780 | 16.0 / 16.0 |
| + HPS `HARMONICS` 3 | 0.869 | 0.868 | 0.870 | 0.927 | 0.843 | 0.741 | 0.850 | 16.1 / 15.8 |
| **+ chord `BASS_BONUS` 2.5, `BASS_BELOW` 127 (final)** | **0.876** | 0.875 | 0.877 | 0.927 | 0.843 | 0.775 | 0.851 | 16.1 / 15.8 |

- **Peak picking was the whole problem, as on constantQ.** At the default `SCORE_THRESHOLD` 0.25 almost nothing but the
  bass passed (1.7 notes a frame, melody missing 70% on HDIYL, every chord a power chord), and no other gate mattered:
  `MIN_PROMINENCE` 0.3 or 0.75 and `MIN_SNR_DB` 0 or 3 left the run unchanged. At 0 the melody went from 0.35 to 0.86.
  0.1 scored 0.753 at 8 notes; 0.05 later cost 0.013.
- **The key settings depend on the note density.** constantQ's 50 s Scale Match, tried at the defaults' 1.7 notes a
  frame, took HDIYL's key from 0.62 to 0.08. At 14 notes it took the mean key from 0.53 to 0.80 (+0.032). Krumhansl was
  never better once the notes came through.
- **HPS `HARMONICS` 3** (the product of four spectra, from three) raised precision 0.81 → 0.84 and TOM by 0.030, and cost
  HDIYL 0.008, mostly in the chord column (0.79 → 0.73 there, which no chord setting recovered). Net +0.011. 1 harmonic
  scored 0.846.
- **Notes per frame are capped by `MAX_PEAKS`** (16, full in every frame from here on). Cutting them is dear on hps:
  14 peaks 0.863, 12 peaks 0.851 (0.859 with the final chord values, 12 notes a frame). `MIN_SNR_DB` 6 or 8 cost more for
  the same count (0.840 at 14/11, 0.770 at 10/6), `MIN_PROMINENCE` 3 and the neighbour gate (2.5 st at 5 or 10 dB, which
  hps scales by `HARMONICS` + 1) barely cut at all. 20 peaks added 0.0016 for 3.5 more notes a frame.
- **Chord stage** (offline, then confirmed by the engine: HDIYL 0.8677 → 0.875, TOM 0.8704 → 0.877): the bass bonus is
  the lever, 0 → 1 → 2.5 worth 0.014 and 0.003, and a lower bass line adds 0.003. 120-140 Hz scored alike; 127 Hz sits
  between B2 and C3 at either track's A4, where 130 is on C3 at 437. Window, cost and hold were flat. **These values
  cost constantQ 0.003-0.007** (replayed on its runs 141 and 63), so they belong in hps's overlay, not the stage defaults.
- Tried and left: `MAX_FREQ` 1000 (−0.014: the key fell), `MIN_SEMITONE_DISTANCE` 0.75, `OCTAVE_HOLD` 0.7 and 1.0,
  `PRESENCE_WINDOW` 0.15, FFT windows Hann and Blackman-Harris (−0.010), HPS `FLOOR` 0 and `INTERP_FACTOR` 2 (−0.002 to
  −0.004, within noise), `ERROR_THRESHOLD` 40 (0.001 under 50).

## partialTracking

| Config | Mean | HDIYL | TOM | Melody | Precision | Chord | Key | n/f (HDIYL / TOM) |
|---|---|---|---|---|---|---|---|---|
| Defaults (gate on) | 0.709 | 0.726 | 0.692 | 0.644 | 0.881 | 0.722 | 0.515 | 5.1 / 4.7 |
| Defaults, gate off | 0.705 | 0.723 | 0.688 | 0.655 | 0.840 | 0.717 | 0.515 | 5.4 / 5.1 |
| + Scale Match 50 s, `ERROR_THRESHOLD` 50, `OCTAVE_HOLD` 1 | 0.780 | 0.785 | 0.774 | 0.749 | 0.867 | 0.730 | 0.767 | 6.6 / 6.6 |
| + `MAX_NOTES` 16 | 0.812 | 0.811 | 0.814 | 0.828 | 0.793 | 0.729 | 0.813 | 10.4 / 12.6 |
| + FFT `WINDOW` Blackman-Harris | 0.815 | 0.812 | 0.817 | 0.811 | 0.818 | 0.761 | 0.813 | 9.2 / 11.6 |
| **+ `GATE_DB` 3, `STOP_DB` 40 (final)** | **0.822** | 0.830 | 0.814 | 0.857 | 0.788 | 0.754 | 0.785 | 11.7 / 12.3 |

- **constantQ's label values carried over whole** (+0.071), and **the note count** was the next lever: `MAX_NOTES` 8 →
  12 → 16 gave +0.024 and +0.008; 14 and 20 scored the same as 16 (20 at 15 notes a frame on TOM).
- **The window and the gate go together.** Blackman-Harris alone gave +0.003, with fewer notes and the chord column
  0.73 → 0.76. Its lower sidelobes then let the partial gate drop from 4 to 3 dB for +0.004, where with the Hamming window
  3 dB had cost 0.008. 2 dB scored the same as 3. `STOP_DB` 40 adds 0.004 on HDIYL and nothing on TOM, where the note
  count stops the search first.
- **Settled at the defaults**: `HARMONICS` 3 (2 and 4 split the tracks), `MATCH_CENTS` 25 (15 and 40 within noise),
  `PRESENCE_WINDOW` 0.2, `MAX_FREQ` 4000 (1000: −0.001), `ERROR_THRESHOLD` 50 over 40, the gate's 0.3 s hold (0.15 −0.008,
  0.5 the same). Krumhansl −0.017, a 30 s key window −0.004, the 4096 frame −0.013.
- **Chord stage**: nothing worth an overlay. On the final runs the best of 1,000+ settings gained 0.004, from three
  changed values, and the tracks wanted the bass bonus in opposite directions (HDIYL up, TOM down). A 127 Hz bass line
  alone gained 0.002.
- **The plateau is structural.** On HDIYL the selector names the sung line an octave *below* in 36% of melody frames
  (exact 44%; TOM 83% exact). The falsetto melody's partials are claimed by the accompaniment's chord tone an octave
  under it, and what's left of the sung note is under the selector's "residual at least a quarter of the peak" rule. No
  setting reached it: harmonics, match tolerance, octave hold, more notes. TOM's key splits between A major and F♯ minor
  (49/48% of frames), and its bass is an octave off in 36% of frames (the record's synth bass, as on constantQ).

## The Key Gate in the two pipelines

At each pipeline's final settings (stepped):

| | Gate off (`ADJACENT_KEYS` 3) | 1 adjacent key | 0 adjacent keys (default) |
|---|---|---|---|
| hps | 0.869 | 0.874 | **0.876** |
| partialTracking | 0.799 | 0.815 | **0.822** |

The gate's stage defaults, calibrated on constantQ, suit both: 0 adjacent keys beat 1 on both pipelines and tracks, and
the hold's 0.3 s beat 0.15 and tied 0.5 on partialTracking. The gain is precision, as on constantQ (hps 0.811 → 0.843,
partialTracking 0.675 → 0.788), and it is largest where the most clutter reaches it.

## Robustness and real time

| | Stepped | A4 +1 Hz | A4 −1 Hz | Real-time playback |
|---|---|---|---|---|
| hps, HDIYL / TOM | 0.875 / 0.877 | 0.875 / 0.877 | 0.876 / 0.877 | 0.874 / 0.877 |
| partialTracking, HDIYL / TOM | 0.830 / 0.814 | 0.831 / 0.818 | 0.828 / 0.810 | 0.833 / 0.815 |

Real-time playback lands within 0.003 of the stepped score on all four. partialTracking's `OCTAVE_HOLD` 1 (from
constantQ's set) is worth 0.001 over its default (HDIYL 0.830 against 0.827, TOM 0.814 against 0.815). It went into the
overlay anyway, so that the built-in reproduces the calibrated runs exactly.

## Where they stand against constantQ

| Pipeline | Mean | n/f | Melody | Precision | Chord | Key |
|---|---|---|---|---|---|---|
| constantQ (defaults, 2026-11-29: runs 141, 63) | 0.870 | ~10.6 | 0.885 | 0.887 | 0.798 | 0.908 |
| hps (final) | 0.876 | ~16 | 0.927 | 0.843 | 0.775 | 0.851 |
| partialTracking (final) | 0.822 | ~12 | 0.857 | 0.788 | 0.754 | 0.785 |

hps scores like constantQ, but at half again the notes a frame; held to 12 notes it scores 0.859. partialTracking is
0.05 behind, almost all of it HDIYL's octave-below melody.

## Fixes the plateaus point to

1. **partialTracking: let a sung note survive its lower octave's claim.** In `NoteSelector::UpdateResiduals` a chord
   tone an octave under the melody takes the sung note's energy up to the series envelope, and `residual < Magnitude / 4`
   then rejects it. A note whose own residual is well above what its claimant's series predicts at that harmonic (a
   rolloff from the claimant's level, as the CQT suppressor now does) should stay a candidate. HDIYL's melody is worth up
   to 0.05 of that pipeline's total.
2. **hps: harmonics.** 3rd harmonics are still the commonest false notes on HDIYL (46% of them before `HARMONICS` 3),
   and the note count can't come down without losing melody. A harmonic suppressor before PeakExtractor, like
   constantQ's, is the analogue; on a linear axis its match tolerance is in bins.
3. **Both: the drums under TOM's bass** (unexplained low notes, 55% of TOM's false notes on partialTracking), as for
   constantQ.

## Made the defaults (2026-11-30)

At the user's request the final settings became the two pipelines' overlays in `PipelineStore::BuiltInPipelines()`:

- **hps:**
  - `HPSDownsamplerProcessor { HARMONICS 3 }`: never made it into the commit (fb98968); on 2026-12-01 the user chose to
    keep the stage's 2 (`case-defaults-2026-12-01.md`)
  - `PeakExtractor { MIN_PROMINENCE 0.75, MIN_SNR_DB 3, SCORE_THRESHOLD 0 }`
  - `NoteDetector { ERROR_THRESHOLD 50 }`
  - `KeyDetector { ROLLING_WINDOW 50, Scale Match }`
  - `ChordPredictor { BASS_BONUS 2.5, BASS_BELOW 127 }`
- **partialTracking:**
  - `FFTProcessor { BlackmannHarris }`
  - `PartialExtractor { GATE_DB 3 }`
  - `NoteSelector { STOP_DB 40, MAX_NOTES 16 }`
  - `PresenceFilter { OCTAVE_HOLD 1 }`
  - `NoteDetector { ERROR_THRESHOLD 50 }`
  - `KeyDetector { ROLLING_WINDOW 50, Scale Match }`

A fresh pipeline with only A4 set reproduced the final runs exactly:

| | HDIYL | TOM |
|---|---|---|
| hps | 0.8748 (run 61; final was run 54) | 0.8768 (run 61; run 54) |
| partialTracking | 0.8298 (run 49; run 42) | 0.8142 (run 50; run 43) |

Three unit tests had pinned the old defaults:
- A pipeline-switch test expected hps's `ERROR_THRESHOLD` at the stage's 25.
- The spectrum pass-through test built its reference FFT with the stage's Hamming window. It now reads partialTracking's window from its schema.
- "A single tone gives one note per frame" failed only for C2 at a frame of 2048. Blackman-Harris, and none of the other values, adds the 6th partial (G4) in every frame. Hamming gives the C2 alone, and so do both windows at 4096 and 8192. That case is now its own `should_fail` test.

## Harness notes from this run

- **Dense partialTracking runs drop the socket often** (1011 "Ping timeout"), now and then three times running.
  `iterate.py` now makes its last retry at 32 steps a round trip, and skips a config after three failures instead of
  stopping the batch, so a queue of batches no longer stalls. Neither cured every case: rerun a skipped config on its
  own.
- Running a CPU-heavy replay beside a batch seemed to make the drops more frequent; run replays between batches when
  you can.
