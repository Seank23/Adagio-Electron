"""ChordPredictor (engine/src/Analysis/Stages/ChordPredictor.h) in Python, run on a saved run's notes, so a change to
what the chord stage sees, or to how it chooses, can be scored in seconds without an engine run. The saved notes are
what the stage saw: the analysis event carries the notes after every stage before it, the Key Gate included.

The stage chooses by template: each quality in its table, on each root, scores its classes' share of the window's
histogram less NOTE_COST apiece, plus BASS_BONUS x the cost for a root that is the window's strongest class below
BASS_BELOW and CHORD_HOLD x the cost for last frame's chord. The replica agreed with the engine's top chord on 100% of
frames on all three built-in pipelines and both calibration tracks. It needs the run's A4 to place notes against
BASS_BELOW, since the saved notes carry MIDI and cents, not Hz. (Until 2026-11-30 the stage also had a "Rotations"
algorithm, every class over a SCORE_THRESHOLD in every candidate; it was removed, and this replica with it.)

  predict(frames, weight=None, a4=440.0, **settings)
      the top chord name per frame (None where the engine names none). settings override the stage's defaults
      (ROLLING_WINDOW, NOTE_COST, BASS_BONUS, BASS_BELOW, CHORD_HOLD). weight(i, ni, note) multiplies note ni of
      frame i in the histogram; 0 leaves it out of the window altogether, as if it had never reached the stage.
  with_chords(frames, names)   copies of the frames carrying those names, for metric.py

usage: python chordsim.py runs/NNN.json [--work DIR] [--a4 HZ] [--set KEY=VALUE ...]
       replays the stage (its defaults, or --set values) and checks it against the run's own chords. A4 comes from the
       run's entry in runs/log.jsonl unless given.
"""
import argparse
import collections
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import workspace
from metric import Reference, score_frames

NOTE_NAMES = ['C', 'Db', 'D', 'Eb', 'E', 'F', 'Gb', 'G', 'Ab', 'A', 'Bb', 'B']
HOP_SECONDS = 64 / 8000     # stepFrame weights each frame by one hop
STAGE_DEFAULTS = {'ROLLING_WINDOW': 0.5, 'NOTE_COST': 0.09, 'BASS_BONUS': 1.0, 'BASS_BELOW': 160.0, 'CHORD_HOLD': 0.25}
ROOT_TIE_BREAK = 1e-3
# ChordPredictor's template table, in its order: a tie goes to the earlier root, then the earlier quality.
TEMPLATES = [('', [0, 4, 7]), ('6/9', [0, 4, 7, 2, 9]), ('11', [0, 4, 7, 2, 10, 5]), ('9', [0, 4, 7, 2, 10]),
             ('maj13', [0, 4, 7, 2, 11, 9]), ('maj9', [0, 4, 7, 2, 11]), ('add9', [0, 4, 7, 2]), ('6', [0, 4, 7, 9]),
             ('7b9', [0, 4, 7, 10, 1]), ('7#9', [0, 4, 7, 10, 3]), ('7', [0, 4, 7, 10]), ('maj7', [0, 4, 7, 11]),
             ('m6', [0, 3, 7, 9]), ('m9', [0, 3, 7, 10, 2]), ('m7', [0, 3, 7, 10]), ('mM7', [0, 3, 7, 11]),
             ('m', [0, 3, 7]), ('7sus2', [0, 2, 7, 10]), ('sus2', [0, 2, 7]), ('9sus4', [0, 5, 7, 10, 2]),
             ('7sus4', [0, 5, 7, 10]), ('sus4', [0, 5, 7]), ('dim7', [0, 3, 6, 9]), ('m7b5', [0, 3, 6, 10]),
             ('dim', [0, 3, 6]), ('aug', [0, 4, 8]), ('5', [0, 7])]


