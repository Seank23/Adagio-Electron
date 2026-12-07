# A learned harmonic suppressor for constantQ: prototype

*2026-12-06. Offline prototype; no network code in the engine. Scripts: `.claude/skills/calibrate-pipeline/scripts/neural/`; models and
caches: `calibration/neural/` (untracked). It follows "Future work: a learned harmonic suppressor" in
`TRANSCRIPTION-PLAN.md`.*

## Result

A small network trained only on synthetic music, in `CQTHarmonicSuppressor`'s place, is more precise than the rule at the
same recall on all three calibration tracks, and names chords better. The key column gets worse. Basic Pitch used the same
way gains about half as much. Training on fuller mixes (`v2-dense`, below) is slightly better and is the current candidate;
the table here is the first network's. A fourth song, added after both networks and the mask range were fixed, confirms the
precision gain ("A held-out song").

Against today's defaults (mask range 0.05-0.3; two training seeds, v1 / v1-seed1):

| | Precision | False 3rd harmonics a frame | Melody | Harmony | Chord | Key | Total |
|---|---|---|---|---|---|---|---|
| HDIYL | +0.023 / +0.024 | 0.36 → 0.32 / 0.30 | +0.017 / +0.023 | +0.028 / +0.027 | +0.015 / +0.019 | −0.024 / −0.005 | +0.016 / +0.020 |
| TOM | +0.021 / +0.023 | 0.27 → 0.16 / 0.15 | +0.004 / +0.003 | −0.005 / −0.002 | +0.002 / +0.003 | −0.040 / −0.072 | +0.001 / −0.002 |
| Cariño | +0.028 / +0.027 | 0.53 → 0.31 / 0.32 | none in the truth | 0.000 / −0.001 | +0.022 / +0.016 | −0.087 / −0.065 | +0.006 / +0.005 |

Mean total 0.797 → 0.804 for both seeds. At equal recall the precision gain averages 0.028, just under the 0.03 the plan
asked for before building a stage.

## How it was measured

- **`cqsim.py`** is constantQ in Python, audio to chords. Against saved engine runs it shares 99.8-99.9% of notes and
  gives totals within 0.0002 on all three tracks. A variant takes seconds and needs no engine.
- **The total can't judge a suppressor.** It rewards recall, so no suppression at all scores 0.806, above the defaults'
  0.797. `frontier.py` sweeps the rule's `ROLLOFF_DB` into a curve and compares precision (dP) at the same recall.
- **HDIYL's melody** is an octave above the sung line in the truth. Recall in `frontier.py` uses the sung octave; the
  table above uses the truth as it stands. The truth is unchanged.

| Suppressor | Mean dP over the rule at equal recall |
|---|---|
| Basic Pitch contour, 0.1-0.2 | +0.014 |
| Basic Pitch note map, 0.1-0.2 | +0.017 |
| Our network, 0.05-0.3, either seed | +0.028 |

Masking every peak by Basic Pitch's salience, rather than only peaks at a harmonic of a lower one, also removes quiet
real notes and lowers the total at every threshold that did anything.

## The network

- **Input:** the engine's CQT, in dB under the loudest bin within 3 s, stacked at harmonics 1/3, 1/2 and 1-7, every 32 ms.
- **Output:** per bin, the share of it that is a fundamental. A peak at harmonic 3, 5, 6 or 7 of a lower peak is lowered
  toward its valleys: gone at 0.05, whole at 0.3. Octaves are left alone, as the rule does.
- **Size:** 136,769 parameters; 1.2-1.6 s a minute of audio on one CPU thread, 0.3 s on eight (PyTorch).
- **Training:** 12,000 six-second synthetic clips (`synth.py`), 17 minutes on the RTX 4090. No recordings, so no licensing
  question, and the calibration tracks were never trained on.
- **Context:** it looks 128 ms ahead and the level 3 s either side, so it suits a pass over the track at load, like
  `AnalysisService::Preprocess`. Live input would need a causal version.

## What isn't settled

1. **The key.** It drops on every track with both seeds: see "Why the key drops".
2. **One held-out song.** The mask range was compared on the first three tracks. *It's Too Late* is the only one it was
   not chosen on.
3. **PeakExtractor and later stages** still have values fitted around the rule.
4. **The synthetic mixes are thinner than records.** The first network's typical bin is 31-34 dB under the frame's peak,
   `--dense`'s 25-29, TOM's 15-24.
5. **Nobody has listened to it or watched it** in the app.

## Why the key drops

Investigated the same day with `keystudy.py`, `keydiag.py` and `keyfix.py`, on the engine with the delay fixed. Scale
Match, not the choice of major or minor, is what moves. Neighbouring scales differ by one note, so a trace of that note
decides between them, and 3rd and 5th harmonics lie on the sharp side of the circle of fifths: left in, they push the
choice toward the sharper scale. Suppressing them takes that push away. Feeding KeyDetector the network's notes with the
rule's chord roots gives most of the drop, the reverse little of it, so it comes from the notes.

