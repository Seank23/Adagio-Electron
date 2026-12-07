"""Why the key column moves with the suppressor. KeyDetector (Scale Match, modes) on its own, fed each frame's class
weights and chord root, so the two can come from different suppressors.

usage: python keystudy.py MODEL ...
"""
import sys
from collections import Counter

import numpy as np

import cqsim
import harmonic_mask
import mask
import net

NAMES = cqsim.ENGINE_NAMES
STEPS = cqsim.STEPS


def inputs(track, S):
    P, n = cqsim.peaks(S)
    _, _, key, chord, heard = cqsim._track(P, n, cqsim.cqt(track)[0], cqsim.TRACKS[track][2], cqsim.TPL, STEPS, cqsim.TELL, **cqsim.TRACK)
    return heard, np.concatenate([[-1], chord[:-1, 0]]), key


def detect(heard, roots, window=50.0, root_weight=1.0, modes=True, margin=0.3, warm_up=30.0, hold=15.0, ratio=1.5):
    """Per frame: (scale, name, modal name or None, stage that decided), and the pair's lead in the major's favour."""
    dt, decay = cqsim.DT, np.exp(-cqsim.DT / (window / 3))
    c, r = np.zeros(12), np.zeros(12)
    out, lead = [], np.full(len(heard), np.nan)
    scale, scale_s, heard_s = -1, 0.0, 0.0
    in_scale = np.array([[(p - k) % 12 in STEPS for p in range(12)] for k in range(12)], float)
    for f in range(len(heard)):
        c = c * decay + heard[f]
        r = r * decay
        if roots[f] >= 0:
            r[roots[f]] += dt
        if c.sum() <= 0:
            out.append((-1, '', None, 'none'))
            continue
        h, q = c / c.sum(), r / max(r.sum(), 1e-12)
        heard_s += dt
        best = int(np.argmax(in_scale @ h))
        scale_s = scale_s + dt if best == scale else 0.0
        scale = best
        rel = (best + 9) % 12
        lead[f] = h[best] + root_weight * q[best] - h[rel] - root_weight * q[rel]
        minor, modal, why = lead[f] < 0, None, 'pair'
        if modes and heard_s >= warm_up and scale_s >= hold:
            to = (best + STEPS[:6]) % 12
            sc = h[to] + 0.5 * h[(to + 7) % 12] + 0.5 * h[(best + STEPS[(np.arange(6) + 2) % 7]) % 12]
            d, pair = int(np.argmax(sc)), 5 if minor else 0
            if d != pair and sc[d] > (1 + margin) * sc[pair]:
                if d in (0, 5):
                    minor, why = d == 5, 'plain switch'
                else:
                    t, (a, b), mn = to[d], cqsim.TELL[d], d in (1, 2)
                    if (h[(t + 3) % 12] > h[(t + 4) % 12]) == mn and h[(t + a) % 12] >= 0.02 and h[(t + a) % 12] > ratio * h[(t + b) % 12]:
                        minor, modal, why = mn, f'{NAMES[t]} {cqsim.MODES[d]}', 'mode'
        out.append((best, f'{NAMES[rel] if minor else NAMES[best]} {"Minor" if minor else "Major"}', modal, why))
    return out, lead


def credit(track, out):
    ref = cqsim.reference(track)
    t = cqsim.cqt(track)[0]
    return float(np.mean([ref.key_credit(x, o[1], o[2]) for o, x in zip(out, t) if ref.locate(x)]))


def spectra(models):
    out = {'none': lambda t: cqsim.cqt(t)[1].astype(float), 'rule': mask.ruled}
    for m in models:
        out[m] = lambda t, m=m: harmonic_mask.apply(cqsim.cqt(t)[1], net.predict(m, t), 0.05, 0.3, False, False, 12.0, 30.0)
    return out


def main():
    for track in cqsim.TRACKS:
        t = cqsim.cqt(track)[0]
        got = {n: inputs(track, f(track)) for n, f in spectra(sys.argv[1:]).items()}
        print(f'\n=== {track}')
        for n, (heard, roots, key) in got.items():
            out, lead = detect(heard, roots)
            same = np.mean([(o[0] >= 0) == (k[0] >= 0) and (o[0] < 0 or o[1].split()[0] == NAMES[k[0]]) for o, k in zip(out, key)])
            T = len(out)
            print(f'{n:9s} credit {credit(track, out):.3f} (agrees with the pipeline {same:.3f}) scales '
                  + ', '.join(f'{NAMES[a]} {b / T:.0%}' for a, b in Counter(o[0] for o in out).most_common(3) if a >= 0) + '; names '
                  + ', '.join(f'{a} {b / T:.0%}' for a, b in Counter(o[2] or o[1] for o in out).most_common(5)))
            h = heard.sum(0) / heard.sum()
            q = np.bincount(roots[roots >= 0], minlength=12) / (roots >= 0).sum()
            print('          notes ' + ' '.join(f'{a}{100 * x:.0f}' for a, x in zip(NAMES, h)) + ' | roots ' + ' '.join(f'{a}{100 * x:.0f}' for a, x in zip(NAMES, q)))
            print(f'          |pair lead| under 0.02 on {np.nanmean(np.abs(lead) < 0.02):.0%} of frames, under 0.05 on {np.nanmean(np.abs(lead) < 0.05):.0%}')
            step = 10 if T < 10000 else 30
            print('          by time: ' + ' '.join(Counter((o[2] or o[1]).replace(' Major', '').replace(' Minor', 'm') for o in out[int(a / t[0]):int((a + step) / t[0])]).most_common(1)[0][0].replace(' ', '-')
                                                   for a in range(0, int(t[-1]) - step // 2, step)))
        for m in sys.argv[1:]:
            print(f'swap {m}: its notes + rule roots {credit(track, detect(got[m][0], got["rule"][1])[0]):.3f}; '
                  f'rule notes + its roots {credit(track, detect(got["rule"][0], got[m][1])[0]):.3f}')


if __name__ == '__main__':
    main()
