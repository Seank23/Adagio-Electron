"""Salience as the judge of harmonics only: a peak is touched only if it sits at harmonic 2-8 of a lower peak (a root
ROOT_DB over the frame's median, as CQTHarmonicSuppressor finds them), so a quiet note with nothing under it is left
alone. Compared with the rule as trade-off curves, because the metric's total rewards recall: no suppression at all
out-scores the defaults.

usage: python harmonic_mask.py
"""
import numba as nb
import numpy as np

import cqsim
from mask import SUNG, evaluate, run
from salience import salience

OCTAVES = (2, 4, 8)


@nb.njit(cache=True)
def apply(S, sal, lo, hi, relative, octaves, root_db, match):
    """keep = (v - lo) / (hi - lo), with v the peak's salience, over its strongest root's when relative."""
    out = S.astype(np.float64)
    w = match * 36 / 1200
    for f in range(len(out)):
        s = out[f]
        floor = np.median(s) * 10 ** (root_db / 20)
        for k in range(1, len(s) - 1):
            if not cqsim.is_max(s, k):
                continue
            x = cqsim.parabolic(s, k)
            root = -1.0
            for h in range(2, 9):
                if not octaves and h in (2, 4, 8):
                    continue
                target = x - 36 * np.log2(h)
                for i in range(max(1, int(np.floor(target - w))), int(np.ceil(target + w)) + 1):
                    # A root is judged in the original spectrum: one already lowered still explains its harmonics.
                    if i < len(s) - 1 and S[f, i] > S[f, i - 1] and S[f, i] >= S[f, i + 1] and S[f, i] >= floor \
                            and abs(cqsim.parabolic(S[f], i) - target) <= w:
                        root = max(root, sal[f, i - 1], sal[f, i], sal[f, i + 1])
            if root < 0:
                continue
            v = max(sal[f, k - 1], sal[f, k], sal[f, k + 1])
            if relative:
                v = v / max(root, 1e-3)
            keep = min(1.0, max(0.0, (v - lo) / (hi - lo)))
            if keep < 1:
                a = k
                while a > 0 and s[a - 1] < s[a]:
                    a -= 1
                b = k
                while b < len(s) - 1 and s[b + 1] <= s[b]:
                    b += 1
                base = s[a] + (s[b] - s[a]) * (k - a) / (b - a)
                cqsim.lower_hill(s, k, base + keep * (s[k] - base), 1.0)
    return out


def spectrum_run(track, S, **stage):
    P, n = cqsim.peaks(S)
    return cqsim.track_notes(P, n, cqsim.cqt(track)[0], cqsim.TRACKS[track][2], **stage)


def line(name, r):
    T = SUNG
    m = {c: np.mean([r[t][c] for t in T]) for c in ('harmony', 'precision', 'chord', 'key', 'third', 'false', 'notesPerFrame')}
    melody = np.mean([r[t]['melody'] for t in T if t != 'carino'])
    total = np.mean([r[t]['total'] for t in cqsim.TRACKS])
    sung = np.mean([r[t]['total'] for t in T])
    print(f'{name:40s} total {total:.4f} sung {sung:.4f} | prec {m["precision"]:.3f} 3rd {m["third"]:.2f} false {m["false"]:.2f} '
          f'| mel {melody:.3f} harm {m["harmony"]:.3f} | chord {m["chord"]:.3f} key {m["key"]:.3f} | n/f {m["notesPerFrame"]:.1f}', flush=True)


def main():
    print('means over the tracks; melody at the sung octave\n')
    line('no suppression', evaluate(lambda t: run(t, rule=False)))
    for ro in (18, 15, 12, 9, 7.5, 6, 3):
        line(f'rule, ROLLOFF_DB {ro}', evaluate(lambda t: spectrum_run(t, cqsim.suppress(cqsim.cqt(t)[1], rolloff=float(ro)))))
    for kind in ('contour', 'note'):
        sal = {t: salience(t, smooth=0.2, kind=kind) for t in cqsim.TRACKS}
        for rel, grid in ((False, ((0.05, 0.15), (0.08, 0.16), (0.1, 0.2), (0.12, 0.24), (0.15, 0.3))),
                          (True, ((0.2, 0.5), (0.3, 0.6), (0.4, 0.8), (0.6, 1.0)))):
            for octs in (False, True):
                for lo, hi in grid:
                    line(f'{kind} {"relative" if rel else "absolute"} {lo}-{hi}{" +octaves" if octs else ""}',
                         evaluate(lambda t: spectrum_run(t, apply(cqsim.cqt(t)[1], sal[t], lo, hi, rel, octs, 12.0, 30.0))))


if __name__ == '__main__':
    main()
