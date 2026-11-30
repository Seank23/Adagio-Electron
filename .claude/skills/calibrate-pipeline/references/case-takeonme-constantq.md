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

## Recalibrated with the Key Gate, both tracks (2026-11-28)

`KeyGate` (after KeyDetector) holds back a note outside the detected key and its `ADJACENT_KEYS` neighbours on the
circle of fifths until it has sounded for `OUT_OF_KEY_HOLD`. It was added because 38-53% of the false notes on both
tracks were out of key and mostly under 0.3 s, against 0-3% of real notes. Runs 32-61 here and 110-139 on HDIYL (A4 437
and 441), scored on both tracks and ranked by their mean:

| Config | Take On Me | HDIYL | Mean | n/f (TOM / HDIYL) |
|---|---|---|---|---|
| The 2026-11-25 defaults, gate off (`ADJACENT_KEYS` 3) | 0.845 | 0.848 | 0.846 | 10.9 / 11.5 |
| Gate at its stage defaults (1 adjacent key, 0.3 s) | 0.859 | 0.852 | 0.856 | 10.2 / 11.0 |
| 2 adjacent keys | 0.848 | 0.849 | 0.849 | 10.7 / 11.3 |
| **0 adjacent keys** | 0.864 | 0.856 | 0.860 | 9.8 / 10.7 |
| **0 adjacent keys + `MIN_PROMINENCE` 0.9** | **0.866** | **0.858** | **0.862** | 10.3 / 10.9 |
| 0 adjacent keys + `MIN_PROMINENCE` 0.8 + `MIN_SNR_DB` 3.5 | 0.863 | 0.862 | 0.862 | 11.1 / 11.4 |

- The gain is precision (TOM 0.81 → 0.89, HDIYL 0.84 → 0.89) and, on TOM, chord (0.729 → 0.743). Melody and harmony
  hardly move: the gate removes clutter, not real notes. HDIYL's melody loses 0.004, mostly D held back in the 7% of
  frames whose key reads F minor.
- **0 adjacent keys beat 1 on both tracks** at every setting tried (by 0.005 at `MIN_PROMINENCE` 0.9). What 1 lets
  through is mostly false (TOM's G2 and D♯5 under A major); a real chromatic note that lasts still shows, 0.3 s late.
- **The hold hardly matters**: 0.2, 0.3 and 0.5 s are within 0.002 on the mean, and the tracks disagree on the direction.
- **The gate pays for looser peak picking.** With it, `MIN_PROMINENCE` 0.9 adds 0.002 at about the same note count;
  without it, 0.9 scores the same as 1.0 (0.847 mean). `MIN_SNR_DB` 3-3.5, `PRESENCE_WINDOW` 0.15 and the chord
  threshold (HDIYL 0.06, TOM 0.08, as before) each moved the mean by about 0.001: a plateau.
- **A wrong key doesn't undo it.** At A4 +1 Hz TOM's key falls from 0.918 to 0.791 (the intro tips to another key), and
  the gate at 0 still scores 0.852 against 0.834 with it off. HDIYL at 442: 0.857 against 0.848.
- Real-time playback of the recommended set: TOM 0.867 (run 61), HDIYL 0.853 (run 139).
- What's left is in key: TOM's unexplained low notes (A♭2, B1, D♭2: the drums) are 60% of its false notes, and HDIYL's
  3rd harmonics (F4 and F5 over B♭) are 56% of its own. Neither is the gate's to fix.

The user made the recommended set constantQ's defaults the same day: `ADJACENT_KEYS` 0 is `KeyGate`'s stage default
(only constantQ has the stage), and `MIN_PROMINENCE` 0.9 is in constantQ's PeakExtractor overlay. A fresh pipeline with
only A4 set reproduced both runs exactly (TOM run 62: 0.8655; HDIYL run 140: 0.8580).


## Chords chosen by template, both tracks (2026-11-29)

After the Key Gate, the chord column cost more of the total than anything but HDIYL's melody (TOM 0.053, HDIYL 0.044).
ChordPredictor's Rotations put every class over its threshold into every candidate, which differed only in the root,
so each stray class became a bracketed extension ("Abm7b5 (b9)"). Removing every false note from its input would have
been worth +0.014 here and +0.010 on HDIYL (oracle, replayed with `scripts/chordsim.py`).

The new `ALGORITHM` Templates scores every quality the stage names, on every root, by its classes' share of the
histogram less `NOTE_COST` apiece, plus `BASS_PRIOR` x the cost for a root that is the window's strongest class below
`BASS_BELOW`, and `CHORD_HOLD` x the cost for last frame's chord. It was chosen offline, by replaying the stage on the
saved notes of runs 62 and 140 (the stage is last, so a replay is exact), over 936 configurations:

- **The bass prior is what makes it work.** Without it HDIYL lost 0.005-0.008; with 0.5-1 x the cost, costs from 0.07
  to 0.12 gained on both tracks whatever the hold. The pick (cost 0.09, prior 1, hold 0.25, bass below MIDI 52) sits
  in the middle of that plateau. Weighting by presence instead of score was best on HDIYL alone and cost TOM 0.017.
- **It held on eight more saved runs** (gate off, A4 +1 Hz, denser peak picking, the pre-gate defaults): +0.006 to
  +0.011 on each.
- **The gain is mostly the root**: right on 81% of frames here (was 74%) and 86% on HDIYL (was 80%); the Jaccard
  part rose only 0.005-0.015. Names come out plain (A, Abmaj7, Gm7 for Aadd9, Abmaj9, Gm7 (11)), but the 5th's 3rd
  harmonic still makes some add9s.

Built as a stage option the same day, with the bass line at 160 Hz (between Eb3 and E3 at either track's tuning), and
made constantQ's: the template settings are stage defaults, and constantQ overlays only `ALGORITHM`. The engine
reproduced the replay exactly, and the replica's Templates agreed with it on every frame:

| | Rotations (runs 62, 140) | Templates (runs 63, 141) | Real-time (runs 64, 142) |
|---|---|---|---|
| Take On Me | 0.8655 (chord 0.735) | **0.8736** (chord 0.775) | 0.873 |
| How Deep Is Your Love | 0.8580 (chord 0.779) | **0.8665** (chord 0.822) | 0.865 |

The note columns are unchanged (the stage feeds nothing), so the gain is the chord column's alone.
