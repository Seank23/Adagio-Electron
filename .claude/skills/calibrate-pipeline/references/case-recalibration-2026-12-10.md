# constantQ recalibrated on four tracks under the F1 metric (2026-12-10)

The first campaign on the metric of 2026-12-10 (`metric.md`: notes = 0.70 × F1 of recall against an octave-aware
precision, another octave of a matched pitch class 0.5). The user's target was 6-9 notes a frame: fewer risks losing
chord extensions. Four tracks, each at its own A4 (HDIYL 441, TOM 437, ITL 437, Cariño 440), frame 8192, hop 64, ranked
by the mean of their totals with `scripts/multitrack/`. Cariño is chords only (notes 0.4, chord 0.5, key 0.1), so its
chord column carries more of the mean than the others'. 42 configs over 8 batches, built on the `neural-suppressor`
branch (constantQ unaffected by its stages).

## Result

| | Mean | HDIYL | TOM | ITL | Cariño | n/f |
|---|---|---|---|---|---|---|
| defaults | 0.7248 | 0.7637 | 0.7533 | 0.7266 | 0.6554 | 9.5 / 9.7 / 11.0 / 11.0 |
| **best (run 42)** | **0.7525** | 0.7823 | 0.7710 | 0.7600 | 0.6968 | 7.2 / 7.1 / 8.4 / 9.1 |
| best, real-time playback | 0.7530 | 0.783 | 0.772 | 0.761 | 0.696 | |
| best, A4 +1 / −1 Hz (before the chord stage) | 0.7476 / 0.7479 | | | | | |

Every track gains (+0.018 to +0.042). Precision rose 0.07-0.08 on each. Real time agrees with stepping within 0.001.
Configs: `examples/<track>/best-2026-12-10.json`.

## Settings, from constantQ's defaults

| Setting | Default → Best | Why |
|---|---|---|
| PeakExtractor `MAX_FREQ` | 2000 → 1000 Hz | +0.007 alone, the biggest single lever: the octave above 1 kHz is mostly false notes on every track. 800 cost melody, 1200 and 1500 lost 0.005-0.007. |
| KeyGate `ADJACENT_KEYS` | 1 → 0 | +0.005 alone, +0.004 with `MAX_FREQ`. What a neighbouring key lets through is mostly false, as on the first calibration. |
| PeakExtractor `NEIGHBOUR_DB` | 10 → 15 | +0.001. |
| CQTHarmonicSuppressor `ROLLOFF_DB` | 9 → 12 | At 9 the suppressor cost 0.005 against `STRENGTH` 0; at 12 it ties being off; 6 cost 0.010, 15 ties 12. |
| CQTHarmonicSuppressor `SUPPRESS_OCTAVES` | No → Yes | +0.003 at rolloff 12, and the notes a frame fall into the target: the octaves the metric now penalises. Costs HDIYL's exact melody (below). |
| PresenceFilter `OCTAVE_HOLD` | 1 → 0.5 s | +0.001. |
| PresenceFilter `PRESENCE_WINDOW` | 0.2 → 0.3 s | +0.001 (0.15 cost 0.002). |
| PeakExtractor `MIN_PROMINENCE` | 0.9 → 0.7 | +0.001 with the 0.3 s window. |
| ChordPredictor `ROLLING_WINDOW` / `BASS_BELOW` / `NOTE_COST` / `BASS_BONUS` | 0.5 s / 160 / 0.09 / 1 → 0.7 s / 200 / 0.06 / 1.5 | +0.004 mean, from Cariño (+0.017, its slow extended chords); every other track within 0.0015. Chosen from the offline grid (`chordgrid.py`, widened) as the best setting that costs no track more than 0.002; the grid's best mean (+0.005) cost TOM 0.008. Without Cariño the defaults are within 0.001 of the best. Engine matched the replay (0.7525 / 0.7524). |

Left alone: `MIN_SNR_DB` (4.5, 6, 8, 9, 11 all lost 0.001-0.014), suppressor `HARMONICS` 4, `ROOT_DB` 18, `KEEP_DB` 3,
`STRENGTH` 0.5, NoteDetector `ERROR_THRESHOLD` 35 (−0.003), KeyDetector `ROLLING_WINDOW` 30, `CHORD_ROOT_WEIGHT` 2,
`TONIC_MARGIN` 0.15 (all within ±0.001 in the mean, the tracks split).

## Before → after (run 1 → run 42)

| | HDIYL | TOM | ITL | Cariño |
|---|---|---|---|---|
| melody | 0.763 → 0.690 | 0.895 → 0.869 | 0.801 → 0.806 | |
| harmony | 0.844 → 0.853 | 0.797 → 0.770 | 0.833 → 0.822 | 0.765 → 0.770 |
| precision | 0.670 → 0.742 | 0.649 → 0.724 | 0.633 → 0.715 | 0.579 → 0.631 |
| chord | 0.816 → 0.831 | 0.779 → 0.788 | 0.800 → 0.794 | 0.633 → 0.693 |
| key | 0.912 → 0.920 | 0.805 → 0.723 | 0.683 → 0.688 | 0.752 → 0.732 |

