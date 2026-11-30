# Case study: constantQ on How Deep Is Your Love (2026-11-23)

The first calibration, and the source of constantQ's built-in defaults. Use it as a starting point and a sanity check:
what moved the score, what didn't, and where settings ran out.

## Setup

- `HowDeepIsYourLove_Analysis.wav`: the first 60 s of the record, 44.1 kHz. `HowDeepIsYourLove_Transcription.pdf`:
  Musicnotes piano/vocal/guitar, E♭ major, 4/4, 22 bars. Both untracked in the repo root.
- The record plays the 4-bar intro twice (26 recorded bars), partly an octave above the sheet. It is about +8 cents
  sharp (A4 ≈ 441-442).
- Engine at 8 kHz / 8192 / hop 64 (the user's Preferences). About 7,500 frames and ~105 s a run; 100 runs took ~3 h
  of engine time, in background batches of 4-10.
- Truth, grid and the best config are in `examples/how-deep-is-your-love/`.

## Progression (running best)

| Iter. | Total | Change from the previous best | What moved |
|---|---|---|---|
| 1 | 0.531 | constantQ stage defaults | melody 0.31, n/f 2.2: almost nothing gets through peak picking |
| 2 | 0.563 | A4 442, key window 50 s | key 0.50 → 0.74 |
| 4 | 0.617 | MIN_PROMINENCE 0.3, Scale Match | key 0.83 |
| 6 | 0.660 | SCORE_THRESHOLD 0.15, prominence 0.75 | melody 0.55 |
| 8-13 | 0.749 → 0.805 | SCORE_THRESHOLD 0.1 → 0, prominence 0.3 | melody 0.78, n/f 10.7. **The biggest single lever.** |
| 24 | 0.808 | MAX_FREQ 1000 | precision +0.01 |
| 26 | 0.815 | ERROR_THRESHOLD 35 | melody 0.82 (vocal vibrato) |
| 29 | 0.820 | chord window 0.8 | |
| 31 | 0.826 | ERROR_THRESHOLD 45 | |
| 33 | 0.839 | chord SCORE_THRESHOLD 0.07 | chord 0.69 → 0.76: denser notes had starved the chord histogram |
| 42-53 | 0.841 → 0.848 | chord 0.06 / 0.6 s, OCTAVE_HOLD 0.5, MIN_SEMITONE_DISTANCE 0.75 | small steps |
| 64-68 | 0.851 → 0.852 | ERROR_THRESHOLD 50, MIN_SNR 2 | plateau from ~53 on |
| 87 | 0.853 | A4 441 | |
| 100 | 0.8535 | chord window 0.65 | final; real-time playback 0.847 |

## Final settings and why

| Setting | Stage default → best | Why |
|---|---|---|
| PeakExtractor SCORE_THRESHOLD | 0.25 → 0 | The peak score suits a linear spectrum. On a CQT the vocal's peaks scored under 0.25 against the dense accompaniment. |
| PeakExtractor MIN_PROMINENCE | 1.5 → 0.3 | At 36 bins/octave a note spans ~3 bins, so its peak barely stands above its neighbours. 0.2 adds clutter; 0.35 loses melody. |
| PeakExtractor MAX_FREQ | 4000 → 1000 Hz | The highest sung note is G5 (784 Hz); above it was harmonics. **Song-specific**: ~1200 for a soprano. |
| PeakExtractor MIN_SEMITONE_DISTANCE | 0.5 → 0.75 | Merges the duplicate peaks one note makes in a 36-bin CQT. 1.1 starts deleting real semitone pairs (D/E♭ in E♭maj7). |
| PeakExtractor MIN_SNR | 0.2 → 2 | Fewer notes for the same score; 3 cost key stability. |
| PresenceFilter OCTAVE_HOLD | 0.35 → 0.7 s | Small gain; 0 cost 0.016. |
| NoteDetector ERROR_THRESHOLD | 25 → 50 ¢ | Vocal vibrato; each step up helped. 50 is the schema's maximum. |
| NoteDetector A440_TUNING | 440 → 441 | Per track: set it for every recording (`tuning.py`). Can't be a default. |
| KeyDetector ALGORITHM, ROLLING_WINDOW | Krumhansl, 20 → Scale Match, 50 s | Key 0.50 → 0.89. Krumhansl degrades as more notes are reported. 50 is the maximum. |
| ChordPredictor SCORE_THRESHOLD | 0.1 → 0.06 | It is a share of the histogram, so with ~13 notes a frame real 7ths fell under 0.1. 0.03 too low, 0.15 cost 0.13 of chord. |
| ChordPredictor ROLLING_WINDOW | 0.5 → 0.65 s | Small gain; 0.3 and 1.0 both worse. |

Tried and left at their defaults: every CQTProcessor setting (Hann, Blackman-Harris and Rectangle windows; 24 and 48
bins; filter scale 0.75; MIN_FREQ 50), PeakExtractor MAX_PEAKS (10 hurt, 20-24 no better), USE_INTERP_BINS and MIN_FREQ,
PresenceFilter PRESENCE_WINDOW (0.1-0.4).

Engine parameters: 4096 at 8 kHz scored 0.819, because the CQT silently drops everything below ~100 Hz when the frame
is shorter than ~0.9 s (a bin needs Q / f seconds; Q ≈ 51 at 36 bins/octave). 4096 at 4 kHz (the same 1.02 s) scored
0.843.

Before → after: sung melody exact 15% → 78%; bass exact 51% → 90%; chord root 54% → 81%; key E♭ major 50% → 86%;
notes per frame 2.2 → 12.8 (the score has 5-6).

## Why it stopped at ~0.85

1. **Harmonics.** Precision tops out at ~0.80. On the best run `diagnose.py` puts 35% of false notes down to 3rd
   harmonics of real notes (F over B♭, D over G: F4, D5 and F5 are the commonest false notes) and 7% to 5th harmonics.
   Every setting traded found notes for false ones. constantQ has no harmonic suppression; a stage that subtracts each
   strong note's harmonics (+12, +19, +24, +28 semitones on a log axis), strongest first, is the largest gain available.
2. **PeakExtractor isn't designed for a CQT**: 27% of false notes sit a semitone beside a real one (the E2, G♭2 and B1
   beside the bass). Measure prominence over ±1 semitone rather than ±1 bin, and "drop a peak within 1.5 semitones of a
   much louder one" instead of a hard minimum distance.
