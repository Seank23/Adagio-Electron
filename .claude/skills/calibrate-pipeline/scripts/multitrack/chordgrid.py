"""Grid ChordPredictor's settings on one saved run per track, ranked by the mean total. A vectorised replay of
chordsim.predict (it agreed on every frame); only the chord column is rescored, so 1,000+ settings take minutes.

usage: python chordgrid.py PIPE RUN [RUN ...] [--root ROOT] [--check]
       one iteration number per track, in campaign.json's order. --check compares the replay with chordsim's.

Prints the stage defaults' score, the top 15, and each setting's effect on its own from the defaults; writes every
result to ROOT/PIPE/chordgrid-<runs>.json. Edit GRID for other values.
"""
import argparse
import collections
import itertools
import json
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import campaign
import chordsim
import workspace
from metric import Reference, score_frames, WEIGHTS, TOLERANCE
from truth import engine_chord

GRID = {
    'ROLLING_WINDOW': [0.4, 0.5, 0.7],
    'BASS_BELOW': [127.0, 160.0, 200.0],
    'NOTE_COST': [0.07, 0.08, 0.09, 0.10, 0.12],
    'BASS_BONUS': [0.0, 1.0, 1.5, 2.0, 2.5, 3.0],
    'CHORD_HOLD': [0.0, 0.25, 0.5],
}
KEYS = ('ROLLING_WINDOW', 'BASS_BELOW', 'NOTE_COST', 'BASS_BONUS', 'CHORD_HOLD')
DEFAULTS = tuple(chordsim.STAGE_DEFAULTS[k] for k in KEYS)

NAMES = [(r, q) for r in range(12) for q, _ in chordsim.TEMPLATES]
M = np.zeros((len(NAMES), 12))
SIZES = np.zeros(len(NAMES))
ROOT = np.zeros(len(NAMES), dtype=int)
for k, (r, q) in enumerate(NAMES):
    for x in dict(chordsim.TEMPLATES)[q]:
        M[k, (r + x) % 12] += 1
    SIZES[k] = len(dict(chordsim.TEMPLATES)[q])
    ROOT[k] = r
LABELS = [chordsim.NOTE_NAMES[r] + q for r, q in NAMES]


class ChordScorer:
    """The metric's chord column alone, with each frame's chart chords found once."""

    def __init__(self, frames, ref):
        self.ref = ref
        self.charts = []
        for f in frames:
            t = f['t']
            if ref.locate(t) is None:
                self.charts.append(None)
                continue
            self.charts.append(frozenset(ref.chords_within(t + TOLERANCE[0], t + TOLERANCE[1])) or None)
        self.cache = {}
        self.base = score_frames(frames, ref)

    def credit(self, chart, name):
        key = (chart, name)
        if key not in self.cache:
            best = 0.0
            if name:
                root, epcs = engine_chord(name)
                for c in chart:
                    roots, ch = self.ref.truth.chords[c]
                    jac = len(ch & epcs) / len(ch | epcs) if epcs else 0.0
                    best = max(best, 0.5 * (root in roots) + 0.5 * jac)
            self.cache[key] = best
        return self.cache[key]

    def total(self, names):
        vals = [self.credit(c, n) for c, n in zip(self.charts, names) if c is not None]
        chord = float(np.mean(vals)) if vals else 0.0
        w = {**WEIGHTS, **(self.ref.truth.weights or {})}['chord']   # a chords-only truth weights it more
        return self.base['total'] - w * self.base['chord'] + w * chord, chord


def histograms(frames, a4, window, bass_below):
    H, B, valid = [], [], []
    win = collections.deque()
    for f in frames:
        t = f['t']
        win.append((t, [(n[0] % 12, n[1], a4 * 2 ** ((n[0] - 69) / 12 + n[3] / 1200)) for n in f['notes']]))
        while win and abs(t - win[0][0]) > window:
            win.popleft()
        h = np.zeros(12)
        b = np.zeros(12)
        heard = False
        for _, ns in win:
            for pc, score, freq in ns:
                heard = True
                h[pc] += score * chordsim.HOP_SECONDS
                if freq < bass_below:
                    b[pc] += score * chordsim.HOP_SECONDS
        s = h.sum()
        H.append(h / s if s > 0 else h)
        B.append(b)
        valid.append(heard)
    return np.array(H), np.array(B), np.array(valid)