def choose_template(hist, bass, previous, s):
    """MatchTemplates: (root, quality) of the best candidate, or None when the histogram is empty."""
    if sum(hist) <= 0:
        return None
    cost = s['NOTE_COST']
    bass_max = max(bass)
    best = None
    for root in range(12):
        for q, intervals in TEMPLATES:
            score = ROOT_TIE_BREAK * hist[root]
            for iv in intervals:
                score += hist[(root + iv) % 12] - cost
            if bass_max > 0:
                score += s['BASS_BONUS'] * cost * bass[root] / bass_max
            if previous == (root, q):
                score += s['CHORD_HOLD'] * cost
            if best is None or score > best[0]:
                best = (score, root, q)
    return best[1], best[2]


def predict(frames, weight=None, a4=440.0, **settings):
    s = {**STAGE_DEFAULTS, **settings}
    window = s['ROLLING_WINDOW']
    out = []
    win = collections.deque()
    previous = None
    for i, f in enumerate(frames):
        t = f['t']
        notes = []
        for ni, n in enumerate(f['notes']):
            w = weight(i, ni, n) if weight else 1.0
            if w > 0:
                freq = a4 * 2 ** ((n[0] - 69) / 12 + n[3] / 1200)
                notes.append((n[0], n[1], freq, w))
        win.append((t, HOP_SECONDS, notes))
        while win and abs(t - win[0][0]) > window:
            win.popleft()

        hist = [0.0] * 12
        bass = [0.0] * 12
        heard = False
        for (_, dt, ns) in win:
            for (m, score, freq, w) in ns:
                pc = m % 12
                hist[pc] += score * dt * w
                if freq < s['BASS_BELOW']:
                    bass[pc] += score * dt * w
                heard = True
        if not heard:
            out.append(None)        # the stage returns early: no chords, and the previous chord stands
            continue
        total = sum(hist)
        if total > 0:
            hist = [h / total for h in hist]
        previous = choose_template(hist, bass, previous, s)
        out.append(NOTE_NAMES[previous[0]] + previous[1] if previous else None)
    return out


def with_chords(frames, names):
    out = []
    for f, n in zip(frames, names):
        g = dict(f)
        g['chords'] = [(n, 1.0)] if n else []
        out.append(g)
    return out


def run_a4(cfg, frames_arg):
    """The A4 the run was made with, from its entry in runs/log.jsonl (runs/NNN.json is iteration NNN)."""
    stem = os.path.splitext(os.path.basename(frames_arg))[0]
    log = workspace.path(cfg, 'runs/log.jsonl')
    if not stem.isdigit() or not os.path.exists(log):
        return None
    for line in open(log, encoding='utf-8'):
        entry = json.loads(line)
        if entry.get('iteration') == int(stem):
            return entry.get('a4')
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('frames')
    ap.add_argument('--work', default='.')
    ap.add_argument('--a4', type=float, default=None)
    ap.add_argument('--set', action='append', default=[], help='KEY=VALUE, a ChordPredictor setting to replay with')
    a = ap.parse_args()
    cfg = workspace.load(a.work)
    ref = Reference(cfg['grid'], cfg['truth'])
    frames = json.load(open(workspace.path(cfg, a.frames)))
    a4 = a.a4 or run_a4(cfg, a.frames) or 440.0
    settings = {k: float(v) for k, v in (s.split('=', 1) for s in a.set)}
    engine = [f['chords'][0][0] if f['chords'] else None for f in frames]
    run = score_frames(frames, ref)
    print(f'as run: chord {run["chord"]:.4f}, total {run["total"]:.4f} (A4 {a4:g})')
    names = predict(frames, a4=a4, **settings)
    same = sum(x == y for x, y in zip(names, engine))
    sim = score_frames(with_chords(frames, names), ref)
    print(f'replica{" " + str(settings) if settings else ""}: top chord agrees on {same}/{len(frames)} frames '
          f'({same / len(frames):.1%}); chord {sim["chord"]:.4f}, total {sim["total"]:.4f}')
    diffs = collections.Counter((y, x) for x, y in zip(names, engine) if x != y)
    for (e, s), n in diffs.most_common(4 if not settings and same / len(frames) > 0.9 else 0):
        print(f'  {n:5d} frames: engine {e}, replica {s}')


if __name__ == '__main__':
    main()
