"""Follow-ups to keydiag.py: whether the deciding notes a suppressor removes were in the score, where the credit is lost
(opening seconds or later), and KeyDetector's tonic margin and warm-up swept for each suppressor.

usage: python keyfix.py MODEL ...
"""
import sys

import numpy as np

import cqsim
from keydiag import PAIRS, ungated
from keystudy import NAMES, credit, detect, inputs, spectra
from separate_notes import allowed_classes


def main():
    models = sys.argv[1:]
    data = {}
    for track, (true, _, own, other) in PAIRS.items():
        t, ref = cqsim.cqt(track)[0], cqsim.reference(track)
        sp = {n: f(track) for n, f in spectra(models).items()}
        data[track] = {n: inputs(track, S)[:2] for n, S in sp.items()}
        runs = {n: ungated(track, S) for n, S in sp.items()}
        for m in models:
            c = {own: [0, 0, 0, 0], other: [0, 0, 0, 0]}        # removed real, removed false, kept or added real, false
            for i in range(0, len(t), 4):
                if not ref.locate(t[i]):
                    continue
                ok = allowed_classes(ref, t[i])
                was, now = {x[0] for x in runs['rule'][i]['notes']}, {x[0] for x in runs[m][i]['notes']}
                for p in c:
                    c[p][0 if p in ok else 1] += sum(x % 12 == p for x in was - now)
                    c[p][2 if p in ok else 3] += sum(x % 12 == p for x in now)
            print(f'{track} rule -> {m}: ' + '; '.join(f'{NAMES[p]} removed {a} in the score, {b} not (remaining {x} / {y})' for p, (a, b, x, y) in c.items()))
        for lo, hi in ((0, 15), (15, 1e9)):
            sel = np.array([ref.locate(x) is not None and lo <= x < hi for x in t])
            print(f'   {lo}-{"end" if hi > 1e6 else hi} s: ' + '  '.join(
                f'{n} {np.mean([ref.key_credit(x, o[1], o[2]) for o, x, s in zip(detect(*data[track][n])[0], t, sel) if s]):.3f}' for n in data[track]))
    print('\nkey credit (hdiyl / tom / carino, mean)')
    for kw in [dict(modes=False)] + [dict(margin=a, warm_up=w) for w in (30.0, 15.0) for a in (0.3, 0.2, 0.15, 0.1, 0.05, 0.0)]:
        cells = []
        for n in ['rule'] + models:
            v = [credit(tr, detect(*data[tr][n], **kw)[0]) for tr in PAIRS]
            cells.append(f'{n} ' + '/'.join(f'{x:.3f}' for x in v) + f' {np.mean(v):.3f}')
        print(f'{str(kw):38s}' + '   '.join(cells), flush=True)


if __name__ == '__main__':
    main()