3. **Automatic tuning** from NoteDetector's average tuning error would let ERROR_THRESHOLD stay tight.
4. **ChordPredictor**: its threshold is a share, so the right value moves with note density; it can't name slash
   chords (A♭/B♭ scores 0.5-0.63 a bar); D♭9 reads as D♭maj7 60% of the time. Template matching would fix all three.
5. **Key**: a borrowed D♭ at 45-51 s tips Scale Match to A♭ major and then to F or C minor. Hysteresis would help.
6. **Event size**: the 50 s key window makes each analysis event ~51 KB (~1.6 MB/s while playing), twice the earlier
   768 KB/s budget. The key histogram is 83-94% of each event.

## What happened next

The user asked for the settings to become constantQ's defaults. They were declared with `BuiltInStage<T>({...})` in
`PipelineStore::BuiltInPipelines()`; ctest (109/109) and `smoke.ps1` passed, and a fresh constantQ with only A4 441 set
reproduced 0.8535 exactly. CLAUDE.md and CHANGELOG [Unreleased] describe them.

**A second track should start from these defaults** and check above all MAX_FREQ (song range), ERROR_THRESHOLD (vibrato)
and the chord threshold (note density), the three most likely to be specific to this recording.

## Recalibration with CQTHarmonicSuppressor (2026-11-24/25)

Two things had changed since the first run. constantQ gained `CQTHarmonicSuppressor` between CQTProcessor and
PeakExtractor. PeakExtractor was reworked: on a log axis it measures prominence down to the higher valley with a dB
parabola, every gate and score term is a ratio to the peak's local floor, and `MIN_SNR` became `MIN_SNR_DB`, with
constantQ's overlay at 0. The track, truth, grid and engine (8 kHz / 8192 / 64) were the same, and A4 stayed 441
(`tuning.py` said 442; 442 scored the same). The run took 58 iterations, stopping at the user's request, and found
best 0.861. Real-time playback of that config also scored 0.861. Runs 50-58 used 32 steps a round trip: that removed the ping timeouts but doubled the run time
(~205 s against ~105 s).

