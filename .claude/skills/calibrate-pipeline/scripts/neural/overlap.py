"""Real notes on another note's harmonic, the case a suppressor gets wrong: with no suppression, every note 19, 28, 31 or
34 semitones over another is ranked by the mask; AUC is the chance that a real one (its pitch class in the score then)
outranks a false one. No threshold is involved. Then, at the mask range 0.05-0.3, the share of each kept.

usage: python overlap.py MODEL ...    contour and note are Basic Pitch's maps
"""
import sys

import numpy as np

import cqsim
import net
from salience import salience
from separate_notes import allowed_classes, auc


def main():
    print(f'{"":14s}' + ''.join(f'{t:>30s}' for t in cqsim.TRACKS) + '      mean AUC')
    rows = {}
    for track, (_, _, a4) in cqsim.TRACKS.items():
        t, S = cqsim.cqt(track)
        P, n = cqsim.peaks(S)
        ref = cqsim.reference(track)
        out = []
        for i, f in enumerate(cqsim.track_notes(P, n, t, a4, adjacent=3)):
            if i % 4 or not ref.locate(f['t']) or ref.in_solo(f['t']):
                continue
            ok, mids = allowed_classes(ref, f['t']), {q[0] for q in f['notes']}
            for m, _, _, cents in f['notes']:
                if any(m - d in mids for d in (19, 28, 31, 34)):
                    out.append((i, round(36 * np.log2(a4 * 2 ** ((m - 69 + cents / 100) / 12) / 55)), m % 12 in ok))
        rows[track] = np.array(out)
    for name in sys.argv[1:]:
        cells, aucs = [], []
        for track, r in rows.items():
            m = salience(track, smooth=0.2, kind=name) if name in ('contour', 'note') else net.predict(name, track)
            v = np.max([m[r[:, 0], np.clip(r[:, 1] + d, 0, cqsim.NBINS - 1)] for d in (-1, 0, 1)], axis=0)
            real = r[:, 2] > 0
            keep = np.clip((v - 0.05) / 0.25, 0, 1)
            aucs.append(auc(v, real))
            cells.append(f'{aucs[-1]:.3f} keeps {keep[real].mean():.2f}/{keep[~real].mean():.2f}')
        print(f'{name:14s}' + ''.join(f'{c:>30s}' for c in cells) + f'{np.mean(aucs):14.3f}', flush=True)


if __name__ == '__main__':
    main()