| | Key credit, rule → v1 / seed 1 | Scale right, rule → v1 / seed 1 | Decided by |
|---|---|---|---|
| HDIYL | 0.912 → 0.890 / 0.905 | 0.912 → 0.890 / 0.905 | the first 15 s; level after that |
| TOM | 0.803 → 0.755 / 0.737 | 0.847 → 0.803 / 0.803 | G♯ against G, mostly in the first 15 s |
| Cariño | 0.740 → 0.651 / 0.668 | 0.620 → 0.779 / 0.774 | A♭ against A |

- **Cariño: the score, not the detection.** Nearly all the A notes the network removes are not in the score (1657 of
  1682), and 84% sat on a harmonic. The scale is right more often. But the truth gives G Minor full credit, and Scale
  Match names G minor only by misreading the scale as B♭ major; with the scale right it says E♭ Major or C Minor, worth
  half, until the mode is found.
- **TOM: a near tie, and a real cost.** The score has neither G♯ nor G in the first 8 s, so the opening is decided by
  strays. But 73% of the G♯ notes the network removes are in the score (as a pitch class, so some may still be harmonics
  of E an octave or two up). It removes about 14% of them: a chord's major 3rd is also its root's 5th harmonic.
- **The same tie shows without a network.** Taking the 23 ms delay out barely changes the notes or chords, but moves TOM's
  key from 0.948 to 0.803 with the rule. Differences of that size in TOM's key say little about a suppressor.
- **KeyDetector's settings don't fix it.** `TONIC_MARGIN` 0-0.3 and `MODE_WARM_UP` 15 or 30 s leave the network's mean key at
  0.75-0.78, against 0.79-0.82 for the rule.

