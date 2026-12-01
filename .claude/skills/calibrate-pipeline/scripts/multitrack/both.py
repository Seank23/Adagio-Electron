"""Rank a campaign's configs by the mean of their totals over every track.

usage: python both.py PIPE [--root ROOT] [--top N] [--last N] [--best-out FILE]

Each line: the iteration on each track, the mean total, each track's total, the mean of each component, and notes per
frame per track. The running best is starred (in run order) unless --top asks for the N best.
"""
import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import campaign

COLS = ('melody', 'harmony', 'precision', 'chord', 'key')


def row(p, star=' '):
    rows = list(p['rows'].values())
    its = ' '.join(f"{t[0].upper()}{r['iteration']:<3d}" for t, r in p['rows'].items())
    totals = '  '.join(f"{t} {r['total']:.4f}" for t, r in p['rows'].items())
    comps = '  '.join(f"{c[:4]} {sum(r[c] for r in rows) / len(rows):.3f}" for c in COLS)
    nf = '/'.join(f"{r['notesPerFrame']:.1f}" for r in rows)
    return f"{star}{its} mean {p['mean']:.4f}  {totals}  {comps}  n/f {nf}  {p['name']}"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('pipe')
    ap.add_argument('--root', default='.')
    ap.add_argument('--top', type=int)
    ap.add_argument('--last', type=int)
    ap.add_argument('--best-out')
    a = ap.parse_args()
    pairs = campaign.paired(a.root, a.pipe)
    if not pairs:
        print('no config has run on every track yet')
        return
    if a.top:
        for p in sorted(pairs, key=lambda p: -p['mean'])[:a.top]:
            print(row(p))
    else:
        best = -1.0
        shown = pairs[-a.last:] if a.last else pairs
        for p in pairs:
            star = ' '
            if p['mean'] > best:
                best, star = p['mean'], '*'
            if p in shown:
                print(row(p, star))
    top = max(pairs, key=lambda p: p['mean'])
    print('best: ' + row(top))
    if a.best_out:
        r = next(iter(top['rows'].values()))
        cfg = {'name': top['name'], 'pipeline': r['pipeline'], 'engine': r['engine'], 'settings': r['settings']}
        Path(a.best_out).write_text(json.dumps(cfg, indent=1), encoding='utf-8')


if __name__ == '__main__':
    main()
