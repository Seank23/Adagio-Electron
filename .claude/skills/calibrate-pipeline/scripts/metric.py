"""Score an Adagio run against the transcription (the heuristic and its reasons: references/metric.md).

Every analysis frame is compared with what the score says is sounding at that moment, located through grid.json.

Notes (70%): the F1 of recall and precision, so a run can't climb by reporting more notes
  recall        melody 0.6 and harmony 0.4 of it (over the parts the truth has):
    melody      each melody note sounding through all of [t - 0.10, t] is among the frame's notes: exact MIDI 1.0,
                another octave 0.5 (1.0 in the truth's looseOctaveBars).
    harmony     half the bass note (exact 1.0, another octave 0.5), half the share of the chart chord's pitch classes
                found; just the chord share where no bass note is sounding.
  precision     share of the frame's notes that are right, within [t - 0.30, t + 0.05]: a melody or bass note's exact
                MIDI (any octave of the melody in looseOctaveBars), or the first note of a chord tone's pitch class not
                already matched. Another octave of a pitch class already credited earns 0.5 (DOUBLED_CREDIT): real
                arrangements double, but octaves and 3rd harmonics of chord tones are most of the false notes, and
                a pitch-class test passed all of them in full. Neither it nor melody counts in the truth's soloBars.
Labels (30%)
  chord 20%     top predicted chord: 0.5 for the root (either note of a slash chord) + 0.5 x Jaccard of the pitch-class
                sets, best over the chart chords within [t - 0.30, t + 0.05].
  key 10%       the credit truth.json's "key" gives the detected key name ("Eb Major": 1.0, "C Minor": 0.5), or the bar's
                entry in "keySections" where the song changes key.

Reported, with no weight in the total
  pcPrecision   the old precision (until 2026-12-10): share of the frame's notes whose pitch class is allowed, any octave.
  scale         share of frames whose key is drawn from truth.json's "scale" (a key and its relative share one). The key
                column can fall while this rises, when the right tonic was only reached through a wrong scale.

usage: python metric.py runs/NNN.json [--work DIR]      prints the totals and a per-bar breakdown
"""
import argparse
import bisect
import json
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import workspace
from truth import Truth, engine_chord, scale_of

WEIGHTS = {'notes': 0.70, 'chord': 0.20, 'key': 0.10}
RECALL = {'melody': 0.6, 'harmony': 0.4}
DOUBLED_CREDIT = 0.5          # another octave of a pitch class already matched: real doublings exist, harmonics too
PARTS = ('melody', 'harmony', 'precision', 'pcPrecision', 'chord', 'key')
MELODY_HOLD = 0.10            # a note must have sounded this long before the frame to be required
TOLERANCE = (-0.30, 0.05)     # what may still (or already) be sounding: release, chord-window lag and frame centring


class Reference:
    def __init__(self, grid_path, truth):
        self.truth = truth if isinstance(truth, Truth) else Truth(truth)
        self.grid = json.load(open(grid_path))
        self.times = [g['time'] for g in self.grid]
        self.start = self.grid[0]['time']
        self.end = self.grid[-1]['next']

    def locate(self, t):
        """(grid entry, beat within the bar) at time t, or None outside the bars."""
        if t is None or t < self.start or t >= self.end:
            return None
        i = bisect.bisect_right(self.times, t) - 1
        g = self.grid[i]
        return g, g['beat'] + (t - g['time']) / (g['next'] - g['time'])

    def in_solo(self, t):
        """Whether t is in a bar whose improvised line the score doesn't have, so its notes can't be called wrong."""
        loc = self.locate(t)
        return loc is not None and loc[0]['audioBar'] in self.truth.solo_bars

    def key_credit(self, t, name, modal=None):
        loc = self.locate(t)
        return 0.0 if loc is None else self.truth.key_credit_at(loc[0]['audioBar'], name, modal)

    def notes_at(self, t, part):
        loc = self.locate(t)
        if loc is None:
            return []
        g, beat = loc
        return self.truth.sounding(g['scoreBar'] - 1, beat, part)

    def notes_through(self, t0, t1, part, step=0.02):
        """Notes sounding at every sample point of [t0, t1]: the same score note (recorded bar, onset and pitch)."""
        sets = []
        for t in np.arange(t0, t1 + 1e-9, step):
            loc = self.locate(t)
            if loc is None:
                return set()
            g, beat = loc
            bar = self.truth.bars[g['scoreBar'] - 1]
            sets.append({(g['audioBar'], b, m) for (b, d, m) in bar[part] if b <= beat < b + d})
        if not sets:
            return set()
        return {m for (_, _, m) in set.intersection(*sets)}

    def notes_within(self, t0, t1, part, step=0.02):
        out = set()
        for t in np.arange(t0, t1 + 1e-9, step):
            out.update(self.notes_at(t, part))
        return out

    def chords_within(self, t0, t1, step=0.02):
        out = set()
        for t in np.arange(t0, t1 + 1e-9, step):
            loc = self.locate(t)
            if loc is None:
                continue
            g, beat = loc
            c = self.truth.chord_at(g['scoreBar'] - 1, beat)
            if c:
                out.add(c)
        return out


