"""The beat tracker's expected scores, before any engine code: Beat This! on the calibration tracks, scored against their
grid.json, with Beat This's own peak picking and with dbn.py. Its table is the gate the engine has to meet in step 9.

    pip install https://github.com/CPJKU/beat_this/archive/b95c8ab0c58c2d9fcfd40508ae8dffbc05ac4f5c.zip
    python reference.py          (Beat This downloads small0 and final0 on first use)

Writes calibration/beats/reference.json, which beats.py checks the engine against, and the logits beside it, and prints, per track and model: beat F-measure (±70 ms), CMLt and AMLt (continuity), downbeat F-measure, the median offset of
matched beats from grid.json, the tempo, and the meter the DBN chose. Then the same with half-float weights, a synthetic
3/4 and 4/4 loop, and the CPU time of one 30 s chunk on one thread.

grid.json is not a hand annotation: its beats come from librosa's tracker, checked by placing the score's chords on them.
Agreement with it is a strong sign, not proof; listen to anything below 0.95. It runs about 25 ms late: expect offsets of
-20 to -35 ms against it, where the network is within about 10 ms of the known beats of a synthetic loop.
"""
import json
import sys
import time
from pathlib import Path

import mir_eval
import numpy as np
import torch

import dbn
import synth

HERE = Path(__file__).resolve().parent
SKILL = HERE.parents[1]
sys.path.insert(0, str(HERE.parent))
import workspace                                            # noqa: E402  (scripts/workspace.py)

TRACKS = ['how-deep-is-your-love', 'take-on-me', 'carino', 'its-too-late']
FPS = 50
OUT = workspace.REPO / 'calibration' / 'beats'               # kept out of git
REFERENCE_JSON = OUT / 'reference.json'
COLUMNS = ['f', 'cmlt', 'amlt', 'downbeat_f', 'offset_ms', 'bpm']


def track_config(track):
    """The track's recording and its grid.json beats: (wav path, beat times, downbeat times)."""
    cfg = workspace.load(SKILL / 'examples' / track)
    grid = json.loads(cfg['grid'].read_text(encoding='utf-8'))
    return cfg['wav'], np.array([g['time'] for g in grid]), np.array([g['time'] for g in grid if g['beat'] == 0])


def logits_for(a2f, signal, sr):
    with torch.no_grad():
        beat, down = a2f(signal, sr)
    return beat.float().cpu().numpy(), down.float().cpu().numpy()


def minimal(beat, down):
    from beat_this.model.postprocessor import Postprocessor
    b, d = Postprocessor('minimal', fps=FPS)(torch.from_numpy(beat), torch.from_numpy(down))
    return np.asarray(b), np.asarray(d)


def score(ref_beats, ref_downs, beats, downs):
    lo, hi = ref_beats[0] - 0.1, ref_beats[-1] + 0.1        # grid.json covers only the transcribed bars
    beats = beats[(beats >= lo) & (beats <= hi)]
    downs = downs[(downs >= lo) & (downs <= hi)]
    rb, eb = mir_eval.beat.trim_beats(ref_beats), mir_eval.beat.trim_beats(beats)
    f = mir_eval.beat.f_measure(rb, eb)
    _, cmlt, _, amlt = mir_eval.beat.continuity(rb, eb)
    down_f = mir_eval.beat.f_measure(mir_eval.beat.trim_beats(ref_downs), mir_eval.beat.trim_beats(downs))
    offsets = [t - ref_beats[np.argmin(np.abs(ref_beats - t))] for t in beats]
    offsets = [o for o in offsets if abs(o) < 0.07]
    bpm = 60.0 / np.median(np.diff(beats)) if len(beats) > 1 else float('nan')
    return f, cmlt, amlt, down_f, 1000 * np.median(offsets) if offsets else float('nan'), bpm


