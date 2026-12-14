---
name: calibrate-pipeline
description: Calibrate an Adagio analysis pipeline's settings (constantQ, hps or a new one) against a sheet-music transcription of a recording. Transcribe the score into ground truth, align it to the audio, drive the real engine over its socket frame by frame, score every frame with a melody- and chord-weighted metric, and sweep settings, biggest levers first, until a target or iteration cap. Then report the best settings with reasons and the pipeline fixes the plateau points to, and optionally make them the pipeline's built-in defaults. Use this whenever the user wants to tune, calibrate, fit, benchmark or evaluate pipeline or stage settings or defaults on a real song, PDF score, MIDI or chord chart; to measure how accurate Adagio's notes, chords or key are on a track; to compare pipelines on real music; or to repeat the How Deep Is Your Love calibration on another track or algorithm. Use it even when the user doesn't say "calibrate".
---

# Calibrating an analysis pipeline against a transcription

The first calibration (constantQ on 60 s of *How Deep Is Your Love*, 2026-11-23) took the pipeline from 0.531 to 0.853
on this skill's metric in 100 engine runs, and became constantQ's built-in defaults. This skill is that session's method
and harness, generalised. `references/case-hdiyl-constantq.md` has what it found, and `references/case-takeonme-constantq.md`
which of those values carried over to a second track; read both before planning a new run.
`references/case-hps-partialtracking.md` calibrates hps on both tracks at once, ranked by their mean (2026-11-30), with
the helpers for that (`scripts/multitrack/`). It also covers partialTracking, which scored lowest of the three and was
removed on 2026-12-01. `references/case-defaults-2026-12-01.md` scores the defaults the user chose that day for a wider
range of tracks (constantQ the default, at 0.846 against its calibrated 0.870 here), and in its last section the 9 dB
rolloff and KeyDetector chord roots of 2026-12-04 (0.847), then the Hann CQT window (0.844): start a new run from those numbers.
`references/case-recalibration-2026-12-10.md` recalibrates constantQ on all four tracks under the F1 metric of
2026-12-10 (0.725 → 0.753 mean, 7-9 notes a frame): start a new run on that metric from there.
`references/case-carino-key.md` covers a track with no transcription: *Cariño*, a modal recording (G Phrygian), with
the key scored alone and KeyDetector replayed exactly offline (2026-12-04).

`$SKILL` below is this skill's directory, and `$W` is the workspace for one track.

## What you need

- **The recording** (WAV) and **the ground truth**: usually a PDF score with a chord chart (piano/vocal/guitar). A MIDI
  file or a chord chart works too: write `truth.json` from it directly.
- **The goal**: which pipeline, the target score (the first brief: 90%) and the iteration cap (100). If the user has
  not said, use those and say so.
- **A Release engine built from the current source**: `cmake --build engine/build --config Release`. Not
  `app/engine-bin`, which is only refreshed by `npm run build` and is often stale.
- **Port 9001 free.** Every run starts its own engine on it, so close Adagio first, and never run two batches at once.
  The scripts refuse to start if the port is taken.
- **Python with `$SKILL/scripts/requirements.txt`.** The system Python lacks websocket-client. Make a venv in the
  scratchpad: `python -m venv <scratch>/calib-venv && <scratch>/calib-venv/Scripts/python -m pip install -q -r
  $SKILL/scripts/requirements.txt`. Use that interpreter for every script below (written `$PY` below; not the Windows `py` launcher, which runs the system Python).

## The workspace