### What the suppressor does on this track

| Run | Config | Total | Melody | Precision | Chord | Key | n/f |
|---|---|---|---|---|---|---|---|
| 1 | constantQ defaults (suppressor at its defaults) | 0.752 | 0.683 | 0.655 | 0.725 | 0.878 | 11.1 |
| 2 | suppressor off (STRENGTH 0) | 0.852 | 0.904 | 0.752 | 0.750 | 0.873 | 16.1 |
| 7 | off + MIN_SNR_DB 3 | 0.857 | 0.900 | 0.770 | 0.769 | 0.877 | 15.2 |
| 26 | MIN_SNR_DB 3 + suppressor octaves No, HARMONICS 4, KEEP_DB 3, ROOT_DB 24, MATCH_CENTS 8 | 0.860 | 0.886 | 0.773 | 0.785 | 0.922 | 14.9 |
| 50 | 26 with KEEP_DB 6 (default), OCTAVE_HOLD 1.0, chord window 0.5 s | **0.861** | 0.884 | 0.773 | 0.792 | 0.924 | 14.9 |

- **At its defaults it removes the melody.** Melody exact fell 80% → 25% and other octave rose to 63%. With octaves
  on, a sung note an octave above a chord tone is "explained" and taken out, and so is a sung 5th over the chord's root
  (3rd harmonic). `SUPPRESS_OCTAVES No` alone gave 0.809, and every config with octaves on lost 0.015 or more.
- **The spike test can't tell a chord tone from a harmonic.** It credits harmonic n with the level at (n±1)·f, and in
  chordal music those are chord tones: the root's octaves and the 5th. Comparing run 7 with run 17 (the suppressor on),
  the melody lost is mostly C5 over an F2/F3/C4 voicing (82% → 63%) and F4 (94% → 79%).
- **The tuning tolerance is what spares the vocal.** At MIN_SNR_DB 3, MATCH_CENTS 30 → 15 → 8 raised melody
  0.863 → 0.878 → 0.886 and the total 0.851 → 0.858 → 0.860. Vibrato keeps a sung note off the exact harmonic, while an
  instrument's harmonic sits on it. At 5 the melody rose again (0.891), but chord and key fell, for 0.857.
- **It needs an SNR gate to do anything.** With MIN_SNR_DB 0, PeakExtractor fills its 16 slots every frame. A
  harmonic the suppressor only lowers is still a local maximum, and freed slots fill with low clutter (B1, E2, G♭2).
  Precision didn't move until a gate was set.
- **What it buys is labels, not notes.** Precision is the same as with it off at the same gate (0.773 vs 0.770). 3rd
  harmonics fell from 35% to 31% of false notes (F4 1729 → 1383, D5 1503 → 1137). Key rose 0.877 → 0.924 (E♭ major
  83% → 92% of frames) and chord 0.769 → 0.792, for 0.016 of melody. The net is +0.004.
- Every other suppressor setting sat on a plateau (0.855-0.8605): HARMONICS 2 or 7, KEEP_DB 0/3/6, ROOT_DB 18/24/30,
  STRENGTH 0.5.

### Other settings

- **PeakExtractor `MIN_SNR_DB`**: 0 → 3 dB (+0.005, with the suppressor off). 4.5 scored 0.852, 6 scored 0.851 and 10
  scored 0.821. The reworked gates trade melody for precision with F1 flat at ~0.85. `MIN_PROMINENCE` 0.6 or 1 and
  `SCORE_THRESHOLD` 0.05 scored within 0.002, with a better F1 (0.845-0.853) and fewer notes. They are the cleaner
  alternatives. `MAX_PEAKS` 12 cost 0.005 and 20 tied (more notes, lower precision). `MIN_PROMINENCE` 3,
  `SCORE_THRESHOLD` 0.2, `MIN_SEMITONE_DISTANCE` 1.0 and `MAX_FREQ` 1200 (key 0.84) were worse, and
  `MIN_SEMITONE_DISTANCE` 0.6 and A4 442 tied.
