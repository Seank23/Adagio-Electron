"""Synthetic music for training a harmonic suppressor, made on the GPU: pairs of engine CQTs, of the whole mix and of its
fundamentals alone. No recordings, so nothing to license, and the calibration tracks stay unseen.

Each 6 s clip has a key, a progression of ChordPredictor's chord shapes, and a random choice of parts (bass, one or two
chordal instruments, a lead with vibrato, sometimes doubled an octave up), so real notes do sit on other notes'
harmonics as they do in songs. Every instrument gets its own random timbre: rolloff, odd/even balance, resonances,
per-partial jitter, inharmonicity, attack, decay (faster for high partials). Then drums and noise in the mix only, and
one reverb over both.

dense: fuller mixes, nearer a record's. Up to four chordal parts, a higher noise floor, louder drums, and in half the
chords one or two chord tones placed right on harmonic 3, 5, 6 or 7 of the lowest note: real notes a suppressor must keep.

    pool(clips, seed)    (mix, fundamentals) magnitudes, float16 (clips, FRAMES, NBINS), on the GPU
"""
import numpy as np
import torch

import cqsim
from chordsim import TEMPLATES

SR, N = cqsim.SR, cqsim.N
SECONDS = 6.0
STEP = 256                                  # samples between the frames the network sees (32 ms)
LEN = int(SECONDS * SR)
FRAMES = (LEN - N) // STEP + 1
SCALE = [0, 2, 4, 5, 7, 9, 11]


def timbre(rng):
    centres = rng.uniform(np.log2(150), np.log2(3500), rng.integers(0, 5))
    return dict(p=rng.uniform(3, 15), odd=rng.choice([0, 0, 0, rng.uniform(3, 30)]), centres=centres,
                gains=rng.uniform(-12, 15, len(centres)), widths=rng.uniform(0.15, 0.8, len(centres)),
                jitter=rng.uniform(0, 5), inharm=rng.choice([0, 10 ** rng.uniform(-5, -3.5)]),
                attack=10 ** rng.uniform(-2.5, -0.8), decay=rng.choice([0.0, rng.uniform(0.3, 5)]),
                tilt=rng.uniform(0, 0.6), weak=rng.choice([0, 0, 0, rng.uniform(0, 15)]),
                partial_jitter=rng.normal(0, 1, 64))


def add_note(rows, rng, tb, midi, on, dur, level, a4, vib=(0, 0, 0)):
    f0 = a4 * 2 ** ((midi - 69 + rng.normal(0, 0.04)) / 12)
    h = np.arange(1, min(40, int(3990 / f0)) + 1)
    f = f0 * h * np.sqrt(1 + tb['inharm'] * h ** 2)
    ok = f < 3990
    h, f = h[ok], f[ok]
    if not len(h):
        return
    g = -tb['p'] * np.log2(h) - tb['odd'] * (h % 2 == 0) + tb['jitter'] * tb['partial_jitter'][h] + rng.normal(0, 1.5, len(h))
    for c, q, w in zip(tb['centres'], tb['gains'], tb['widths']):
        g = g + q * np.exp(-0.5 * ((np.log2(f) - c) / w) ** 2)
    g[0] -= tb['weak']
    n = len(h)
    dec = tb['decay'] * (1 + tb['tilt'] * (h - 1))
    rows.append(np.stack([f, level * 10 ** (g / 20), np.full(n, on), np.full(n, dur), np.full(n, tb['attack']), dec,
                          np.full(n, vib[0]), np.full(n, vib[1]), np.full(n, vib[2]), rng.uniform(0, 2 * np.pi, n), h == 1], 1))


