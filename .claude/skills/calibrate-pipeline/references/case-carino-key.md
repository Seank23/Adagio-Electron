# Cariño (The Marías): the key only, a first pass (2026-12-04)

The first modal recording, and the first track without a transcription. The user hears it as mostly G Phrygian, and
MusicAnalyser agrees. Only the key could be scored, so this pass measures KeyDetector, not the pipeline. A transcription
drafted by machine (stems, pitch tracking, the user correcting it by ear) is the planned next step. Nothing was changed
in the engine.

## Setup

- `calibration/The Marias - Carino.mp3`: the whole 4:18 of the record, a 48 kHz MP3, which the engine reads.
  `examples/carino/` has the workspace: calibration.json, a key-only truth.json, and a grid with one "bar" a second.
- **Truth: the key only.** Adagio names only major and minor keys. The user chose the credit: G Minor (the tonic)
  scores 1, and E♭ Major and C Minor (G Phrygian's exact notes, the wrong tonic) 0.5. Only the metric's key column
  means anything. Precision reads 0 in every frame because the truth has no notes, so the total is meaningless.
- **A4 440.** The whole mix measures +3 ¢ and the most prominent line −1.3 ¢. A4 441 lowers constantQ's key column
  from 0.609 to 0.581.
- The 4 Dec defaults (`ROLLOFF_DB` 9, `CHORD_ROOT_WEIGHT` 1), frame 8192, hop 64. A run takes about 8 minutes. On the
  long track about half of all attempts hit "Ping timeout" and were retried; one config needed a separate batch.
- **Exact replay.** KeyDetector runs before KeyGate, so a run with `ADJACENT_KEYS` 3 reports exactly the notes
  KeyDetector sees. Its accumulators can then be rebuilt frame by frame, with each chord root taken from the defaults
  run one frame late (ChordPredictor runs after KeyDetector). The replay matched the engine's key on 100% of frames on
  all three tracks (hps on Cariño: 99.9%). The two calibration tracks got a run like this at the 4 Dec defaults
  (keystudy run 13 constantQ, run 3 hps).

## The engine on Cariño

| Pipeline, setting | Key column | Tonic G | G Phrygian's scale | Most named |
|---|---|---|---|---|
| constantQ defaults (Scale Match, 50 s, roots 1) | 0.609 | 29% | 65% | C Minor 44%, G Minor 29%, E♭ Major 21%, B♭ Major 7% |
| constantQ, Krumhansl | 0.867 (0.963 after 30 s) | 87% | 0% | G Minor 87%, B♭ Major 11% |
| hps defaults | 0.434 | 8% | 71% | C Minor 57%, B♭ Major 21%, E♭ Major 14%, G Minor 8% |

**Scale Match can't name G here when it reads the scale right.** It names one of the relative pair of the scale it
finds, which for G Phrygian's notes (E♭ major's) is E♭ Major or C Minor. It names G Minor only when it reads the scale as
B♭ major, which happens when A beats A♭. So all of its G Minor credit comes from misreading the scale.

**G is clearly the tonal centre of the notes.** In the 50 s histogram after 30 s, G has 0.228, B♭ 0.143 and F 0.141.
The Phrygian ♭2 is weak, though: A♭ 0.039 against A 0.024, and A leads in 27% of frames. The chord roots favour C
(0.26) and E♭ (0.24) over G (0.18). The tonic G is plain in the notes; the mode is decided by a faint degree.

## Rules replayed on all three tracks (key column)

**constantQ**, 50 s window unless marked:

