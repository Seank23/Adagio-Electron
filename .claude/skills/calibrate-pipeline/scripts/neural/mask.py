"""A salience mask stage for constantQ, before PeakExtractor, scored on the calibration tracks.

Each peak of the spectrum is brought down toward the line between its valleys (as CQTHarmonicSuppressor does, so no
notches and no new peaks) by how little salience the model gives it: kept whole at `hi`, gone at `lo`.

    run(track, sal, lo, hi, rule=True, peak={}, **stage settings)    the frames
    table(variants)                                                  scores, beside the engine's defaults

usage: python mask.py     the first sweep
"""
import functools

import numba as nb
import numpy as np

import cqsim
from metric import TOLERANCE
from salience import salience

SUNG = tuple('hdiyl-8' if t == 'hdiyl' else t for t in cqsim.TRACKS)   # each track, HDIYL at the sung octave
COLS = ('total', 'melody', 'harmony', 'precision', 'chord', 'key', 'scale')


@nb.njit(cache=True)
def apply_mask(S, sal, lo, hi, strength):
    out = S.astype(np.float64)
    for f in range(len(out)):
        s = out[f]
        for k in range(1, len(s) - 1):
            if not cqsim.is_max(s, k):
                continue
            v = max(sal[f, k - 1], sal[f, k], sal[f, k + 1])
            keep = min(1.0, max(0.0, (v - lo) / max(hi - lo, 1e-9)))
            if keep >= 1:
                continue
            a = k
            while a > 0 and s[a - 1] < s[a]:
                a -= 1
            b = k
            while b < len(s) - 1 and s[b + 1] <= s[b]:
                b += 1
            base = s[a] + (s[b] - s[a]) * (k - a) / (b - a)
            cqsim.lower_hill(s, k, base + keep * (s[k] - base), strength)
    return out


@functools.lru_cache(None)
def ruled(track, **kw):
    return cqsim.suppress(cqsim.cqt(track)[1], **kw)


def run(track, sal=None, lo=0.0, hi=0.0, strength=1.0, rule=True, peak=None, **stage):
    t, S = cqsim.cqt(track)
    S = ruled(track) if rule else S
    if sal is not None:
        S = apply_mask(S, sal, lo, hi, strength)
    P, n = cqsim.peaks(S, **(peak or {}))
    return cqsim.track_notes(P, n, t, cqsim.TRACKS[track][2], **stage)


def false_notes(track, frames):
    """Per frame: notes outside the chord, melody and bass; those of them 19 semitones above a real note."""
    ref = cqsim.reference(track)
    wrong = third = count = 0
    for f in frames[::4]:
        if not ref.locate(f['t']) or ref.in_solo(f['t']):
            continue
        w = (f['t'] + TOLERANCE[0], f['t'] + TOLERANCE[1])
        ok = {p for c in ref.chords_within(*w) for p in ref.truth.chords[c][1]}
        ok |= {m % 12 for part in ('melody', 'bass') for m in ref.notes_within(*w, part)}
        mids = {q[0] for q in f['notes']}
        bad = [m for m in mids if m % 12 not in ok]
        wrong += len(bad)
        third += sum(m - 19 in mids and (m - 19) % 12 in ok for m in bad)
        count += 1
    return wrong / count, third / count


def evaluate(make, tracks=tuple(cqsim.TRACKS)):
    """make(track) -> frames. {track: scores}; HDIYL also at the sung octave ('hdiyl-8')."""
    out = {}
    for track in tracks:
        frames = make(track)
        wrong, third = false_notes(track, frames)
        out[track] = {**cqsim.score(track, frames), 'false': wrong, 'third': third}
        if track == 'hdiyl':
            out['hdiyl-8'] = {**cqsim.score(track, frames, True), 'false': wrong, 'third': third}
    return out


def report(name, r, base=None):
    mean = np.mean([r[t]['total'] for t in cqsim.TRACKS])
    mean8 = np.mean([r[t]['total'] for t in SUNG])
    print(f'{name}: mean {mean:.4f}, sung octave {mean8:.4f}')
    for t, x in r.items():
        print(f'   {t:8s}' + ' '.join(f'{c[:4]} {x[c]:.3f}' + (f'({x[c] - base[t][c]:+.3f})' if base else '') for c in COLS)
              + f'  n/f {x["notesPerFrame"]:.1f}  false {x["false"]:.2f}  3rd {x["third"]:.2f}', flush=True)
    return mean, mean8


def main():
    base = evaluate(run)
    report('defaults', base)
    sals = {k: {t: salience(t, smooth=0.2, kind=k) for t in cqsim.TRACKS} for k in ('contour', 'note')}
    report('no suppression at all', evaluate(lambda t: run(t, rule=False)), base)
    rows = []
    for kind in ('contour', 'note'):
        for rule in (True, False):
            for lo, hi in ((0.05, 0.1), (0.05, 0.2), (0.1, 0.2), (0.1, 0.3), (0.15, 0.3), (0.2, 0.3), (0.2, 0.4)):
                r = evaluate(lambda t: run(t, sals[kind][t], lo, hi, rule=rule))
                rows.append((np.mean([r[t]['total'] for t in cqsim.TRACKS]), kind, rule, lo, hi, r))
                m8 = np.mean([r[t]['total'] for t in SUNG])
                print(f'{kind:8s} rule {"on " if rule else "off"} {lo:.2f}-{hi:.2f}  mean {rows[-1][0]:.4f}  sung {m8:.4f}   '
                      + '  '.join(f'{t} {r[t]["total"]:.3f} p{r[t]["precision"]:.3f} 3rd{r[t]["third"]:.2f}' for t in cqsim.TRACKS), flush=True)
    best = max(rows, key=lambda x: x[0])
    report(f'best: {best[1:5]}', best[5], base)


if __name__ == '__main__':
    main()
