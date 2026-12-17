"""Synthetic drum-and-bass loops at 22,050 Hz, for fixtures and for checking the meter on music with a known answer.

A kick on every downbeat, a snare on the backbeats (4/4: beats 2 and 4; 3/4: none, the 'oom-pah-pah' is in the chords
on 2 and 3), a closed hi-hat on every eighth, and a bass note that changes every bar. Nothing here comes from a recording.
"""
import numpy as np

SAMPLE_RATE = 22050


def _env(n, decay):
    return np.exp(-np.arange(n) / (decay * SAMPLE_RATE))


def _kick(rng):
    n = int(0.25 * SAMPLE_RATE)
    t = np.arange(n) / SAMPLE_RATE
    sweep = 2 * np.pi * np.cumsum(50 + 100 * np.exp(-t / 0.03)) / SAMPLE_RATE
    return 0.9 * np.sin(sweep) * _env(n, 0.08)


def _snare(rng):
    n = int(0.2 * SAMPLE_RATE)
    t = np.arange(n) / SAMPLE_RATE
    return 0.5 * rng.normal(0, 1, n) * _env(n, 0.05) + 0.3 * np.sin(2 * np.pi * 190 * t) * _env(n, 0.04)


def _hat(rng):
    n = int(0.05 * SAMPLE_RATE)
    noise = rng.normal(0, 1, n)
    noise = np.diff(noise, prepend=0)                     # brighter
    return 0.12 * noise * _env(n, 0.012)


def _tone(hz, seconds, level, partials=4):
    n = int(seconds * SAMPLE_RATE)
    t = np.arange(n) / SAMPLE_RATE
    wave = sum(np.sin(2 * np.pi * hz * k * t) / k for k in range(1, partials + 1))
    attack = np.minimum(1.0, np.arange(n) / (0.005 * SAMPLE_RATE))
    return level * wave * attack * _env(n, seconds / 2)


def _add(out, sound, at):
    i = int(round(at * SAMPLE_RATE))
    if i >= len(out):
        return
    m = min(len(sound), len(out) - i)
    out[i:i + m] += sound[:m]


def drum_loop(seconds, bpm, beats_per_bar, seed=0, start=0.5):
    rng = np.random.default_rng(seed)
    out = np.zeros(int(seconds * SAMPLE_RATE))
    beat = 60.0 / bpm
    roots = [55.0, 73.42, 65.41, 49.0]                     # A1, D2, C2, G1
    t, n = start, 0
    while t < seconds:
        position = n % beats_per_bar
        bar = n // beats_per_bar
        root = roots[bar % len(roots)]
        if position == 0:
            _add(out, _kick(rng), t)
            _add(out, _tone(root, beat * beats_per_bar * 0.9, 0.35), t)
        elif beats_per_bar == 4 and position in (1, 3):
            _add(out, _snare(rng), t)
        elif beats_per_bar == 4:
            _add(out, _kick(rng) * 0.6, t)
        else:
            for ratio in (1.5 * 4, 1.25 * 4, 4.0):        # a chord stab on 2 and 3: the waltz's 'pah'
                _add(out, _tone(root * ratio, beat * 0.4, 0.08, partials=2), t)
        _add(out, _hat(rng), t)
        _add(out, _hat(rng) * 0.6, t + beat / 2)
        t += beat
        n += 1
    return 0.5 * out / max(1e-9, np.abs(out).max())