| Rule | HDIYL | TOM | Cariño | Mean | Cariño named G Phrygian |
|---|---|---|---|---|---|
| Scale Match, roots 1 (the default) | 0.913 | 0.969 | 0.609 | **0.830** | — |
| Scale Match, roots 0 | 0.898 | 0.851 | 0.641 | 0.797 | — |
| Scale Match, roots 1, 20 s | 0.727 | 0.928 | 0.593 | 0.749 | — |
| Krumhansl, roots 1 | 0.813 | 0.480 | 0.870 | 0.721 | — |
| Krumhansl, roots 0 | 0.813 | 0.466 | 0.818 | 0.699 | — |
| six tonics by tonic + ½ fifth + ½ third (the mode study's step) | 0.683 | 0.327 | **0.963** | 0.657 | 65% |
| default, but another of the six tonics if it scores 30% higher | 0.950 | 0.658 | 0.805 | 0.804 | 39% |
| the same at 50% higher | 0.959 | 0.833 | 0.702 | **0.831** | 18% |
| Krumhansl's tonic, Scale Match's scale for the mode | 0.813 | 0.480 | 0.870 | 0.721 | 63% |

**hps:**

| Rule | HDIYL | TOM | Cariño | Mean |
|---|---|---|---|---|
| Scale Match, roots 1 (the default) | 0.911 | 0.654 | 0.434 | 0.666 |
| Scale Match, roots 0 | 0.911 | 0.650 | 0.564 | **0.708** |
| Krumhansl, roots 0 | 0.843 | 0.390 | 0.692 | 0.642 |
| six tonics by tonic + ½ fifth + ½ third | 0.823 | 0.269 | 0.835 | 0.642 |

What it shows:
- **No rule beats the default across the three tracks on constantQ.** The rules that win Cariño (Krumhansl; the mode
  study's six-tonic step, which finds G on 96% of frames and G Phrygian on 65%) lose Take On Me, whose chart spends
  more beats on B minor than on A. Only switching tonic when another is 50% ahead ties the mean, by trading 0.136 of
  TOM for 0.093 of Cariño and 0.046 of HDIYL.
- **On hps the chord roots cost Cariño 0.130** and gain TOM 0.004. When hps reads the scale as B♭ major, its B♭ roots
  (0.20) push G Minor over to B♭ Major. `CHORD_ROOT_WEIGHT` 0 in hps's overlay would raise its three-track mean from
  0.666 to 0.708. That rests on one track: the user's decision.
- **Longer windows help Cariño under every rule** (10, 20, 50 s). A 5 s hold before a key change lowered the
  three-track mean under every rule.
- **Mode detection works on a modal track and fails on pop.** A mode stage needs a cue that separates Cariño's G from
  TOM's B. The tonic + fifth + third weight doesn't do that.

## The mode study's next steps on Cariño (same day)

- **Cariño changes scale in places.** In Adagio's notes, the first minute and 150–180 s hold almost no A♭ (0.2–0.8% of
  the histogram) and about 4% A: B♭ major's notes, so G Aeolian there. Everywhere else they hold E♭ major's notes (A♭
  4–6%, A under 2%). Scale Match reads B♭ major in exactly those stretches. Check this by ear before the transcription:
  a truth that marks those sections G Aeolian would score them differently.
- **A mode stage works once it has the right tonic.** It tests the third, then each deciding degree against its plain
  alternative, and needs the rival at 1.5 times the plain degree and 2% of the histogram. Around G it names G
  Phrygian on 65% of Cariño's frames after 30 s (hps 72%). That is 77–100% outside the A stretches and 0–50% inside
  them. Both major tracks read Ionian on 100% of frames. At a ratio of 1.25, HDIYL's D♭9 makes 6% of its frames
  Mixolydian.
- **The tonic is what's missing.** No cue tried points at the right tonic on all three tracks:
  - The notes and tonic + fifth + third point at G on Cariño and A on TOM, but HDIYL's notes favour B♭ over E♭.
  - Chord roots and bass (notes at E3 and below) favour B over A on TOM, and E♭ or C over G on Cariño.
  - The lowest note in each frame leans the right way in all three means but scored 0.49 as a rule. On hps the lowest
    note is mostly the ghost below each note.
  - End to end (a tonic step, then the mode stage), the default names G Phrygian on no frames. The six-tonic step does
    so on 57%, but TOM's tonic is right on only 31%. Switching tonic only when another is 50% ahead gets 17%.
- **Hann against Hamming** (`CQTProcessor` `WINDOW`, at the 4 Dec defaults):
  - The total moved from 0.833 to 0.828 on HDIYL and from 0.861 to 0.860 on TOM. Harmony fell 0.009–0.018, precision
    rose 0.003–0.008, and notes a frame fell by 0.2–0.6.
  - The key moved from 0.913 to 0.909 on HDIYL, stayed at 0.969 on TOM, and moved from 0.609 to 0.603 on Cariño.
  - Cariño's A (0.024 → 0.023) and Phrygian readings are unchanged: no sign there of the side peak that moves F♯2
    onto A2.
- **A scale switch that weighs how long a rival has led.** Each rival's relative lead over the current scale is summed
  over time (a CUSUM), and the scale switches when the sum reaches θ share-seconds.
  - On constantQ, θ 0.03 raised the key mean from 0.830 to 0.843: HDIYL went from 0.913 to 0.942 and Cariño from 0.609
    to 0.616. Larger θ held the first scale too long.
  - hps lost at every small θ. From 0.5 up it held TOM's opening scale (0.654 → 0.892), which happens to be right. That
    is luck, not a rule.
- **Long tracks and ping timeouts.** On this 4:18 track, 64 or 32 steps a round trip failed about half the time with
  "1011 Ping timeout". A reader thread that answers pings while events are parsed didn't help. 8 steps a round trip
  went through on the first try, in 33 minutes instead of 8–12.

## The tonic in constantQ: the recommendation (same day, with Hann)

Asked for the best way to find the tonic in constantQ, the pipeline development now focuses on. Replayed offline on the
Hann runs (keystudy constantQ run 15 and 14 for each pop track, Cariño constantQ runs 6 and 5): exact for today's
step; the other rules reuse today's chord roots. "Tonic after 30 s" is the share of frames whose tonic is right after
30 s; "Phrygian" is Cariño's frames where the tonic step and the mode stage (1.5, 0.02) name G Phrygian.

| Tonic step | HDIYL | TOM | Cariño | Mean | Tonic after 30 s | Phrygian |
|---|---|---|---|---|---|---|
| today: relative pair + chord roots | 0.909 | 0.969 | 0.603 | 0.827 | 92 / 100 / 28% | 0% |
| six tonics by t+5+3 | 0.689 | 0.328 | 0.960 | 0.659 | 38 / 55 / 100% | 57% |
| today's, then another 20% ahead after 30 s | 0.862 | 0.768 | 0.829 | 0.820 | 82 / 64 / 79% | 43% |
| **today's, then another 30% ahead after 30 s** | 0.903 | 0.925 | 0.781 | **0.870** | 90 / 92 / 68% | 34% |
| today's, then another 50% ahead after 30 s | 0.909 | 0.969 | 0.693 | 0.857 | 92 / 100 / 48% | 17% |
| another 30% ahead, no warm-up | 0.952 | 0.699 | 0.781 | 0.811 | 90 / 92 / 68% | 34% |

The recommendation, written into the mode study's `#cqt-tonic`:
- Keep Scale Match's scale and its relative-pair choice with chord roots.
- From 30 s after the first note (the 50 s window's τ is 16.7 s), let another of the scale's six tonics take over only
  when its tonic + ½ fifth + ½ third beats the pair's answer by 30%. Two `KeyDetector` settings: margin (0 = today) and
  warm-up.
- `MakeKeySignature` derives the scale from tonic and Major/Minor, so the key must then carry Scale Match's scale, or
  KeyGate gates the wrong notes. The mode stage writes `ModeName` (sent as `mode`; the UI doesn't read it).
- Then the mode stage around that tonic at ratio 1.5, floor 0.02.

Caveats: one modal recording sets the margin (G leads E♭ by 29% on t+5+3; HDIYL's E♭ leads B♭ by 1.7%). With Hamming
a 45 s warm-up scored 0.892, but the pop tracks are 60–69 s excerpts that it mostly covers. The scale CUSUM's best θ
moved with the window: 0.03 with Hamming (0.830 → 0.843), 0.05–0.1 with Hann (0.827 → 0.839–0.840), where 0.03 loses.
None of it is built or measured in the engine.

## Chords from a lead sheet (2026-12-04/05)

The user found a lead sheet (`calibration/The Marias - Carino - Chords.pdf`, chords only; its Csus9 is Bb/C, the user's
correction). `examples/carino/truth.json` and `grid.json` now hold it; the key-only pair is in `examples/carino/key-only/`.

- **Form, from the recording** (bass and chroma per beat, then a chord/chroma agreement score over offsets and bar
  lengths, which peaked at the grid): a steady 114.0 bpm, 2.1053 s a bar, bar 1 at 0.22 s. 117 recorded bars: 1-8,
  9-16 twice, 17-58 as written, 59-62 in three bars on its first pass (60-62), 63-66, 59-66, 67-74 twice (the first
  without bass), then the 67-74 loop vamped to 4:06; the fade after is not scored. librosa's beats are unusable here:
  it inserted short beats at 16 s and 67 s, a beat's phase shift each.
- **One likely chart error:** score bar 49 reads Ebmaj7, but the record plays G then G♭ (the Gm7 → F#m turnaround).
  Left as written.
- **Weights:** no melody or bass, so `truth.json` carries its own (`weights`, read by `metric.py`): chord 0.5,
  harmony 0.25 (chord-tone coverage), precision 0.15 (against chord tones, so it is understated by the melody's
  passing notes), key 0.1. These totals don't compare with the other tracks'.
- **Key credit** also reads the key's `modal` name, which `adagio.py` now records: G Phrygian 1, as G Minor.

| Run (constantQ, A4 440) | Total | Harmony | Precision | Chord | Key | n/f |
|---|---|---|---|---|---|---|
| key pass run 5 (Hann, before modes), rescored | 0.691 | 0.764 | 0.813 | 0.634 | 0.608 | 11.0 |
| today's defaults (Hann, modes) | **0.705** | 0.764 | 0.813 | 0.634 | **0.753** | 11.0 |
| + MIN_SNR_DB 4.5 | 0.703 | 0.802 | 0.800 | 0.635 | 0.655 | 12.4 |
| + MIN_SNR_DB 10 | 0.674 | 0.671 | 0.826 | 0.603 | 0.801 | 8.5 |
| + MAX_FREQ 1000 (05 Dec) | 0.700 | 0.734 | 0.825 | 0.634 | 0.751 | 9.4 |
| + ADJACENT_KEYS 0 | 0.706 | 0.749 | 0.828 | 0.640 | 0.749 | 10.7 |
| + ROLLOFF_DB 12 | **0.709** | 0.782 | 0.801 | 0.626 | **0.801** | 11.7 |
| + MIN_PROMINENCE 1.2 | 0.703 | 0.754 | 0.814 | 0.633 | 0.766 | 10.7 |

- **Modes work in the engine:** the key column rose from 0.608 to 0.753 at the same notes; nothing else moved.
- **SNR:** more notes buy chord-tone coverage but not the chord, and pull the key off G Phrygian; fewer notes cost
  the chord 0.031. 7 dB stands.
- **Chords missed most** (defaults): Fm9, the commonest chord, is named Fsus2 most often (17%); G7(b9) as AbmM7 (wrong
  root); Bb13 as Bb6; F#m, two beats long, as Gm.
- **ChordPredictor replayed** (`chordgrid` functions, chord column on HDIYL/TOM run 14 and Cariño run 5): defaults
  0.812 / 0.785 / 0.634, mean 0.744. Cariño's slow harmony (2.1 s bars) wants a longer window and a lower cost: a 1.0 s
  window gives it 0.674 but costs TOM 0.058; cost 0.06 gives 0.662 and costs the pop tracks 0.025-0.030. The best mean,
  window 0.7, cost 0.06, bass bonus 2, bass line 200 Hz, hold 0, is 0.753 (Cariño +0.033, TOM +0.003, HDIYL −0.009):
  a trade by tempo, not a clear win. Nothing changed.
- **The other four of `b02.json`** (run 5 Dec, after the harness fix): every one is within 0.004 of the defaults,
  inside the noise of a chart-only metric. MAX_FREQ 1000 drops 1.6 notes a frame (the octave above 1 kHz) and loses
  only harmony: the chords don't need that octave here, as on the pop tracks. ADJACENT_KEYS 0 lifts the chord most
  (+0.006) and precision, as on the two pop tracks. ROLLOFF_DB 12 (the 1 Dec value) lets more notes through, which
  buys harmony and the key (+0.048, toward G Phrygian) and costs the chord 0.008 and precision. MIN_PROMINENCE 1.2
  barely moves anything. Nothing points away from the defaults on this track; the chord column is ChordPredictor's
  (above), not peak picking's.
- **Run time:** at 64 steps a round trip three of four attempts used to drop, and `ADAGIO_STEP_BATCH=16` took 23-28
  minutes a run. After the harness fix of 5 Dec (SKILL.md's pitfalls) the same configs take 64-111 s, first try.

## Not done

Melody and bass are unscored: that needs the machine-drafted transcription. Real-time playback was not run. The
replay scripts (`keyreplay.py`, `rules3.py`) are in the session's scratchpad, not in the skill.
