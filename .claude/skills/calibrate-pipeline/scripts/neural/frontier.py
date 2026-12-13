"""Suppressors compared at equal recall, per track. The rule (CQTHarmonicSuppressor) is swept over ROLLOFF_DB, giving a
curve of precision against recall; each learned variant is then placed against that curve: how much more precise it is
than the rule would be at the same recall. Recall is the metric's melody (60%) and harmony (40%), melody at the sung
octave; Cariño's is harmony alone.

usage: python frontier.py SOURCE ...    a source is contour, note (Basic Pitch), or a model net.py trained
"""
import sys

import numpy as np

import cqsim
import harmonic_mask
import mask
import net
from salience import salience

GRIDS = {'contour': ((0.05, 0.15), (0.08, 0.16), (0.1, 0.2), (0.12, 0.24)),
         'note': ((0.05, 0.15), (0.08, 0.16), (0.1, 0.2), (0.12, 0.24)),
         'net': ((0.0, 0.1), (0.0, 0.25), (0.0, 0.5), (0.05, 0.3), (0.1, 0.5), (0.2, 0.6), (0.3, 0.7))}
TRACKS = tuple(cqsim.TRACKS)


def measure(track, S, **stage):
    frames = harmonic_mask.spectrum_run(track, S, **stage)
    r = cqsim.score(track, frames)
    s = cqsim.score(track, frames, True) if track == 'hdiyl' else r
    wrong, third = mask.false_notes(track, frames)
    recall = s['harmony'] if track == 'carino' else 0.6 * s['melody'] + 0.4 * s['harmony']
    return {**s, 'printed': r['total'], 'recall': recall, 'third': third, 'false': wrong}


def rule_curve():
    out = {t: [measure(t, cqsim.cqt(t)[1])] for t in TRACKS}
    for ro in (18, 15, 12, 10.5, 9, 7.5, 6, 4.5, 3, 1.5, 0):
        for t in TRACKS:
            out[t].append(measure(t, cqsim.suppress(cqsim.cqt(t)[1], rolloff=float(ro))))
    return out


def against(curve, r, key):
    """The rule's value of key at r's recall, interpolated along its sweep."""
    c = sorted(curve, key=lambda x: x['recall'])
    return float(np.interp(r['recall'], [x['recall'] for x in c], [x[key] for x in c]))


def show(name, rs, curve):
    cells = []
    for t, r in zip(TRACKS, rs):
        inside = min(x['recall'] for x in curve[t]) <= r['recall'] <= max(x['recall'] for x in curve[t])
        cells.append(f'{t} rec {r["recall"]:.3f} dP {r["precision"] - against(curve[t], r, "precision"):+.3f}{" " if inside else "*"} '
                     f'dC {r["chord"] - against(curve[t], r, "chord"):+.3f} 3rd {r["third"]:.2f}/{against(curve[t], r, "third"):.2f}')
    dp = np.mean([r['precision'] - against(curve[t], r, 'precision') for t, r in zip(TRACKS, rs)])
    print(f'{name:30s} total {np.mean([r["printed"] for r in rs]):.4f} sung {np.mean([r["total"] for r in rs]):.4f} '
          f'prec {np.mean([r["precision"] for r in rs]):.3f} dP {dp:+.3f} n/f {np.mean([r["notesPerFrame"] for r in rs]):4.1f} | ' + ' | '.join(cells), flush=True)


def main():
    curve = rule_curve()
    print('dP, dC: precision and chord over the rule at the same recall; 3rd: false 3rd harmonics a frame, here/rule; '
          '*: recall outside the rule\'s curve')
    for k, name in ((0, 'no suppression'), (3, 'rule 12'), (5, 'rule 9 (default)')):
        show(name, [curve[t][k] for t in TRACKS], curve)
    for source in sys.argv[1:]:
        bp = source in ('contour', 'note')
        sal = {t: salience(t, smooth=0.2, kind=source) if bp else net.predict(source, t) for t in TRACKS}
        for lo, hi in GRIDS[source if bp else 'net']:
            show(f'{source} harmonics {lo}-{hi}', [measure(t, harmonic_mask.apply(cqsim.cqt(t)[1], sal[t], lo, hi, False, False, 12.0, 30.0)) for t in TRACKS], curve)
            if not bp:
                show(f'{source} everywhere {lo}-{hi}', [measure(t, mask.apply_mask(cqsim.cqt(t)[1], sal[t], lo, hi, 1.0)) for t in TRACKS], curve)


if __name__ == '__main__':
    main()