def main():
    from beat_this.inference import Audio2Frames, load_audio
    OUT.mkdir(parents=True, exist_ok=True)
    rows = []
    for name in ['small0', 'final0']:
        a2f = Audio2Frames(checkpoint_path=name, device='cuda' if torch.cuda.is_available() else 'cpu')
        for track in TRACKS:
            wav, ref_beats, ref_downs = track_config(track)
            signal, sr = load_audio(str(wav))
            beat, down = logits_for(a2f, signal, sr)
            np.savez(OUT / f'logits-{track}-{name}.npz', beat=beat, down=down)

            mb, md = minimal(beat, down)
            rows.append((track, name, 'peaks', *score(ref_beats, ref_downs, mb, md), '-'))
            tracked = dbn.track(dbn.sigmoid(beat), dbn.sigmoid(down), FPS)
            db = tracked['beats']
            rows.append((track, name, 'dbn', *score(ref_beats, ref_downs, db, db[tracked['numbers'] == 1]), tracked['meter']))
            print(f'{track} {name} done', file=sys.stderr)

    table = {}
    for r in rows:
        table.setdefault(r[0], {}).setdefault(r[1], {})[r[2]] = {**dict(zip(COLUMNS, map(float, r[3:9]))), 'meter': r[9]}
    REFERENCE_JSON.write_text(json.dumps(table, indent=1), encoding='utf-8')

    print(f'\n{"track":22} {"model":6} {"post":5} {"F":>6} {"CMLt":>6} {"AMLt":>6} {"downF":>6} {"off ms":>7} {"bpm":>6}  meter')
    for r in rows:
        print(f'{r[0]:22} {r[1]:6} {r[2]:5} {r[3]:6.3f} {r[4]:6.3f} {r[5]:6.3f} {r[6]:6.3f} {r[7]:7.1f} {r[8]:6.1f}  {r[9]}')
    print('\nmeans: F, CMLt, AMLt, downbeat F')
    for name in ['small0', 'final0']:
        for post in ['peaks', 'dbn']:
            sel = [r[3:7] for r in rows if r[1] == name and r[2] == post]
            print(f'  {name} {post:5} ' + ' '.join(f'{x:.3f}' for x in np.mean(sel, axis=0)))

    # Half floats: the engine's weights. A near-tie may put a beat on the next frame, but its refined time should stay
    # within a few milliseconds, and its number in the bar the same.
    from export import fold_norms, round_model_to_half
    a2f = Audio2Frames(checkpoint_path='small0', device='cpu')
    round_model_to_half(fold_norms(a2f.model))
    for track in TRACKS:
        signal, sr = load_audio(str(track_config(track)[0]))
        beat, down = logits_for(a2f, signal, sr)
        full = np.load(OUT / f'logits-{track}-small0.npz')
        a = dbn.track(dbn.sigmoid(beat), dbn.sigmoid(down), FPS)
        b = dbn.track(dbn.sigmoid(full['beat']), dbn.sigmoid(full['down']), FPS)
        if np.array_equal(a['numbers'], b['numbers']):
            moved = 1000 * np.abs(a['beats'] - b['beats']).max()
            verdict = f'same {len(a["beats"])} beats, none moved more than {moved:.1f} ms{"" if moved < 10 else ": TOO FAR"}'
        else:
            verdict = 'beats DIFFER'
        print(f'half floats, {track}: largest logit change {np.abs(beat - full["beat"]).max():.3f}, {verdict}')

    # A meter the four tracks don't have.
    a2f = Audio2Frames(checkpoint_path='small0', device='cpu')
    for bpb, bpm in [(3, 150), (3, 96), (4, 112)]:
        audio = synth.drum_loop(40.0, bpm, bpb, seed=bpb)
        beat, down = logits_for(a2f, audio, synth.SAMPLE_RATE)
        tracked = dbn.track(dbn.sigmoid(beat), dbn.sigmoid(down), FPS)
        print(f'synthetic {bpb}/4 at {bpm}: meter {tracked["meter"]} '
              f'(log p {", ".join(f"{m}: {v:.0f}" for m, v in tracked["logp"].items())}), '
              f'{60 / np.median(np.diff(tracked["beats"])):.1f} bpm')

    # What the engine is up against: one 30 s chunk, one thread.
    torch.set_num_threads(1)
    model = a2f.model.cpu()
    x = torch.randn(1, 1500, 128)
    with torch.no_grad():
        model(x)
        started = time.perf_counter()
        model(x)
    print(f'PyTorch, one thread: {time.perf_counter() - started:.2f} s per 30 s chunk')


if __name__ == '__main__':
    main()