The metric now reports the scale beside the key, with no weight in the total (`truth.json`'s `scale`).

## Second round: fuller mixes

The aim was to keep real notes that sit on another note's harmonic, such as TOM's G♯s. Two changes, apart and together:
`--dense` trains on more parts, louder drums and noise, and chord tones placed on harmonics 3, 5, 6 and 7 of a low note;
`--overlap 3` gives such notes up to four times the loss weight. All figures are with the delay fixed, mask range 0.05-0.3.

`overlap.py` ranks the notes found over another note's harmonic by the mask. AUC is the chance that a real one outranks a
false one (0.5 is guessing); kept is the mean share of their strength the mask leaves, across the three tracks.

| | AUC | Real / false kept | Mean dP | Mean precision | Mean total | TOM scale |
|---|---|---|---|---|---|---|
| Rule (defaults) | | | 0 | 0.857 | 0.791 | 0.847 |
| v1 / seed 1 | 0.702 / 0.705 | 0.59 / 0.31 | +0.025 / +0.026 | 0.879 / 0.880 | 0.798 / 0.799 | 0.803 / 0.803 |
| v2-overlap | 0.707 | 0.71 / 0.42 | +0.023 | 0.873 | 0.803 | 0.803 |
| **v2-dense / seed 1** | 0.729 / 0.729 | 0.70 / 0.38 | +0.027 / +0.028 | 0.878 / 0.879 | 0.803 / 0.803 | 0.803 / 0.803 |
| v2-both | 0.730 | 0.80 / 0.50 | +0.024 | 0.870 | 0.806 | 0.803 |

- **Fuller mixes help, a little.** Both seeds rank better on every track, and at v1's precision keep more (HDIYL's melody
  +0.038 over the rule against v1's +0.018 / +0.021). The gain over the rule at equal recall grows by only about 0.002.
- **The loss weight is mostly a threshold.** It keeps more real and false notes alike without ranking them better.
  `v2-both`'s higher total is largely the recall the total rewards. Not worth keeping.
- **TOM isn't fixed.** The G♯s in the score that the network removes go from 206 / 203 to 205 / 177, and the first 15 s
  still score 0.08 on key, against the rule's 0.24.
- AUC 0.73 is still weak. Whether more training data or a wider context would raise it hasn't been tried.

## A held-out song

*It's Too Late* (Carole King, whole track, 98 bars, A4 437) was transcribed on 2026-12-06, after the networks and the
0.05-0.3 range were fixed; nothing was adjusted for it. The figures are the replica's, which matches the engine's run of the
defaults (0.8074 against 0.8075; see the baselines below).

| | Total | Melody | Harmony | Precision | Chord | Key | False notes a frame | False 3rds | dP at equal recall |
|---|---|---|---|---|---|---|---|---|---|
| Rule (defaults) | 0.807 | 0.800 | 0.832 | 0.863 | 0.800 | 0.683 | 1.51 | 0.46 | 0 |
| v1 / seed 1 | 0.819 / 0.819 | 0.822 / 0.820 | 0.827 / 0.826 | 0.900 / 0.902 | 0.800 / 0.800 | 0.670 / 0.668 | 0.99 / 0.97 | 0.23 / 0.22 | +0.039 / +0.041 |
| **v2-dense / seed 1** | 0.824 / 0.824 | 0.828 / 0.829 | 0.835 / 0.836 | 0.905 / 0.904 | 0.799 / 0.799 | 0.676 / 0.670 | 0.98 / 0.99 | 0.25 / 0.25 | +0.044 / +0.043 |

- **The precision gain holds**, and is the largest of the four tracks. `v2-dense`'s overlap AUC is 0.785, also the highest.
  Every mask range `frontier.py` tries gains 0.036 or more with it.
- **Chords don't gain here**: level with the defaults, and 0.007 below the rule at equal recall. On the other three they
  gain 0.009-0.027.
- **The key is about level**, scored section by section (`keySections`, at the user's request): the vamps and verses are A Dorian,
  the chorus F major, the breaks F or C major and the end C major. Credit falls by 0.007 / 0.012 and the scale is right more
  often, 0.650 → 0.661 / 0.669. Scored against the sheet's A minor / C major throughout, as it first was, the key fell from
  0.407 to 0.312 / 0.303 and the totals were 0.780 → 0.787.
- A Minor earns full credit in the A Dorian sections, as G Minor does for Cariño's G Phrygian. At half credit there the key
  would be 0.590 → 0.599 / 0.598, so the sign of the small key difference depends on that choice.
- **Verse 2's scale is missed by every suppressor**: the 50 s window still holds the chorus. Most of its credit is for A Minor.
- Over all four tracks `v2-dense`'s mean dP is +0.031 / +0.032, and its mean total 0.808 against the rule's 0.795.

Means printed by the scripts now cover four tracks; the tables above this section are for the first three.

## The 23 ms delay

`AnalysisService::Preprocess` left in the KFR resampler's delay, 1024 source samples. Fixed on 2026-12-06. The tables under
Result and How it was measured are from before the fix (`ADAGIO_OLD_DELAY=1` reproduces them). After it, offline: the
defaults go from a mean of 0.797 to 0.791, all of it TOM's key, and the network scores 0.798 / 0.799, with the same gains
in precision (+0.015 to +0.029) and chords (+0.011 to +0.020). (Cariño's MP3 also decodes 2257 samples late,
which shifts playback equally.)

The fixed engine, run once on each track at the defaults (hop 64, A4 441 / 437 / 440 / 437), is the new baseline. Frames and logs
are in `calibration/baselines/2026-12-06-delay-fixed/` (untracked).

| Engine | Total | Melody | Harmony | Precision | Chord | Key | Scale | Replica's total |
|---|---|---|---|---|---|---|---|---|
| HDIYL | 0.8279 | 0.763 | 0.844 | 0.878 | 0.816 | 0.912 | 0.912 | 0.8277 |
| TOM | 0.8409 | 0.895 | 0.797 | 0.883 | 0.779 | 0.806 | 0.849 | 0.8407 |
| Cariño | 0.7047 | none | 0.765 | 0.811 | 0.633 | 0.752 | 0.621 | 0.7038 |
| It's Too Late | 0.8075 | 0.801 | 0.833 | 0.863 | 0.800 | 0.683 | 0.650 | 0.8074 |
| Mean, first three | 0.7912 | | | | | | | 0.7907 |
| Mean, all four | 0.7953 | | | | | | | 0.7949 |

The replica's notes agree with the first three runs at F1 0.996-0.997 (*It's Too Late* 0.998), slightly below the 0.998-0.999 from before the fix; why hasn't
been looked into. Its largest miss in a column is Cariño's key, 0.740 against the engine's 0.752, so a key difference of
about 0.01 there is within its error.

## Rerunning

From `scripts/neural/`, with `calibration/.venv/Scripts/python`:

    cqsim.py hdiyl RUN.json         check the replica against an engine run (--no-modes for one from before modes,
                                    ADAGIO_OLD_DELAY=1 for one from before the delay fix)
    salience.py                     check Basic Pitch's alignment
    separate_notes.py               how well salience tells real notes from false
    mask.py, harmonic_mask.py       the Basic Pitch sweeps
    net.py NAME [--seed N] [--dense] [--overlap W]    train, one at a time: three at once fill 24 GB and stall
    overlap.py NAME ...             real against false notes on another note's harmonic
    frontier.py NAME ...            against the rule at equal recall
    keystudy.py, keydiag.py, keyfix.py NAME ...    the key
    compare.py NAME[:lo-hi] ...     every column against the defaults, and the CPU cost