def clip_rows(rng, dense=False):
    rows = []
    a4 = 440 * 2 ** (rng.uniform(-0.5, 0.5) / 12)
    key = rng.integers(12)
    beat = rng.uniform(0.3, 0.75)
    span = beat * rng.choice([1, 2, 4], p=[0.2, 0.4, 0.4])
    t = -rng.uniform(0, span)
    db = lambda lo, hi: 10 ** (rng.uniform(lo, hi) / 20)
    parts = dict(bass=rng.random() < 0.8, comp=rng.choice([0, 1, 2], p=[0.15, 0.5, 0.35]), lead=rng.random() < 0.75)
    if dense:
        parts['comp'] = rng.choice([1, 2, 3, 4], p=[0.2, 0.35, 0.3, 0.15])
    if not parts['bass'] and not parts['comp']:
        parts['lead'] = True
    bass, lead = timbre(rng), timbre(rng)
    comps = [(timbre(rng), db(-18, 0), rng.integers(46, 66), rng.choice([1, 2, 4, 99]), rng.random() < 0.2) for _ in range(parts['comp'])]
    lb, ll = db(-10, 4), db(-10, 4)
    double, lead_pitch = rng.random() < 0.2, rng.integers(52, 80)
    while t < SECONDS:
        deg = rng.integers(7)
        root = (key + SCALE[deg]) % 12
        if rng.random() < 0.75:                             # a diatonic stack of thirds
            size = rng.choice([3, 4, 5], p=[0.5, 0.35, 0.15])
            pcs = [(key + SCALE[(deg + 2 * k) % 7]) % 12 for k in range(size)]
        else:
            pcs = [(root + i) % 12 for i in TEMPLATES[rng.integers(len(TEMPLATES))][1]]
        if parts['bass']:
            b, division = t, beat * rng.choice([0.5, 1, 2, 4])
            while b < t + span:
                pc = root if rng.random() < 0.7 else rng.choice(pcs)
                add_note(rows, rng, bass, 33 + (pc - 33) % 12 + 12 * (rng.random() < 0.2), b, min(division * rng.uniform(0.6, 1), t + span - b), lb * db(-3, 3), a4)
                b += division
        for tb, level, centre, division, arp in comps:
            voicing = sorted({int(centre + (pc - centre) % 12 + 12 * rng.choice([-1, 0, 1], p=[0.15, 0.6, 0.25])) for pc in pcs if rng.random() < 0.9}
                             | ({int(centre + (root - centre) % 12 + 12)} if rng.random() < 0.3 else set()))
            d = min(span, beat * division / 2)
            b = t
            while b < t + span - 0.02:
                for k, m in enumerate(voicing):
                    if arp and rng.random() < 0.4:
                        continue
                    on = b + (k * d / max(1, len(voicing)) if arp else rng.uniform(0, 0.015))
                    add_note(rows, rng, tb, m, on, max(0.08, b + d - on) * rng.uniform(0.7, 1.05), level * db(-4, 3), a4)
                b += d
        if dense and rng.random() < 0.5:
            low = 33 + (root - 33) % 12 + 12 * rng.integers(0, 2)
            on_harmonic = [low + i for i in (19, 28, 31, 34) if (low + i) % 12 in pcs]
            for m in rng.permutation(on_harmonic)[:rng.integers(1, 3)]:
                tb, level = comps[rng.integers(len(comps))][:2]
                add_note(rows, rng, tb, int(m), t + rng.uniform(0, 0.015), span * rng.uniform(0.5, 1), level * db(-8, 4), a4)
        if parts['lead']:
            b = t
            while b < t + span:
                d = beat * rng.choice([0.25, 0.5, 1, 2], p=[0.2, 0.4, 0.3, 0.1])
                lead_pitch = int(np.clip(lead_pitch + rng.integers(-5, 6), 48, 88))
                allowed = set(pcs) if rng.random() < 0.5 else {(key + s) % 12 for s in SCALE}
                while lead_pitch % 12 not in allowed:
                    lead_pitch += 1
                if rng.random() < 0.85:
                    vib = (rng.uniform(4, 7), rng.uniform(0, 0.4), rng.uniform(0, 6.28)) if rng.random() < 0.6 else (0, 0, 0)
                    level = ll * db(-4, 3)
                    add_note(rows, rng, lead, lead_pitch, b, d * rng.uniform(0.6, 1), level, a4, vib)
                    if double:
                        add_note(rows, rng, lead, lead_pitch + 12, b, d * 0.9, level * db(-12, 0), a4, vib)
                b += d
        t += span
    return np.concatenate(rows), beat


