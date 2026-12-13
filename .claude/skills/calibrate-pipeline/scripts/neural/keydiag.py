"""The scale choice under each suppressor: when the credit moves, what the two deciding notes do, whether the deciding
notes a suppressor removes sat on harmonics, and the scale scored on its own.

usage: python keydiag.py MODEL ...
"""
import sys

import numpy as np

import cqsim
from keystudy import NAMES, STEPS, credit, detect, inputs, spectra

# track: (true scale, its rival, the note only the true scale has, the note only the rival has)
PAIRS = {'hdiyl': (3, 10, 8, 9), 'tom': (9, 2, 8, 7), 'carino': (3, 10, 8, 9)}


def ungated(track, S):
    P, n = cqsim.peaks(S)
    return cqsim.track_notes(P, n, cqsim.cqt(track)[0], cqsim.TRACKS[track][2], adjacent=3)


def main():
    for track, (true, rival, own, other) in PAIRS.items():
        t = cqsim.cqt(track)[0]
        ref = cqsim.reference(track)
        inside = np.array([ref.locate(x) is not None for x in t])
        print(f'\n=== {track}: {NAMES[true]} scale against {NAMES[rival]}, decided by {NAMES[own]} (for) and {NAMES[other]} (against)')
        chart = np.zeros((len(t), 2), bool)
        for i in np.nonzero(inside)[0][::10]:
            g, beat = ref.locate(t[i])
            c = ref.truth.chord_at(g['scoreBar'] - 1, beat)
            pcs = set(ref.truth.chords[c][1]) if c else set()
            pcs |= {m % 12 for part in ('melody', 'bass') for m in ref.notes_at(t[i], part)}
            chart[i:i + 10] = own in pcs, other in pcs
        bins = np.linspace(0, t[-1], 10)
        seg = [(t >= a) & (t < b) & inside for a, b in zip(bins, bins[1:])]
        print('segment start s          ' + ' '.join(f'{a:11.0f}' for a in bins[:-1]))
        print(f'score has {NAMES[own]:2s}/{NAMES[other]:2s}, % time  ' + ' '.join(f'{100 * chart[s, 0].mean():5.0f}/{100 * chart[s, 1].mean():5.0f}' for s in seg))
        cr, notes = {}, {}
        for n, f in spectra(sys.argv[1:]).items():
            S = f(track)
            heard, roots, _ = inputs(track, S)
            out, _ = detect(heard, roots)
            cr[n] = np.array([ref.key_credit(x, o[1], o[2]) for o, x in zip(out, t)])
            notes[n] = ungated(track, S)
            right = np.mean([o[0] == true for o, i in zip(out, inside) if i])
            print(f'{n:9s} heard % own/oth ' + ' '.join(f'{100 * heard[s, own].sum() / heard[s].sum():5.1f}/{100 * heard[s, other].sum() / heard[s].sum():5.1f}' for s in seg)
                  + f'   scale right {right:.3f}  key credit {cr[n][inside].mean():.3f}')
            print('          credit         ' + ' '.join(f'{cr[n][s].mean():11.2f}' for s in seg))
        for a, b in [('none', 'rule')] + [('rule', m) for m in sys.argv[1:]]:
            gone = {own: [0, 0], other: [0, 0]}
            for i in range(0, len(t), 4):
                was, now = {x[0] for x in notes[a][i]['notes']}, {x[0] for x in notes[b][i]['notes']}
                for m in was - now:
                    if m % 12 in gone:
                        gone[m % 12][0] += 1
                        gone[m % 12][1] += any(m - d in was for d in (19, 28, 31))
            print(f'{a} -> {b}: ' + '; '.join(f'{NAMES[p]} notes removed {n}, {h / max(n, 1):.0%} over a note 19, 28 or 31 below' for p, (n, h) in gone.items()))


if __name__ == '__main__':
    main()