## Why it stopped, and what is left

The note stages plateaued at batch 5 (every change within ±0.002), and the chord stage was gridded offline. In the
best run the false notes are still mostly 3rd harmonics on HDIYL (46%, then 37% unexplained) and unexplained on TOM
(58%, 3rd harmonics 23%): no threshold reaches them, which is the case for the learned suppressor this branch builds.

Caveats:
- **HDIYL's melody moves an octave.** With octaves suppressed, its exact melody fell from 60% to 37% outside the
  loose-octave bars, and the other octave rose to 45%. The truth's melody may be an octave high there (unconfirmed);
  if it is, this cost is the truth's, not the pipeline's.
- **The key column is noisy**: ±0.03 between configs that change nothing in the key stage, because a few notes tip
  Scale Match between a key and its relative. TOM's key fell 0.805 → 0.723 at the best settings. Read the key column
  across several runs, not one.
- `MAX_FREQ` 1000 suits these four melodies (all below ~1 kHz); a higher melody would want more.
- The user chose several of the current defaults (`MAX_FREQ` 2000, `ADJACENT_KEYS` 1, `ROLLOFF_DB` 9) for a wider range
  of tracks than these four. They are not changed here.

Campaign workspace (scratchpad, may be cleared): `campaign/constantQ/<track>/runs/` (log.jsonl, NNN.json frames),
`campaign/constantQ/chordgrid-39-39-39-39.json`.

## constantQLearned (the same day, one batch)

The pipeline the branch is working on. One batch on the four tracks, stopped there at the user's request, with the other
stages at constantQ's best above (`examples/<track>/best-learned-2026-12-10.json`). The neural suppressor's own settings
were left at its defaults (`MATCH_CENTS` 50, `ROOT_DB` 3, uncommitted), apart from `SUPPRESS_OCTAVES`.

| Config | Mean | HDIYL | TOM | ITL | Cariño | n/f |
|---|---|---|---|---|---|---|
| defaults | 0.742 | 0.776 | 0.765 | 0.755 | 0.671 | 9.3–10.1 |
| defaults, `STRENGTH` 0 (no suppression) | 0.723 | 0.762 | 0.761 | 0.721 | 0.648 | 10.3–12.4 |
| constantQ's best for the other stages | 0.758 | 0.789 | 0.771 | 0.769 | 0.702 | 7.7–9.8 |
| the same + `SUPPRESS_OCTAVES` Yes | **0.758** | 0.789 | 0.770 | 0.770 | 0.704 | 7.8–9.8 |

At its defaults the learned suppressor is worth +0.019 over none, and the learned pipeline beats constantQ's (0.742
against 0.725). With the other stages at their best it scores 0.758, against constantQ's calibrated 0.753. The gain is
recall, not precision: precision is lower than constantQ's best (0.691 mean against 0.703), but the melody is kept,
above all HDIYL's (0.788 against 0.690), whose octave constantQ's rule suppressor removed. Suppressing octaves
adds 0.0006, which is noise. The key column falls when it is on (0.828 → 0.766 at the defaults), as offline. The
suppressor's settings (`MASK_LOW`/`MASK_HIGH`, `ROOT_DB`, `MATCH_CENTS`, `HARMONICS`) have not been swept.

Workspace: `campaign/constantQLearned/<track>/runs/`.

## constantQLearned as shipped (2026-12-14)

Its built-in defaults since 907ff50 are the transfer above with `MAX_FREQ` 2000 (the user's floor for every
calibration run since this date: real high notes on other tracks) and the suppressor's own defaults (`SUPPRESS_OCTAVES`
Yes). One engine run per track, each at its A4, frame 8192, hop 64; workspace `campaign/constantQLearned/` in the
scratchpad.

| Config | Mean | HDIYL | TOM | ITL | Cariño | Key (mean) | n/f |
|---|---|---|---|---|---|---|---|
| defaults | **0.756** | 0.784 | 0.766 | 0.767 | 0.705 | 0.754 | 9.7 / 8.9 / 9.3 / 10.1 |
| defaults, `STRENGTH` 0 | 0.737 | 0.769 | 0.770 | 0.728 | 0.680 | 0.821 | 11.8 / 9.9 / 12.0 / 12.1 |

`MAX_FREQ` 2000 costs 0.002 against the 1000 run above (0.758). The suppressor is worth +0.019 in the mean, as at the
earlier defaults, and loses only on TOM (−0.004), all of it the key (0.914 → 0.714; its scale 0.952 → 0.803). On
Cariño the key column falls 0.812 → 0.691 while its scale rises 0.502 → 0.765: the same pattern as offline, where with the
scale right Scale Match named E♭ major or C minor rather than G minor (`NEURAL-SUPPRESSOR.md`, "Why the key drops";
not checked with `diagnose.py` on these runs).
