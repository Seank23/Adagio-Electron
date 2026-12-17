"""Checks dbn.py on synthetic activations: a 3/4 and a 4/4 bar at known tempi, with noise and a little jitter."""
import time
import numpy as np
import dbn

FPS = 50
rng = np.random.default_rng(1)

def synth(bpm, bpb, seconds=60.0, jitter=0.01, noise=0.05, miss=0.1):
    T = int(seconds * FPS)
    pb = np.full(T, 0.01); pd = np.full(T, 0.005)
    t, n, beats = 0.5, 0, []
    while t < seconds - 0.1:
        f = int(round((t + rng.normal(0, jitter)) * FPS))
        if rng.random() > miss:
            pb[f] = 0.9
            if n % bpb == 0:
                pd[f] = 0.8 if rng.random() > miss else 0.1
        beats.append((t, n % bpb + 1))
        t += 60.0 / bpm; n += 1
    pb = np.clip(pb + rng.normal(0, noise, T).clip(0), 0, 0.99)
    pd = np.minimum(pd + rng.normal(0, noise / 2, T).clip(0), pb)
    return pb, pd, beats

for bpm, bpb in [(120, 4), (96, 3), (150, 3), (72, 4), (180, 4)]:
    pb, pd, ref = synth(bpm, bpb)
    t0 = time.time()
    out = dbn.track(pb, pd, FPS, meters=(3, 4))
    out2 = dbn.track(pb, pd, FPS, meters=(2, 3, 4))
    ref_t = np.array([r[0] for r in ref]); ref_down = ref_t[np.array([r[1] for r in ref]) == 1]
    est_down = out['beats'][out['numbers'] == 1]
    hit = np.mean([np.min(np.abs(ref_t - b)) < 0.07 for b in out['beats']])
    dhit = np.mean([np.min(np.abs(ref_down - d)) < 0.07 for d in est_down]) if len(est_down) else 0
    print(f'{bpm} bpm {bpb}/4: meter {out["meter"]} (2,3,4 -> {out2["meter"]}), {len(out["beats"])} beats vs {len(ref)}, '
          f'beats on ref {hit:.2f}, downbeats on ref {dhit:.2f}, median bpm {60/np.median(np.diff(out["beats"])):.1f}, '
          f'{time.time()-t0:.1f}s, logp {out["logp"]}')