Make one per track in the scratchpad (runs are 2-8 MB of frames each; don't put them in the repo):

```
$W/calibration.json   {"wav": "D:/.../Track.wav", "pipeline": "constantQ",
                       "engine": {"sampleRate": 8000, "frameLength": 8192, "hopSize": 64}}
$W/truth.json         the transcription (step 2)
$W/grid.json          the alignment (step 3)
$W/runs/              log.jsonl, NNN.json frames, the engine's scratch pipelines.json, engine.log
```

Every script takes `--work $W`; file arguments are resolved against the workspace. A relative `wav` is tried against
the workspace, then the repo root. The engine runs with `--pipelines=$W/runs/pipelines.json`, so the user's own
`%APPDATA%\Adagio\pipelines.json` is never touched. To rerun a track, copy its `$SKILL/examples/<track>/*` into `$W`:
`how-deep-is-your-love` (needs `HowDeepIsYourLove_Analysis.wav` in the repo's `calibration/` folder) or `take-on-me`
(`calibration/TakeOnMe_Analysis.wav`),
or `its-too-late` (`calibration/ItsTooLate_Analysis.wav`, the MP3 decoded to WAV; A4 437, key scored by section; engine baseline 0.808).

The scratchpad can be cleared, and this skill is committed in the repo, so what must survive goes back into the skill:

- `examples/<track>/`: truth.json, grid.json, best.json, and a calibration.json whose `wav` is repo-relative.
- `references/case-<track>-<pipeline>.md`: the setup, progression, final settings with reasons, and why it stopped,
  like the HDIYL case.
- Anything learned that applies to every track goes into this file or `references/`.

Never commit the recording or the score PDF (copyrighted, and large). The note-by-note `truth.json` transcribes the
song too, so mention that before the user pushes it anywhere public. Commit only when the user asks.

## Steps

### 1. Set up and read the pipeline
`$PY $SKILL/scripts/schema.py --work $W` lists every stage's settings as the engine reports them: value, range or
options, unit, and which are per-track. Plan from this, not from the stage headers: a built-in pipeline can override its
stages' defaults (`BuiltInStage<T>({...})` in `PipelineStore::BuiltInPipelines()`). Note any setting whose range looks
too narrow; on the first track two of the best values sat at the schema's maximum.

### 2. Transcribe the score → truth.json
Follow `references/transcription.md`. In short: `render_score.py` crops every bar to an image; read them one at a time;
record chords, melody and bass per bar; work out the **form** (which score bar each recorded bar plays; repeats are
common) and any bars the record plays in another octave. Count the bars yourself: the user's count and the PDF's can
differ for good reasons (26 vs 22 on the first track).

### 3. Align it → grid.json
`$PY $SKILL/scripts/grid.py --work $W --bpm <sheet tempo>`. Check that the winning downbeat beats the runner-up clearly.
Then `$PY $SKILL/scripts/inspect_audio.py 1-2,9 --work $W` for a few bars from each section: the truth's melody and bass
should be among what a reference CQT hears. Fix the transcription now. Every run scored against a wrong truth is wasted.

### 4. Tuning
`$PY $SKILL/scripts/tuning.py --work $W` estimates A4. Records are often several cents off 440, and NoteDetector then
rejects in-tune notes. A4 is per track (`"persistent": false`): every config carries `"a4"`, and it can never be a
pipeline default.

### 5. Baseline
Run the pipeline's defaults twice, with A4 440 and with the estimate:

```
echo '[{"name": "defaults"}, {"name": "defaults + A4 441", "a4": 441}]' > $W/b01.json
$PY $SKILL/scripts/iterate.py b01.json --work $W        (run in the background: ~⅓ × track length per config, plus scoring)
```

`$PY $SKILL/scripts/metric.py runs/001.json --work $W` gives the per-bar breakdown, and `diagnose.py` explains it (step 7).

### 6. Sweep, biggest levers first
Coordinate descent from the current best: vary one setting (or a pair that interacts) at a time, keep what improves,
and revisit earlier settings when later ones change the picture. `sweep.py` writes the batches:

```
$PY $SKILL/scripts/sweep.py best --vary PeakExtractor.SCORE_THRESHOLD=0,0.05,0.1 --vary PeakExtractor.MIN_PROMINENCE=0.3,0.75 --grid -o b02.json --work $W
$PY $SKILL/scripts/iterate.py b02.json --work $W
$PY $SKILL/scripts/summary.py --work $W                  (running best starred; --top 10)
```

The base can be `best`, an iteration number, or a config file; runs are named `B<n> + KEY value`, so the log records
what changed from what. Batches of 4-10 configs, one at a time, in the background; read the result before choosing the
next batch, because the best next step depends on which components moved.

The order that worked, and why:
1. **Global confounders**: engine frame (the CQT needs ≥ ~0.9 s or it loses everything below ~100 Hz) and A4. These
   distort every other comparison.
2. **What gets through peak picking.** On constantQ, PeakExtractor `SCORE_THRESHOLD` × `MIN_PROMINENCE`, swept
   jointly, moved the score 0.53 → 0.80. Everything downstream works on what this stage passes. For `hps` it is the same
   stage after the HPS downsampler.
3. **Label stages** (KeyDetector algorithm and window, ChordPredictor's cost and bass bonus). Only the chord and key
   columns move, but their best values depend on how many notes come through: settle peak picking first. On hps at its
   defaults' 1.7 notes a frame, a 50 s Scale Match key took HDIYL's key column from 0.62 to 0.08; at 14 notes it was
   worth +0.03. Tune the chord stage offline (step 7) on the final runs.
4. **Note acceptance**: NoteDetector `ERROR_THRESHOLD` (vibrato), PeakExtractor `MAX_FREQ`, `MIN_SEMITONE_DISTANCE`,
   `MIN_SNR_DB`, `MAX_PEAKS`. **`MAX_FREQ` never goes below 2000 Hz** (the user's rule, 2026-12-14): many tracks have
   real notes above 1 kHz, and the calibration tracks, whose melodies all stop below it, reward a cut that loses them
   elsewhere. Sweep it only upward, and set 2000 in any older config that has less (the `best-*-2026-12-10.json` files
   have 1000).
5. **Smoothing over time**: PresenceFilter window and octave hold.
6. **Back to the chord stage**, offline on the best runs (step 7). Its note cost is a share of the pitch-class histogram,
   so its best value moves with the note count.
7. **The spectrum stage last** (CQT window, bins per octave, filter scale; FFT window, HPS harmonics). On the first track
   nothing beat constantQ's. A new window can move peak picking's best gate (partialTracking's dropped a dB under
   Blackman-Harris, where with the Hamming window that had cost 0.008): revisit the gate after the window.

**More than one track**: run every config on each track (each at its own A4) and rank by the mean. `scripts/multitrack/`
has the helpers (`campaign.json` names the tracks; `pair.py`, `both.py`, `mk.py`, and `chordgrid.py` for the chord stage).
A setting the tracks split on (hps's `HARMONICS` 3: TOM +0.030, HDIYL −0.008) goes by the mean, and says so in the report.

A stage that shapes the spectrum before peak picking (constantQ's `CQTHarmonicSuppressor`) shows nothing while peak
picking has no gate: a peak it only lowers is still a local maximum, and the slots it frees fill with clutter. Sweep it
with `MIN_SNR_DB` set. Compare it with the stage off (`STRENGTH` 0) at the same gate.

**When the user wants fewer notes per frame** (the best constantQ runs report ~15 against the score's 5-6), every cut
trades melody for precision. On the first track the cheapest were PeakExtractor's neighbour gate (`NEIGHBOUR_SPAN` 2,
`NEIGHBOUR_DB` 10-15: it takes the leakage beside strong notes) and `MIN_PROMINENCE` ~1, then `MIN_SNR_DB`. `MAX_PEAKS`
and `SCORE_THRESHOLD` cost most, as they drop the vocal's low-scoring peaks first. 14.8 → 11.8 notes cost 0.008 on the metric before 2026-12-10, which rewarded density; on the current one such a cut costs less, and below ~7 notes a frame it starts to cost again.

**After adding a stage that drops notes later in the pipeline** (constantQ's `KeyGate`), sweep it first, then loosen
peak picking again: it frees note budget. On both tracks the gate was worth +0.014, and `MIN_PROMINENCE` 0.9, which
scored the same as 1.0 without it, then added 0.002. A stage that trusts a label (the key) also needs a run where the
label is wrong: A4 ±1 Hz flips Take On Me's intro key, which is a cheap way to get one. Measure such a stage again at
the final settings: on hps's defaults, which pass under two notes a frame, the gate was worth nothing; at the final
settings, +0.007.

**`MAX_PEAKS` is hps's note budget.** Its other gates either starve it or barely cut: at 12 notes a frame it lost 0.017,
where constantQ lost 0.008 for the same cut.

**A stage default is shared by every pipeline.** Before moving one, replay or rerun it on the other pipelines' runs:
hps's best chord values (bass bonus 2.5, bass line 127 Hz) cost constantQ 0.003-0.007, so they belong in hps's overlay.

### 7. When it plateaus, diagnose before sweeping more
A plateau is the best of the last ~15 runs within ~0.002 of the overall best (`summary.py` prints both). Then:
- `$PY $SKILL/scripts/diagnose.py runs/NNN.json --work $W`: melody and bass hit/miss; the false notes and what explains
  them (a 3rd/5th harmonic of a real note, or leakage a semitone beside one); each chart chord's predicted names; keys.
  On the first track's best run: 3rd harmonics 35%, semitone leakage 27%, 5th harmonics 7%. No threshold removes those,
  so they point to pipeline changes.
- Per-bar scores (`metric.py`) plus `inspect_audio.py` on the worst bars: a bar bad under every config is usually a
  truth or grid error. Fix it and run `rescore.py`, which rescores all saved runs.
- When precision is stuck while melody and harmony trade against it, the limit is in the pipeline, not its settings.
  Use the remaining iterations to confirm robustness (A4 ±1 Hz, engine frame and hop, neighbouring values) rather than
  micro-steps, and write the pipeline fixes into the report.
- A change to the chord stage, its settings, its input or its logic, needs no engine run to measure: `chordsim.py`
  replays ChordPredictor on a run's saved notes (it matched the engine's top chord on 100% of frames on all three
  pipelines; `--set KEY=VALUE` replays other settings) and takes a weight per note. The template algorithm came from a
  replay like this (+0.008 on both constantQ tracks). Write the variant against it, score it with `metric.py`'s
  `score_frames`, and port it to C++ only once it wins on every track. On the two constantQ tracks the chord column cost
  0.044-0.053 of the total, as much as melody. To grid its settings, `multitrack/chordgrid.py` replays it vectorised and
  rescores only the chord column: 1,000+ settings on two tracks in ~3 minutes.

### 8. Stop and verify
Stop at the target, at the cap, or on a plateau once the robustness checks are done. Then run
`$PY $SKILL/scripts/realtime.py best --work $W`, which plays the track at volume 0 and scores the live 32 ms events the
UI gets. It should land within ~0.01 of the stepped score (0.847 against 0.853 on the first track).

### 9. Report
Use this structure, in prose and tables:
1. **Headline**: best score, baseline, iterations, whether the target was met, and the real-time score.
2. **Ground truth and alignment**: bar mapping, tuning, any arrangement differences (octave, repeats).
3. **The metric**: the weights table from `references/metric.md`, plus what a perfect and an empty run score.
4. **Recommended settings**: Setting | Default → Best | Why (what it fixes, what neighbouring values did). Then the
   settings tried and left alone, and the engine parameters.
5. **Before → after**: melody exact, bass exact, chord root, key, notes per frame.
6. **Why it stopped, and fixes**: what `diagnose.py` showed and the pipeline changes that would address it, ordered by
   expected gain.
7. **Caveats**: one track (which settings are most song-specific), note density against the score, event size or CPU
   costs.
Give the full paths of the log, the frames and the final config.

### 10. Making the result a pipeline's defaults (only when asked)
- Declare them in `PipelineStore::BuiltInPipelines()` with `BuiltInStage<T>({ .KEY = value })`. Designated initialisers
  must follow the `TSettings` struct's declaration order. A value equal to the stage default is dropped (`IsSameValue`),
  and a `"persistent": false` key (A4) is refused, which would fail ctest's `BuiltInStageNames` check (`warnings.empty()`).
  Add a one-line comment saying what the values were calibrated against.
- Rebuild Release. Run `ctest --test-dir engine/build -C Release` and `pwsh engine/tests/smoke.ps1`.
- Some unit tests run a built-in pipeline on synthetic tones (`AnalysisRegressionTests`'s `BuiltInPipeline`), so its
  defaults are pinned there too. Before changing a test, find which value breaks it: revert one at a time in a
  temporary test case (`pipeline->SetSetting`).
  - A test that compares against stages built by hand needs the pipeline's values. Read them from its schema, and hold
    the schema in a local first, because a range-for over `GetSchemaJson().at(...)` dangles.
  - Give a case the calibrated values break its own `doctest::should_fail()` test that says why, so the rest of the
    original test keeps guarding.
  - A pipeline-switch test pinned `ERROR_THRESHOLD` when hps was calibrated.
- Verify: rerun `iterate.py` with a config holding only `"a4"`. A fresh pipeline must reproduce the best run's score
  exactly.
- Update CLAUDE.md's pipeline paragraph and CHANGELOG `[Unreleased]`. Say that `app/engine-bin` is stale until
  `npm run build`. Don't commit unless asked.

## Pitfalls that cost time on the first run

- **"Ping timeout" looks like a corrupt message.** The engine pings every second and drops a client that hasn't read for
  about a second (close code 1011). Scoring between runs does exactly that. `iterate.py` reconnects before every run, and
  `adagio.py` turns a close frame into a `ConnectionError`; it is not an engine bug.
- **Runs used to be slow and to drop (fixed 2026-12-05).** Two causes, both in the client. Without the optional
  `wsaccel` package, websocket-client validated every text frame's UTF-8 in pure Python (~5 ms for a 60 KB event,
  ten times the `json.loads`), so the client fell behind real time and, late in a long track, more than a second
  behind the engine's ping. `adagio.py` now connects with `skip_utf8_validation=True`. And stepFrames went out in
  rounds of 64: a late analysis event (up to ~95 KB, mostly `keyHistogram`) doesn't fit the engine's socket buffer in
  one write, IXWebSocket leaves the rest to its connection thread, and that wake-up is sometimes missed, so the last
  event of a round waited for the 1 s poll timeout (half the rounds stalled ~0.8 s). `step_all` now keeps 64 in flight,
  sending one as each reply returns, so another send always flushes the tail. Cariño (4:19) went from 23–28 minutes
  at 16 a round trip to 104 s, and Take On Me from ~120 s to 24 s, with no drops. `iterate.py` still retries a dropped
  run on a fresh engine and skips a config that fails three times; `ADAGIO_STEP_BATCH` sets the window.
- **`restorePipelineDefaults` resets A4 too**, so `apply()` sets A4 last, and every config that wants it must carry it.
- **Label-stage sweeps don't change the note columns.** If they do, something else changed.
- **Notes per frame are not a goal.** Since 2026-12-10 the notes component is an F1 against an octave-aware precision
  (another octave of a matched pitch class earns half), so extra notes pay only if they are mostly real, and past
  ~7-9 a frame they cost a little (`references/metric.md`); before it, reporting more always paid.
  Scores from before that date don't compare with later ones: `rescore.py` an old campaign before comparing. Say in
  the report what the best run reports against the score's note count.
- **Song-specific settings**: `MAX_FREQ` follows the melody's range (but never below 2000 Hz, step 6) and `ERROR_THRESHOLD` the singer's vibrato. Before
  making one track's values defaults, say which ones another track would most likely move, and offer to check a
  second track.
- **Longer key windows enlarge every analysis event** (the key histogram rides in it): 50 s made events ~51 KB,
  ~1.6 MB/s. Mention it when recommending one.
- **Windows console**: the scripts force UTF-8 stdout for flats and the cents sign; a script of your own needs
  `PYTHONIOENCODING=utf-8`.
- **A chord chart alone** (no melody or bass): give `truth.json` a `weights` map (Cariño's: notes 0.4, chord 0.5,
  key 0.1; recall is then harmony alone) and say so, since its totals don't compare with other tracks'. `grid.py` needs a bass line:
  without one, place the bars from a steady tempo and check the offset against the chart's chords (`references/case-carino-key.md`).
- **Modes**: frames record the key's `modal` name, and the key column credits it if `truth.json`'s `key` lists it
  (`"G Phrygian": 1.0`).
- **Runs take time** (~⅓ of the track's length at hop 64, plus scoring). Budget the cap accordingly, run batches in the background,
  and do the transcription and diagnosis while they run.

## Scripts

| Script | Does |
|---|---|
| `render_score.py PDF OUT` | page images and one upscaled image per bar |
| `grid.py` | beat grid aligned to the truth's bass line → grid.json |
| `inspect_audio.py BARS` | truth beside a reference CQT, per eighth |
| `tuning.py` | A4 estimate |
| `schema.py` | the pipeline's stages and settings from the engine |
| `sweep.py BASE --vary ...` | batch files varying a base config |
| `iterate.py BATCH` | run a batch through the engine, score, log |
| `summary.py` | progress, running best, `--top`, `--best-out` |
| `metric.py FRAMES` | score one run, per-bar breakdown |
| `diagnose.py FRAMES` | where the score is lost; what the false notes are |
| `rescore.py` | rescore every saved run after fixing truth/grid/metric |
| `chordsim.py FRAMES` | ChordPredictor replayed on a run's notes, for offline chord-stage changes |
| `multitrack/pair.py PIPE BATCH` | run a batch on every track of a campaign, each at its own A4 |
| `multitrack/both.py PIPE` | rank a campaign's configs by their mean over the tracks |
| `multitrack/mk.py PIPE BASE --vary ...` | campaign batches varying a base, as `sweep.py` |
| `multitrack/chordgrid.py PIPE RUN RUN` | ChordPredictor's settings gridded on one run per track (vectorised replay) |
| `realtime.py CONFIG` | score real-time playback |
| `adagio.py`, `truth.py`, `workspace.py` | engine driver, truth loader, workspace config |