def score_frames(frames, ref, detail=False):
    truth = ref.truth
    acc = {k: [] for k in PARTS}
    per_bar = {}
    scales = []

    def add(bar, part, value):
        acc[part].append(value)
        per_bar.setdefault(bar, {}).setdefault(part, []).append(value)

    for f in frames:
        t = f['t']
        loc = ref.locate(t)
        if loc is None:
            continue
        g, beat = loc
        bar = g['audioBar']
        loose = bar in truth.loose_octave_bars
        midis = {n[0] for n in f['notes']}
        pcs = {m % 12 for m in midis}

        solo = bar in truth.solo_bars
        required = set() if solo else ref.notes_through(t - MELODY_HOLD, t, 'melody')
        if required:
            vals = [1.0 if m in midis else ((1.0 if loose else 0.5) if m % 12 in pcs else 0.0) for m in required]
            add(bar, 'melody', float(np.mean(vals)))

        chord = truth.chord_at(g['scoreBar'] - 1, beat)
        bass = ref.notes_through(t - MELODY_HOLD, t, 'bass')
        bass_score = float(np.mean([1.0 if m in midis else (0.5 if m % 12 in pcs else 0.0) for m in bass])) if bass else None
        if chord:
            cpcs = truth.chords[chord][1]
            cover = len(cpcs & pcs) / len(cpcs)
            add(bar, 'harmony', 0.5 * bass_score + 0.5 * cover if bass_score is not None else cover)
        elif bass_score is not None:
            add(bar, 'harmony', bass_score)

        window = (t + TOLERANCE[0], t + TOLERANCE[1])
        chart = ref.chords_within(*window)
        if midis and not solo:
            near_melody = ref.notes_within(*window, 'melody')
            near_bass = ref.notes_within(*window, 'bass')
            allowed = {m % 12 for m in near_melody | near_bass}
            for c in chart:
                allowed |= truth.chords[c][1]
            add(bar, 'pcPrecision', sum(1 for m in midis if m % 12 in allowed) / len(midis))
            add(bar, 'precision', precision(midis, near_melody, near_bass, allowed, loose))

        if chart:
            best = 0.0
            if f['chords']:
                root, epcs = engine_chord(f['chords'][0][0])
                for c in chart:
                    roots, ch = truth.chords[c]
                    jac = len(ch & epcs) / len(ch | epcs) if epcs else 0.0
                    best = max(best, 0.5 * (root in roots) + 0.5 * jac)
            add(bar, 'chord', best)

        add(bar, 'key', truth.key_credit_at(bar, f['key'], f.get('modal')))
        scales.append(scale_of(f['key']) in truth.scales_at(bar))

    parts = {k: float(np.mean(v)) if v else 0.0 for k, v in acc.items()}
    weights = {**WEIGHTS, **(truth.weights or {})}
    recall_weights = {k: w for k, w in weights.get('recall', RECALL).items() if acc[k]}
    total_weight = sum(recall_weights.values())
    parts['recall'] = sum(w * parts[k] for k, w in recall_weights.items()) / total_weight if total_weight else 0.0
    parts['notes'] = f1(parts['recall'], parts['precision'])
    total = sum(weights[k] * parts[k] for k in WEIGHTS)
    in_bars = [len(f['notes']) for f in frames if ref.locate(f['t'])]
    out = {'total': total, **parts, 'notesPerFrame': float(np.mean(in_bars)) if in_bars else 0.0}
    if truth.scale is not None or truth.key_sections:
        out['scale'] = float(np.mean(scales)) if scales else 0.0
    if detail:
        out['perBar'] = {b: {k: float(np.mean(v)) for k, v in d.items()} for b, d in sorted(per_bar.items())}
    return out


def precision(midis, melody, bass, allowed, loose):
    """Credit per note over the frame's notes: an exact melody or bass note 1, the first note of an allowed pitch class
    not yet matched 1, another octave of a matched one DOUBLED_CREDIT, anything else 0."""
    exact = melody | bass
    melody_pcs = {m % 12 for m in melody} if loose else set()
    right = [m for m in midis if m in exact or m % 12 in melody_pcs]
    credit = float(len(right))
    credited = {m % 12 for m in right}
    for m in sorted(m for m in midis if m not in right):
        if m % 12 in allowed:
            credit += DOUBLED_CREDIT if m % 12 in credited else 1.0
            credited.add(m % 12)
    return credit / len(midis)


def f1(recall, precision):
    return 2 * recall * precision / (recall + precision) if recall + precision else 0.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('frames')
    ap.add_argument('--work', default='.')
    a = ap.parse_args()
    cfg = workspace.load(a.work)
    ref = Reference(cfg['grid'], cfg['truth'])
    r = score_frames(json.load(open(workspace.path(cfg, a.frames))), ref, detail=True)
    print(json.dumps({k: round(v, 4) for k, v in r.items() if k != 'perBar'}))
    for b, d in r['perBar'].items():
        print(f'bar {b:3d}', ' '.join(f'{k} {v:.2f}' for k, v in d.items()))


if __name__ == '__main__':
    main()
