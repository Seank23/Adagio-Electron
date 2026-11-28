# Case study: constantQ on Take On Me (2026-11-25)

The second track, a check on which How Deep Is Your Love (HDIYL) values carry over. It started from HDIYL-R102, the
user's 10-12-notes-a-frame configuration, and kept that note budget. 31 engine runs.

## Setup

- `TakeOnMe_Analysis.wav`: the first 68.7 s of the record, 44.1 kHz. `TakeOnMe_Transcription.pdf`: Musicnotes
  piano/vocal/guitar, A major, "Fast", 43 bars to the To Coda. Both untracked in the repo root.
- **Form:** the Bm9 pad intro (1-8), the synth riff (9-12) played twice, its variant (13-16), verse 1 (17-28), and the
  chorus to "in a day or two" (29-43): 47 recorded bars at ~167 BPM, bar 1 at 0.116 s.
- **The vocal sounds an octave below the written line.** The written E6 of "two" sounds E5. The verse and chorus agree
  on `inspect_audio.py`. Sung notes (bars 17-43) are shifted −12 in truth.json; the riff and the piano sound as written.
- **A4 ≈ 438.5** (tuning.py, −6 ¢), but 437 scored best. That is the intro's key, not tuning (see below).
- **grid.py's bass agreement was weak** (0.122 against 0.114). Constant C2/D♭2 energy, probably the kick, fills the low
  register. The riff's F♯5-D5-B4 and the vocal line up eighth by eighth on `inspect_audio.py`, so the grid is right.
- The bar-finder in `render_score.py` found 41 bars, not 43: it mis-split the first two pages' systems. Those were read
  from crops of a 6× render instead.

## Results

| Run | Config | Total | Melody | Harmony | Precision | Chord | Key | n/f |
|---|---|---|---|---|---|---|---|---|
| 1 | constantQ's built-in values, A4 438.5 | 0.812 | 0.940 | 0.912 | 0.692 | 0.645 | 0.806 | 15.6 |
| 5 | HDIYL-R79 (the dense HDIYL best) | 0.811 | 0.939 | 0.910 | 0.691 | 0.642 | 0.805 | 15.5 |
| 2 | HDIYL-R102, A4 438.5 | 0.833 | 0.922 | 0.854 | 0.815 | 0.717 | 0.791 | 11.1 |
| 3 | HDIYL-R102, A4 437 | 0.837 | 0.922 | 0.851 | 0.808 | 0.707 | 0.872 | 11.1 |
| 11 | 3 + NEIGHBOUR_SPAN 2.5 | 0.842 | 0.918 | 0.845 | 0.814 | 0.715 | 0.916 | 10.9 |
| **14** | 11 + chord SCORE_THRESHOLD 0.08 | **0.845** | 0.918 | 0.845 | 0.814 | 0.731 | 0.916 | 10.9 |

Real-time playback of run 14 scored 0.842. Its settings are in `examples/take-on-me/best.json`.

## What carried over from HDIYL, and what didn't

- **HDIYL-R102 carried over well**: +0.02 over constantQ's built-in values at 30% fewer notes, from precision (0.69 →
  0.82) and chord (0.65 → 0.72). The note-budget settings (MIN_PROMINENCE 1, MIN_SNR_DB 4.5, the neighbour gate) did
  as much here, halving the low-register clutter.
- **Song-specific, as the HDIYL case predicted:** the chord threshold (0.08 here, 0.06 there; 0.07 costs 0.002 on HDIYL
  and nothing here) and A4. MAX_FREQ 1000 happens to suit both (riff to B5, 988 Hz; the sung line to E5).
  ERROR_THRESHOLD 40 cost 0.013 here too.
- **The suppressor does nothing on this track.** ROLLOFF_DB 6/12, MATCH_CENTS 8/15 and HARMONICS 4/7 all scored
  0.841-0.842. Only 13% of false notes are 3rd harmonics (HDIYL: 31-42%): the synths and the voice are thin in
  harmonics, and the clutter is in the bass register.
- **The neighbour gate's span** wants 2.5 semitones here (+0.005). On HDIYL 2.5 costs 0.002 (runs 91 and 104, both
  at MIN_SNR_DB 3).
- **MIN_SNR_DB 3.5** (run 26) scored 0.846 at 11.2 n/f, within noise of run 14 and with more notes, so run 14 stands.
- Krumhansl key: 0.379 (Scale Match 0.916). Key window 20 s, chord window 0.4/0.8 s, OCTAVE_HOLD 0.5,
  MIN_SEMITONE_DISTANCE 1.0, MAX_PEAKS 14 and looser gates (MIN_PROMINENCE 0.6/0.8, NEIGHBOUR_DB 15) were all equal or
  worse.

## Why it stops at ~0.845

1. **The bass register.** Bass exact is 48%, another octave 39%. Where the sheet's left hand has D2, C♯2 and E2, the
   reference CQT and the pipeline both hear D3, C♯3 and E3, under constant C2/D♭2 energy. Either the record's synth bass
   sits an octave above the piano reduction or its fundamental is buried under the kick. The truth keeps the sheet's
   octave. Over half the false notes are unexplained low notes (B♭1, C2, F2, A♭2, G2), likely the drums. A
   percussive-energy gate, or a stage that tells a pitched bass from a kick (harmonics present or not), is the fix.
2. **The intro.** Recorded bars 1-4 score harmony 0.3-0.7 and chord 0.3-0.7: the record carries the melody's A4/C♯5
   over a faint B-D-F♯ pad, so the chord stage names A where the chart says Bm9. The key in the first 13 s tips between
   F♯ minor/A major and G major/B minor with A4 (437 against 438.5), which moves the key column by 0.13. That is the
   whole of A4's effect.
3. **Chord labels** add extensions (Aadd9 for A, Dmaj9 for Dmaj7, D6/9 for D6). The threshold trade-off is the same as
   on HDIYL: a template match would fix it.

## The shared defaults (2026-11-25)

The user then asked for the settings that best fit both songs as constantQ's defaults. They are HDIYL-R102 with the
neighbour span at 2.5 and the chord threshold at 0.07; on each setting where the songs disagreed, this is the value
whose combined score was highest:

| Setting | HDIYL | Take On Me | Default |
|---|---|---|---|
| `NEIGHBOUR_SPAN` | 2 (2.5: −0.002) | 2.5 (2: −0.005) | 2.5 |
| ChordPredictor `SCORE_THRESHOLD` | 0.06 (0.07: −0.001, 0.08: −0.005) | 0.08 (0.07: −0.0005, 0.06: −0.003) | 0.07 |
| `MIN_SNR_DB` | 3 (4.5: −0.003, and 0.4 fewer n/f) | 3.5 (4.5: −0.001) | 4.5, for the note budget |
| `ROLLOFF_DB` | 12 (3/6/9 within 0.003) | 6 and 12 tied | 12 |

Take On Me scores 0.845 at these settings (run 16, A4 437). HDIYL had not been run with this exact combination when they
were made defaults; expect ~0.849-0.852 at A4 441. Since only constantQ uses CQTHarmonicSuppressor, its stage defaults
became the calibrated values (HARMONICS 4, MATCH_CENTS 8, ROLLOFF_DB 12, KEEP_DB 6, ROOT_DB 24, SUPPRESS_OCTAVES No);
the shared stages' values are overlaid in `PipelineStore::BuiltInPipelines()`. At ROLLOFF_DB 12 a synthetic 1/k tone's
3rd harmonic is lowered only ~2.6 dB, so the engine's pipeline tests on 1/k tones set ROLLOFF_DB 6.
