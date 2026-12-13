"""Every metric column of learned suppressors against the engine's defaults, per track, then the network's CPU cost.

usage: python compare.py MODEL[:lo-hi] ...     default 0.05-0.3, on harmonic candidates only
"""
import sys
import time

import numpy as np
import torch

import cqsim
import harmonic_mask
import mask
import net


def main():
    base = mask.evaluate(mask.run)
    mask.report('defaults', base)
    for arg in sys.argv[1:]:
        name, _, rng = arg.partition(':')
        lo, hi = (float(x) for x in (rng or '0.05-0.3').split('-'))
        m = {t: net.predict(name, t) for t in cqsim.TRACKS}
        mask.report(f'{name} {lo}-{hi}', mask.evaluate(lambda t: harmonic_mask.spectrum_run(
            t, harmonic_mask.apply(cqsim.cqt(t)[1], m[t], lo, hi, False, False, 12.0, 30.0))), base)
    n = net.load(sys.argv[1].partition(':')[0]).cpu()
    t, S = cqsim.cqt('tom')
    x = net.features(torch.from_numpy(S[None, ::net.STRIDE]))
    for threads in (1, 8):
        torch.set_num_threads(threads)
        with torch.no_grad():
            n(x[:, :, :200])
            t0 = time.perf_counter()
            for a in range(0, x.shape[2], 200):
                n(x[:, :, a:a + 200])
        print(f'CPU, {threads} threads: {(time.perf_counter() - t0) / t[-1] * 60:.2f} s a minute of audio at 31 frames a second '
              f'({sum(p.numel() for p in n.parameters())} parameters)')


if __name__ == '__main__':
    main()
