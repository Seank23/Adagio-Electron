# The metric: scoring a run against the transcription

`scripts/metric.py` scores every analysis frame against what the score says is sounding at that moment, then averages
each component over the frames. The total is a weighted sum in [0, 1]. On the first track a perfect run scored 0.99
and an empty run 0. It was designed for the user's brief to "prioritise note matches based on both the melody notes and
chord notes playing at that point". Change it if a different brief calls for it (see the end).

## Components

| Part | Weight | Per frame | Why |
|---|---|---|---|
| notes | 0.70 | The F1 (harmonic mean) of recall and precision, each averaged over the frames first. | A weighted sum let recall buy the total: reporting more notes always paid (below). The F1 falls once the extra notes are mostly false: on the four tracks, past 6.6-9.2 notes a frame. |
| ↳ recall | in notes | melody 0.6 and harmony 0.4 of it, over the parts the truth has (harmony alone on a chord chart). | |
| ↳ melody | in recall | Each melody note sounding through all of [t − 0.10, t] is in the frame: exact MIDI 1.0, other octave 0.5 (1.0 in `looseOctaveBars`). Mean over required notes; frames with none, and `soloBars`, are skipped. | The melody is what a listener checks first. The 100 ms hold stops a note being required before the pipeline could have seen it (PresenceFilter alone holds back ~0.2 s windows). Half credit for the octave: the pitch class is right, which is what the key and chords use. |
| ↳ harmony | in recall | Half the bass note(s) (exact 1.0, other octave 0.5), half the share of the chart chord's pitch classes found. Just the chord share where no bass note is sounding. | The bass anchors the chord; chord-tone coverage rewards hearing the accompaniment, not only the top line. |
| ↳ precision | in notes | Share of the frame's notes that are right, against anything sounding within [t − 0.30, t + 0.05]: a melody or bass note's exact MIDI (any octave of the melody in `looseOctaveBars`), or the first note of a chord tone's pitch class not already matched, 1; another octave of a pitch class already matched, 0.5 (`DOUBLED_CREDIT`); anything else 0. Not scored in `soloBars`. | The window allows release tails, the chord window's lag and the frame's centring. The chart doesn't voice its chords, so the first note of a chord tone counts in any octave. A doubling is often real (a piano's root under the bass) but octaves and 3rd harmonics of chord tones are most of the false notes, and a pitch-class test passed every one in full: half credit splits the difference (the user's choice, 2026-12-10). |
| chord | 0.20 | Top predicted chord: 0.5 if its root is the chart chord's (either note of a slash chord) + 0.5 × Jaccard of the two pitch-class sets; best over the chart chords within the same window. | Partial credit separates "Ebmaj7 for Eb" (good) from "Gm for Eb" (shares tones, wrong root) from nonsense. |
| key | 0.10 | The credit `truth.json` gives the detected key's name (tonic 1.0, relative 0.5), from the bar's `keySections` entry where the song changes key. | The key is one label for the whole track, so it gets the least weight per frame, but a key that flips mid-song is visible here. |
| pcPrecision | 0 | The precision before 2026-12-10: share of notes whose pitch class is allowed, in any octave. Reported only. | For comparison with older runs. |
| scale | 0 | Share of frames whose key is drawn from `truth.json`'s `scale` (a key and its relative share one). Reported only, where the truth gives a scale. | Added 2026-12-06: on Cariño the key column fell while the detected scale got better, because G Minor earns full credit but Scale Match reaches it only through B♭ major's scale. |

Frames outside the grid (before bar 1, after the last bar) are ignored. `notesPerFrame` (n/f) is reported alongside, with
no weight: the metric itself decides how many notes pay.

A `truth.json` `weights` map overrides any of `notes`, `chord`, `key`, and `recall` (`{"melody": …, "harmony": …}`).

## Why the notes are an F1 (2026-12-10)

Until 2026-12-10 the notes were a weighted sum, melody 0.30 + harmony 0.20 + precision 0.20, with precision tested by
pitch class alone. The best runs reported 10-15 notes a frame against the score's 5-6. Keeping only each frame's
top-k notes by the engine's note score, on the four delay-fixed constantQ baselines (`calibration/baselines/2026-12-06-delay-fixed`):

| | best n/f, old | all notes vs best, old | best n/f, doubling 0.5 (current) | all notes vs best | best n/f, doubling 0 | all notes vs best |
|---|---|---|---|---|---|---|
| How Deep Is Your Love | 9.5 (all) | 0 | 7.5 | −0.001 | 4.9 | −0.038 |
| Take On Me | 9.7 (all) | 0 | 6.6 | −0.009 | 3.9 | −0.068 |
| It's Too Late | 10.9 (all) | 0 | 7.7 | −0.004 | 5.0 | −0.057 |
| Cariño (chords only) | 11.0 (all) | 0 | 9.2 | −0.002 | 5.9 | −0.024 |

The old precision fell only from 0.95 to 0.88 between 1 and 10 notes a frame: the extra notes were octaves and
harmonics of chord tones, whose pitch classes it allowed. With no credit for a doubling, precision falls from 0.79 to 0.42 over
the same range; with half credit, from 0.87 to 0.65. Raising the old precision's weight alone (0.35, recall 0.35) still
put the best at every note. The F1 was first built with no credit for a doubling (best at 4-6 notes a frame); the
user moved it to half the same day, since real doublings shouldn't cost that much, and confirmed 6-9 notes a frame as the right amount: fewer risks losing
chord extensions. At half the metric still turns down
past ~7-9 notes a frame, but gently: a run that reports every note loses under 0.01.

**Scores from before 2026-12-10 don't compare with later ones.** The baselines went 0.828 → 0.764 (HDIYL), 0.841 →
0.753 (TOM), 0.808 → 0.727 (ITL), 0.705 → 0.655 (Cariño). `rescore.py` recomputes a campaign's saved runs.

## Reading the numbers

- **n/f against the score's polyphony.** Past ~7-9 notes a frame a run pays a little in precision; between two runs
  within ~0.005, prefer the one with fewer notes, and check what the extra notes are with `diagnose.py`.
- **Precision is approximate for doublings.** The chart can't say whether a second octave of a chord tone is played or
  a harmonic, so it earns half either way. Compare runs, don't read precision as an absolute false-note rate.
- **Label-only stages leave the note components untouched.** Sweeping KeyDetector or ChordPredictor gives identical
  melody/harmony/precision, so only the chord and key columns move. Use that to check that a run did what you meant.
- **A plateau shows in the components first.** When precision stops rising while melody and harmony trade against it,
  settings have run out: find out what the false notes are (`diagnose.py`) before spending more runs.
- **Per-bar breakdown** (`metric.py runs/NNN.json`): a bar that scores badly under every configuration is more likely a
  transcription or alignment error than a pipeline one.

## Changing it

The frames of every run are saved (`runs/NNN.json`), so the metric, the truth and the grid can all change mid-campaign:
`rescore.py` recomputes every run's score. Change it when the brief differs:
- **Chords only** (a chord-chart tool): raise chord to ~0.5 and notes to ~0.4 (recall is then harmony alone).
- **Melody only** (a tuner, a transcription aid): recall melody 1.0, and score precision against the melody alone.
- **Instrumental tracks**: the melody is the lead instrument's line. Leave the octave rule as it is.
- **A slower or faster pipeline** (longer presence windows, a longer chord window): widen `MELODY_HOLD` and `TOLERANCE`
  in `metric.py` to match its latency, or it is penalised for lag it is designed to have.

Keep the weights fixed within a campaign. Write the weights you used into the report, since scores from different
weightings aren't comparable.
