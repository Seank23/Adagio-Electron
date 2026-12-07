"""Does a salience map tell constantQ's real notes from its false ones? AUC per track (0.5 no better than chance), with
the Key Gate open, for every note and for notes with another note 19 semitones below (candidate 3rd harmonics). A note
is real when its pitch class is in the chord, melody or bass then (the metric's precision). For comparison: the NNLS
study of 28 Nov scored 0.72 / 0.51 (all) and 0.60-0.68 (19 below)."""
import numpy as np
from scipy.stats import rankdata

import cqsim
from metric import TOLERANCE
from salience import salience


def auc(v, real):
    r = rankdata(v)
    p = real.sum()
    return (r[real].sum() - p * (p + 1) / 2) / (p * (len(v) - p))


def allowed_classes(ref, t):
    w = (t + TOLERANCE[0], t + TOLERANCE[1])
    a = set()
    for c in ref.chords_within(*w):
        a |= ref.truth.chords[c][1]
    return a | {m % 12 for part in ('melody', 'bass') for m in ref.notes_within(*w, part)}


def main():
    print(f'{"":8s}{"notes":>9s}{"false":>7s}' + ''.join(f'{x:>15s}' for x in ('score', 'contour', 'contour 0.2s', 'note', 'note 0.2s', 'stems contour')))
    for track, (_, _, a4) in cqsim.TRACKS.items():
        t, S = cqsim.cqt(track)
        P, n = cqsim.peaks(cqsim.suppress(S))
        frames = cqsim.track_notes(P, n, t, a4, adjacent=3)
        ref = cqsim.reference(track)
        stems = np.maximum.reduce([salience(track, s, 'contour', 0.2) for s in ('vocals.wav', 'bass.wav', 'other.wav')])
        sal = [salience(track), salience(track, smooth=0.2), salience(track, kind='note'), salience(track, kind='note', smooth=0.2), stems]
        rows = []
        for i, f in enumerate(frames):
            if i % 4 or not ref.locate(f['t']) or ref.in_solo(f['t']):
                continue
            ok = allowed_classes(ref, f['t'])
            mids = {q[0] for q in f['notes']}
            for m, score, mag, cents in f['notes']:
                b = round(36 * np.log2(a4 * 2 ** ((m - 69 + cents / 100) / 12) / 55))
                rows.append([m % 12 in ok, m - 19 in mids, score] + [s[i, max(0, b - 1):b + 2].max() for s in sal])
        R = np.array(rows, float)
        for name, sel in (('all', np.ones(len(R), bool)), ('19 below', R[:, 1] > 0)):
            X = R[sel]
            real = X[:, 0] > 0
            print(f'{track:8s}{name:>9s}{1 - real.mean():7.1%}' + ''.join(f'{auc(X[:, k], real):15.3f}' for k in range(2, 8)), flush=True)


if __name__ == '__main__':
    main()