def render(rows, dev):
    """(mix, fundamentals) audio of one clip's partials."""
    t = torch.arange(LEN, device=dev, dtype=torch.float32) / SR
    out = torch.zeros(2, LEN, device=dev)
    R = torch.from_numpy(rows.astype(np.float32)).to(dev)
    for r in R.split(384):
        f, a, on, dur, att, dec, vr, vd, vp, ph, first = [c[:, None] for c in r.T]
        rel = t - on
        dev_ratio = (2 ** (vd / 12) - 1)
        wob = torch.where(vr > 0, -dev_ratio * torch.cos(2 * np.pi * vr * t + vp) / (2 * np.pi * vr.clamp(min=1)), 0.0)
        env = (rel / att).clamp(0, 1) * torch.exp(-dec * rel.clamp(min=0)) * torch.exp(-(rel - dur).clamp(min=0) / 0.03)
        x = a * env * torch.sin(2 * np.pi * f * (t + wob) + ph)
        out[0] += x.sum(0)
        out[1] += (x * first).sum(0)
    return out


def finish(rng, x, beat, dev, dense=False):
    """Reverb over both, then drums and noise in the mix."""
    if rng.random() < 0.7:
        n = int(SR * rng.uniform(0.2, 1.5))
        ir = torch.randn(n, device=dev) * torch.exp(-6.9 * torch.arange(n, device=dev) / n)
        ir *= 10 ** (rng.uniform(-30, -8) / 20) / ir.norm()
        ir[0] = 1.0
        size = LEN + n
        x = torch.fft.irfft(torch.fft.rfft(x, size) * torch.fft.rfft(ir, size), size)[:, :LEN]
    rms = x[0].pow(2).mean().sqrt() + 1e-6
    mix = x[0]
    t = torch.arange(LEN, device=dev) / SR
    if rng.random() < 0.65:
        level = rms * 10 ** (rng.uniform(-6, 12) / 20 if dense else rng.uniform(-12, 8) / 20)
        b = -rng.uniform(0, beat)
        k = 0
        noise = torch.randn(LEN, device=dev)
        tone = torch.nn.functional.avg_pool1d(noise[None, None], 5, 1, 2)[0, 0] * 2
        while b < SECONDS:
            rel = (t - b).clamp(min=0)
            gate = (t >= b).float()
            if k % 4 == 0:
                f0, f1 = rng.uniform(40, 70), rng.uniform(60, 200)
                mix = mix + level * 2 * gate * torch.exp(-rel * 14) * torch.sin(2 * np.pi * (f0 * rel + f1 * 0.03 * (1 - torch.exp(-rel / 0.03))))
            if k % 4 == 2:
                mix = mix + level * 1.5 * gate * torch.exp(-rel * 18) * (tone + 0.5 * torch.sin(2 * np.pi * 190 * rel))
            mix = mix + level * 0.5 * gate * torch.exp(-rel * 50) * noise
            b += beat / 2
            k += 1
    if dense:                                               # breath, room and cymbals: noise falling 0-6 dB an octave
        F = torch.fft.rfft(torch.randn(LEN, device=dev))
        F *= (torch.arange(len(F), device=dev) + 100.0) ** -rng.uniform(0, 1)
        hiss = torch.fft.irfft(F, LEN)
        mix = mix + rms * 10 ** (rng.uniform(-40, -6) / 20) * hiss / hiss.std()
    else:
        mix = mix + rms * 10 ** (rng.uniform(-60, -22) / 20) * torch.randn(LEN, device=dev)
    if rng.random() < 0.25:                                 # a little saturation, as a mastered record has
        d = rng.uniform(0.2, 1.0) / (3 * rms)
        mix = torch.tanh(mix * d) / d
    return torch.stack([mix, x[1]])


def pool(clips, seed, dev='cuda', log=None, dense=False):
    rng = np.random.default_rng(seed)
    torch.manual_seed(seed)
    K = torch.from_numpy(cqsim.kernel_fft()).to(dev).T
    out = torch.zeros((2, clips, FRAMES, cqsim.NBINS), dtype=torch.float16, device=dev)
    for c in range(clips):
        rows, beat = clip_rows(rng, dense)
        x = finish(rng, render(rows, dev), beat, dev, dense)
        x = x / (x[0].abs().max() + 1e-6)
        X = torch.fft.fft(x.unfold(1, N, STEP))[..., :N // 2]
        out[:, c] = (X @ K).abs() * 1.0
        if log and c % 2000 == 1999:
            log(f'{c + 1} clips')
    return out[0], out[1]