- **PresenceFilter `OCTAVE_HOLD`** 0.7 → 1.0 s (the schema's maximum) and **ChordPredictor `ROLLING_WINDOW`**
  0.65 → 0.5 s: +0.0001 each and +0.0004 together, within noise. The chord threshold stayed at 0.06 (0.05 and 0.08 were worse).
  `PRESENCE_WINDOW` 0.15 and 0.3, and `ERROR_THRESHOLD` 40, were worse. `MASK_ENABLED` only shapes the view, so it
  scored the same.
- Not revisited, for lack of runs: CQTProcessor (nothing beat its defaults last time) and the engine frame.

### Why it stops at ~0.86

The false notes are a third each: 3rd harmonics (31%), a semitone from a real note (30%) and unexplained (32%). The
commonest low ones, E2, G♭2 and B1, sit a semitone from the bass line; some are probably the record's bass fills, which
the PVG score doesn't have. The suppressor reaches only the 3rd harmonics, and only partly. Pipeline changes, by
expected gain:

1. **Model a harmonic's expected level from its own root**, not from (n±1)·f. For example, the root's level less a
   per-harmonic rolloff, or a template fitted to the series' unshared harmonics. That stops chord tones counting as
   evidence, so the 5th over the root survives with MATCH_CENTS wider than 8.
2. **Semitone leakage**: compare each peak with the peaks within ±1.5 semitones and drop one well below a louder
   neighbour, where today it only has to rise above its valley. This was also item 2 of the first run.
3. The ChordPredictor, key and event-size items above still apply.

## After the two fixes, and fewer notes (2026-11-25)

The user had both fixes above built: the suppressor now credits a harmonic from its own root (`ROLLOFF_DB`, dB an
octave, replacing the (n±1)·f envelope), and PeakExtractor drops a peak more than `NEIGHBOUR_DB` under another local
maximum within `NEIGHBOUR_SPAN` semitones (off by default). Runs 60-108 tested them, then the user asked for 10-12 notes
a frame (from ~15) at the same accuracy. Runs 50-59 above used the old rule, so runs from 60 on are not comparable with
them on the suppressor's settings.

| Run | Config | Total | Melody | Precision | Chord | Key | n/f |
|---|---|---|---|---|---|---|---|
| 50 | old rule, best before | 0.861 | 0.884 | 0.773 | 0.792 | 0.924 | 14.9 |
| 60 | run 50's settings, new rule (ROLLOFF_DB 6) | 0.856 | 0.882 | 0.769 | 0.784 | 0.904 | 14.9 |
| 67 | suppressor off | 0.857 | 0.900 | 0.770 | 0.766 | 0.877 | 15.5 |
| 79 | ROLLOFF_DB 12, NEIGHBOUR 2 st / 15 dB | **0.860** | 0.880 | 0.779 | 0.791 | 0.921 | 14.8 |
| 91 | 79 + MIN_PROMINENCE 1, NEIGHBOUR_DB 10 | 0.855 | 0.852 | 0.831 | 0.786 | 0.915 | 12.2 |
| 102 | 91 + MIN_SNR_DB 4.5 (best at 10-12 n/f) | 0.852 | 0.847 | 0.835 | 0.785 | 0.906 | 11.8 |

Real-time playback of run 102 scored 0.853 at 11.9 n/f. Its settings are in
`examples/how-deep-is-your-love/best-r102-fewer-notes.json`; `best.json` still holds run 50.

### What the fixes did

- **Root-based credit: no gain here.** At MATCH_CENTS 8 it reports almost the same notes as the old rule (melody exact
  78% either way); key and chord came out a little lower (0.904 against 0.924), within the noise of the key column.
  Every suppressor setting sat on 0.854-0.858: ROLLOFF_DB 3/6/9/12, KEEP_DB 3/6/9, ROOT_DB 12/18/24, HARMONICS 2/4/7,
  MATCH_CENTS 5. ROOT_DB no longer matters, as expected: a quiet root now predicts little.
- **MATCH_CENTS still can't widen.** 15 scored 0.849 and 30 0.832, with melody and chord falling as before, and ROLLOFF_DB
  18 with MATCH_CENTS 15 recovered the melody (0.888) but not the chord (0.770, 0.857). The sung notes lost at 30¢
  (C5 82% → 41%, F4 94% → 73% of frames) sit on the 3rd harmonic of a loud accompaniment note (F3, which is itself the
  bass's 2nd harmonic), so they are under the level even a root-based model predicts. Vibrato is still what spares them.
  `SUPPRESS_OCTAVES` Yes still cost 0.017.
- **Neighbour gate: small but real.** 2 semitones / 15 dB gave +0.003 (run 79, precision +0.005, key +0.02); 1.5 / 20
  gave +0.002. It is the cheapest way to cut notes: at 10 dB it removed E2, B1 and G♭2 (the leakage beside the bass)
  almost entirely, and false notes a semitone from a real one fell from 27% to 17%.

### Cutting notes per frame

Each lever from run 79 (0.860, 14.8 n/f), one at a time:

| Change | Total | n/f | Melody |
|---|---|---|---|
| NEIGHBOUR_DB 10 | 0.859 | 14.3 | 0.869 |
| SCORE_THRESHOLD 0.05 | 0.856 | 13.6 | 0.863 |
| MIN_PROMINENCE 1 | 0.854 | 12.6 | 0.860 |
| MIN_SNR_DB 6 | 0.848 | 12.2 | 0.853 |
| MAX_PEAKS 12 | 0.847 | 11.9 | 0.835 |
| SCORE_THRESHOLD 0.1 | 0.838 | 11.1 | 0.819 |
| MAX_PEAKS 10 | 0.835 | 10.0 | 0.803 |
| MIN_PROMINENCE 2 | 0.824 | 9.6 | 0.798 |

Every cut trades melody for precision; prominence and the neighbour gate do it most cheaply, MAX_PEAKS and
SCORE_THRESHOLD worst (they drop the vocal's low-scoring peaks first). Stacking prominence 1, the gate at 10 dB and
MIN_SNR_DB 4.5 reached 11.8 n/f for 0.008. Below ~11 the loss steepens (MAX_PEAKS 12 on top: 0.850 at 11.2;
prominence 1.25: 0.848 at 11.3). The chord threshold did not want to rise with fewer notes (0.07: −0.002, 0.08:
−0.006), and PRESENCE_WINDOW 0.15 brought back melody but also notes (12.5).

`MAX_FREQ` 850, just above the highest sung note, scored 0.864 (A5 and B♭5 are common false notes), but it follows this
song's range and isn't a candidate default.

On run 102 the false notes are now 3rd harmonics 42%, unexplained 34%, a semitone from a real note 17%, 5th harmonics 7%.
The 3rd harmonics are the next thing to fix, and the root-based rule does not reach them at the tolerance the vocal needs.

### Made constantQ's defaults, with Take On Me (2026-11-25)

After the second track, constantQ's defaults became R102 with NEIGHBOUR_SPAN 2.5 and a chord threshold of 0.07, the
values that suit both songs. `case-takeonme-constantq.md` has the table of where they disagreed. This track's own best
(run 50, `best.json`) and its 10-12-notes best (run 102, `best-r102-fewer-notes.json`) are unchanged.

### With the Key Gate (2026-11-28)

The shared defaults scored 0.848 here at 11.5 n/f (run 111), the first time this exact combination was run. With
`KeyGate` at 0 adjacent keys and `MIN_PROMINENCE` 0.9 it scored 0.858 at 10.9 n/f (run 129; 0.853 in real-time
playback). `case-takeonme-constantq.md` has both tracks' results.

### Chords chosen by template (2026-11-29)

ChordPredictor's `ALGORITHM` Templates, constantQ's since, took this track from 0.8580 to 0.8665 (run 141; chord
0.779 -> 0.822; real-time 0.865, run 142). `case-takeonme-constantq.md` has how it was chosen and both tracks' results.