def choose(H, B, valid, cost, bonus, hold):
    base = H @ M.T - cost * SIZES + chordsim.ROOT_TIE_BREAK * H[:, ROOT]
    bmax = B.max(axis=1, keepdims=True)
    bterm = np.where(bmax > 0, bonus * cost * B / np.where(bmax > 0, bmax, 1), 0.0)
    base = base + bterm[:, ROOT]
    out, prev = [], None
    for i in range(len(H)):
        if not valid[i] or H[i].sum() <= 0:
            out.append(None)    # no chord, and the previous one stands, as in the stage
            continue
        row = base[i]
        if prev is not None:
            row = row.copy()
            row[prev] += hold * cost
        prev = int(np.argmax(row))
        out.append(LABELS[prev])
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('pipe')
    ap.add_argument('runs', nargs='+', type=int)
    ap.add_argument('--root', default='.')
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    tracks = campaign.tracks(a.root)
    if len(a.runs) != len(tracks):
        sys.exit(f'give one run per track: {", ".join(tracks)}')
    data = {}
    for (track, a4), run in zip(tracks.items(), a.runs):
        cfg = workspace.load(Path(a.root) / a.pipe / track)
        frames = json.load(open(cfg['runs'] / f'{run:03d}.json'))
        data[track] = (frames, ChordScorer(frames, Reference(cfg['grid'], cfg['truth'])), a4)
    if a.check:
        for track, (frames, scorer, a4) in data.items():
            slow = chordsim.predict(frames, a4=a4)
            fast = choose(*histograms(frames, a4, DEFAULTS[0], DEFAULTS[1]), *DEFAULTS[2:])
            print(f'{track}: agree on {sum(x == y for x, y in zip(slow, fast))}/{len(slow)} frames; as run '
                  f'{scorer.base["total"]:.4f}, replayed {scorer.total(fast)[0]:.4f}')
        return
    results = []
    for window, below in itertools.product(GRID['ROLLING_WINDOW'], GRID['BASS_BELOW']):
        hists = {t: histograms(f, a4, window, below) for t, (f, _, a4) in data.items()}
        for cost, bonus, hold in itertools.product(GRID['NOTE_COST'], GRID['BASS_BONUS'], GRID['CHORD_HOLD']):
            tot = {t: sc.total(choose(*hists[t], cost, bonus, hold)) for t, (_, sc, _) in data.items()}
            mean = sum(v[0] for v in tot.values()) / len(tot)
            results.append([mean, window, below, cost, bonus, hold, tot])
    results.sort(key=lambda r: -r[0])

    def show(r):
        per = '  '.join(f'{t} {v[0]:.4f} (chord {v[1]:.3f})' for t, v in r[6].items())
        print(f"mean {r[0]:.4f}  {per}  " + ' '.join(f'{k.split("_")[0].lower()} {v}' for k, v in zip(KEYS, r[1:6])))

    default = next((r for r in results if tuple(r[1:6]) == DEFAULTS), None)
    if default:
        print('stage defaults:')
        show(default)
        print('each setting on its own, from the defaults:')
        for i, k in enumerate(KEYS):
            rows = sorted((r for r in results if all(r[1 + j] == DEFAULTS[j] for j in range(5) if j != i)),
                          key=lambda r: r[1 + i])
            print(f'  {k:15s}' + '  '.join(f'{r[1 + i]}: {r[0]:.4f}' for r in rows))
    print('top 15:')
    for r in results[:15]:
        show(r)
    out = Path(a.root) / a.pipe / f'chordgrid-{"-".join(map(str, a.runs))}.json'
    out.write_text(json.dumps(results), encoding='utf-8')


if __name__ == '__main__':
    main()
