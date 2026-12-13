"""Basic Pitch's salience maps at the engine's frame times, on the engine's CQT bins.

Basic Pitch (Spotify, Apache-2.0, 16,782 parameters, ONNX) takes 22,050 Hz audio in 2 s windows and gives three maps
at 86 frames a second: contour (264 bins, 3 a semitone, 27.5 Hz the second of them: multipitch salience), note and
onset (88 keys). CQTProcessor's bins are 3 a semitone from 55 Hz, so CQT bin k is contour bin k + 37.

    salience(track, stem=None, kind='contour')    (frames, NBINS) in 0-1, cached in calibration/neural/cache

usage: python salience.py     checks the bin and time alignment on synthetic tones, and times the model on the CPU
"""
import pathlib
import time

import numpy as np

import cqsim

BP_SR, BP_HOP, BP_WIN, BP_FRAMES = 22050, 256, 43844, 172
EDGE = 15                                   # frames dropped at each end of a window, as Basic Pitch does
KEEP = BP_FRAMES - 2 * EDGE                 # whole frames, where Basic Pitch's own windows drift by a fraction of one
_session = None


def session():
    global _session
    if _session is None:
        import onnxruntime
        import basic_pitch
        p = pathlib.Path(basic_pitch.__file__).parent / 'saved_models' / 'icassp_2022' / 'nmp.onnx'
        _session = onnxruntime.InferenceSession(str(p), providers=['CPUExecutionProvider'])
    return _session


def run_model(x, sr):
    """(contour, note, onset) maps of mono audio; frame i is centred on i * 256 / 22050 s."""
    import soxr
    y = soxr.resample(x, sr, BP_SR).astype(np.float32)
    n = int(np.ceil(len(y) / BP_HOP))
    y = np.concatenate([np.zeros(EDGE * BP_HOP, np.float32), y, np.zeros(BP_WIN + KEEP * BP_HOP, np.float32)])
    starts = np.arange(0, n, KEEP) * BP_HOP
    out = [[], [], []]
    s = session()
    name = s.get_inputs()[0].name
    names = ['StatefulPartitionedCall:0', 'StatefulPartitionedCall:1', 'StatefulPartitionedCall:2']
    for a in range(0, len(starts), 16):
        w = np.stack([y[b:b + BP_WIN] for b in starts[a:a + 16]])[..., None]
        for o, r in zip(out, s.run(names, {name: w})):
            o.append(r[:, EDGE:EDGE + KEEP].reshape(-1, r.shape[-1]))
    return [np.concatenate(o)[:n] for o in out]


def maps(track, stem=None):
    cp = cqsim.CACHE / f'bp-{track}{"-" + stem.replace("/", "_") if stem else ""}.npz'
    if not cp.exists():
        cqsim.CACHE.mkdir(parents=True, exist_ok=True)
        c, n, o = run_model(*cqsim.read_mono(cqsim.source(track, stem)))
        np.savez(cp, contour=c, note=n, onset=o)
    return np.load(cp)


def at_times(m, t):
    """Linear interpolation of a map (frames, bins) at times t."""
    x = np.clip(np.asarray(t) * BP_SR / BP_HOP, 0, len(m) - 1.001)
    i = x.astype(int)
    w = (x - i)[:, None]
    return ((1 - w) * m[i] + w * m[i + 1]).astype(np.float32)


def salience(track, stem=None, kind='contour', smooth=0.0):
    """The map on the CQT's frames and bins, read at the moment each CQT frame is centred on. smooth: seconds of
    centred moving average. The key maps (note, onset) are spread over their semitone's three bins."""
    m = maps(track, stem)[kind]
    if smooth > 0:
        from scipy.ndimage import uniform_filter1d
        m = uniform_filter1d(m, max(1, round(smooth * BP_SR / BP_HOP)), axis=0)
    t, _ = cqsim.cqt(track)
    m = at_times(m, t - cqsim.delay(track))
    if m.shape[1] == 88:
        k = np.arange(cqsim.NBINS) + 36
        return m[:, np.clip(np.round(k / 3).astype(int), 0, 87)]
    return m[:, 37:37 + cqsim.NBINS]


def main():
    sr = 22050
    for midi in (45, 57, 69, 81):
        hz = 440 * 2 ** ((midi - 69) / 12)
        tt = np.arange(4 * sr) / sr
        x = np.where(tt >= 2, sum(0.3 / h * np.sin(2 * np.pi * hz * h * tt) for h in range(1, 7)), 0).astype(np.float32)
        c, n, o = run_model(x, sr)
        row = c[int(3 * sr / BP_HOP)]
        on = np.nonzero(n[:, midi - 21] > 0.5 * n[:, midi - 21].max())[0][0] * BP_HOP / sr
        print(f'MIDI {midi}: contour peak bin {row.argmax()} (expected {3 * (midi - 21) + 1}), {row.max():.2f}; '
              f'key {n[int(3 * sr / BP_HOP)].argmax() + 21}; note on at {on:.3f} s (2.000)')
    x, sr = cqsim.read_mono(cqsim.source('hdiyl'))
    x = np.tile(x, 4)
    t0 = time.perf_counter()
    c, _, _ = run_model(x, sr)
    print(f'{len(x) / sr:.0f} s of audio in {time.perf_counter() - t0:.2f} s on the CPU, {len(c)} frames, '
          f'contour mean {c.mean():.3f}, max {c.max():.2f}')


if __name__ == '__main__':
    main()
