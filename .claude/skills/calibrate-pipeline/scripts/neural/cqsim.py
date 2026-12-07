"""The constantQ pipeline in Python (numba), from audio to notes, key and chords, so a change anywhere in it can be
scored offline in a second or two. Each function follows its stage in engine/src/Analysis/Stages at constantQ's defaults:

    cqt(track)                  CQTProcessor (Hann, 55 Hz, 36 bins an octave), cached in calibration/neural/cache
    suppress(S, ...)            CQTHarmonicSuppressor
    peaks(S, ...)               PeakExtractor, log axis
    track_notes(P, n, t, ...)   PresenceFilter -> NoteDetector -> KeyDetector (Scale Match, modes) -> KeyGate ->
                                ChordPredictor (templates)

usage: calibration/.venv/Scripts/python cqsim.py TRACK RUN.json [--no-modes]
       checks the replica against a run the engine made at the same settings. TRACK: hdiyl, tom, carino or itl.
"""
import functools
import json
import os
import pathlib
import sys

import numba as nb
import numpy as np

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import workspace  # noqa: E402
from chordsim import TEMPLATES  # noqa: E402
from metric import Reference, score_frames  # noqa: E402
from truth import ENGINE_NAMES, Truth  # noqa: E402

ROOT = HERE.parents[4]
EXAMPLES = HERE.parents[1] / 'examples'
CACHE = ROOT / 'calibration' / 'neural' / 'cache'
# workspace, stem folder, A4 of the calibration runs
TRACKS = {'hdiyl': ('how-deep-is-your-love', 'HowDeepIsYourLove', 441.0),
          'tom': ('take-on-me', 'TakeOnMe', 437.0),
          'carino': ('carino', 'TheMarias-Carino', 440.0),
          'itl': ('its-too-late', 'ItsTooLate', 437.0)}

SR, N, HOP, BPO, FMIN = 8000, 8192, 64, 36, 55.0
FMAX = min(4000.0, SR * 0.5 / 2 ** (0.5 / BPO))
NBINS = int(np.floor(BPO * np.log2(FMAX / FMIN))) + 1
Q = 1.0 / (2 ** (1.0 / BPO) - 1.0)
SPARSITY = 0.005
DT = HOP / SR
# An MP3 decodes with its codec delay left on, in playback too. Until 2026-12-06 the analysis stream also ran late, by its
# resampler's 1024 source samples (23 ms at 44.1 kHz): ADAGIO_OLD_DELAY=1 puts that back, to match a run from before.
RESAMPLER_DELAY = 1024 if os.environ.get('ADAGIO_OLD_DELAY') else 0
MP3_DELAY = {'carino': 2257}

PEAK = dict(min_freq=50.0, max_freq=2000.0, min_prom=0.9, min_snr=7.0, min_dist=0.75, nb_span=2.5, nb_db=10.0,
            max_peaks=16)
SUPPRESS = dict(harmonics=7, match_cents=30.0, rolloff=9.0, keep=6.0, strength=1.0, root_db=12.0, octaves=False)
TRACK = dict(presence=0.2, octave_hold=1.0, key_window=50.0, root_weight=1.0, modes=True, margin=0.3, warm_up=30.0,
             change_hold=15.0, mode_ratio=1.5, gate_hold=0.3, adjacent=1, chord_window=0.5, cost=0.09, bonus=1.0,
             bass_below=160.0, chord_hold=0.25)


# --- audio and CQT --------------------------------------------------------------------------------------------------

def read_mono(path):
    import soundfile as sf
    x, sr = sf.read(str(path), dtype='float32', always_2d=True)
    return x.mean(axis=1), sr


def preprocess(x, sr):
    """AnalysisService::Preprocess: a 12th-order Butterworth at the new Nyquist, then resampled."""
    import soxr
    from scipy.signal import butter, sosfilt
    if sr > SR:
        x = sosfilt(butter(12, SR / 2, fs=sr, output='sos'), x).astype(np.float32)
    return soxr.resample(x, sr, SR, quality='VHQ').astype(np.float32)


def kernel_fft():
    """(NBINS, N/2 complex): each kernel's conjugate spectrum, with only the span over SPARSITY of its peak kept."""
    K = np.zeros((NBINS, N // 2), np.complex64)
    gain = None
    for k in range(NBINS):
        f = FMIN * 2 ** (k / BPO)
        nk = int(np.ceil(Q * SR / f))
        s = (N - nk) // 2
        w = np.hanning(nk)
        gain = w.mean() if gain is None else gain
        h = np.zeros(N, complex)
        h[s:s + nk] = w / nk * np.exp(2j * np.pi * f / SR * (np.arange(s, s + nk) - N / 2))
        F = np.fft.fft(h)[:N // 2]
        on = np.nonzero(np.abs(F) >= SPARSITY * np.abs(F).max())[0]
        K[k, on[0]:on[-1] + 1] = np.conj(F[on[0]:on[-1] + 1])
    return K * np.float32(np.hanning(N).mean() / gain)


def cqt_of(y, times, K=None, batch=1024):
    """The engine's CQT magnitudes of 8 kHz audio y, one frame centred on each time."""
    import torch
    dev = 'cuda' if torch.cuda.is_available() else 'cpu'
    K = torch.from_numpy(kernel_fft() if K is None else K).to(dev)
    pad = torch.from_numpy(np.concatenate([y, np.zeros(N + 1, np.float32)])).to(dev)
    start = torch.from_numpy(np.clip((np.asarray(times) * SR - N / 2).astype(np.int64), 0, len(y))).to(dev)
    idx = torch.arange(N, device=dev)
    out = []
    for a in range(0, len(start), batch):
        X = torch.fft.fft(pad[start[a:a + batch, None] + idx])[:, :N // 2]
        out.append((X @ K.T).abs().cpu().numpy())
    return np.concatenate(out).astype(np.float32)


def step_times(wav_sr, seconds):
    """The playhead after each stepFrame: one analysis hop, in whole source samples."""
    step = round(HOP * wav_sr / SR) / wav_sr
    return np.arange(1, int(seconds / step) + 1) * step


def source(track, stem=None):
    work, stems, a4 = TRACKS[track]
    if stem:
        return ROOT / 'calibration' / 'stems' / stems / stem
    return workspace.load(EXAMPLES / work)['wav']


def delay(track):
    """Seconds between an engine frame's time and the moment of the recording its CQT is centred on."""
    return RESAMPLER_DELAY / (48000 if track in MP3_DELAY else 44100) + MP3_DELAY.get(track, 0) / 48000


def cqt(track, stem=None):
    """(frame times, magnitudes) of a track, or of one of its stems."""
    CACHE.mkdir(parents=True, exist_ok=True)
    cp = CACHE / f'cqt{"-late" if RESAMPLER_DELAY else ""}-{track}{"-" + stem.replace("/", "_") if stem else ""}.npz'
    if not cp.exists():
        x, sr = read_mono(source(track, stem))
        late = delay(track)
        t = step_times(sr, len(x) / sr + MP3_DELAY.get(track, 0) / 48000)
        x = np.concatenate([np.zeros(round(late * sr), np.float32), x])
        np.savez(cp, t=t, S=cqt_of(preprocess(x, sr), t))
    z = np.load(cp)
    return z['t'], z['S']


# --- CQTHarmonicSuppressor ------------------------------------------------------------------------------------------

@nb.njit(cache=True)
def is_max(s, i):
    return 0 < i < len(s) - 1 and s[i] > s[i - 1] and s[i] >= s[i + 1]


@nb.njit(cache=True)
def parabolic(s, i):
    if i <= 0 or i >= len(s) - 1:
        return float(i)
    d = s[i - 1] - 2 * s[i] + s[i + 1]
    return float(i) if abs(d) < 1e-6 else i + 0.5 * (s[i - 1] - s[i + 1]) / d


@nb.njit(cache=True)
def lower_hill(s, k, level, strength):
    """Attenuate: bring the hill at k down toward the line between its valleys, so that its top is at level."""
    lo = k
    while lo > 0 and s[lo - 1] < s[lo]:
        lo -= 1
    hi = k
    while hi < len(s) - 1 and s[hi + 1] <= s[hi]:
        hi += 1
    slope = (s[hi] - s[lo]) / (hi - lo)
    a = s[lo]
    base = a + slope * (k - lo)
    if s[k] <= base:
        return
    g = min(1.0, max(0.0, (level - base) / (s[k] - base)))
    g = 1 - strength * (1 - g)
    for i in range(lo + 1, hi):
        b = a + slope * (i - lo)
        if s[i] > b:
            s[i] = b + g * (s[i] - b)


@nb.njit(cache=True)
def _suppress(S, harmonics, match_cents, rolloff, keep, strength, root_db, octaves):
    out = S.astype(np.float64)
    for f in range(out.shape[0]):
        s = out[f]
        floor = np.median(s) * 10 ** (root_db / 20)
        for k in range(len(s)):
            if not is_max(s, k) or s[k] < floor:
                continue
            root = parabolic(s, k)
            level = s[k]
            for h in range(2, harmonics + 2):
                l2 = np.log2(h)
                if not octaves and l2 - np.floor(l2) < 0.01:
                    continue
                target = root + BPO * l2
                if target >= len(s) - 1:
                    continue
                w = match_cents * BPO / 1200
                best, best_d = -1, w
                for i in range(int(np.ceil(target - w)) - 1, int(np.floor(target + w)) + 2):
                    if is_max(s, i):
                        d = abs(parabolic(s, i) - target)
                        if d <= w and (best == -1 or d < best_d):
                            best, best_d = i, d
                if best == -1:
                    continue
                credit = level * 10 ** ((keep - rolloff * l2) / 20)
                lower_hill(s, best, np.sqrt(max(0.0, s[best] ** 2 - credit ** 2)), strength)
    return out


def suppress(S, **kw):
    return _suppress(S, **{**SUPPRESS, **kw})


# --- PeakExtractor --------------------------------------------------------------------------------------------------

@nb.njit(cache=True)
def db(x):
    return 20 * np.log10(max(x, 1e-12))


@nb.njit(cache=True)
def log_top(s, i):
    a, b, c = db(s[i - 1]), db(s[i]), db(s[i + 1])
    d = a - 2 * b + c
    if abs(d) < 1e-6:
        return float(i), float(s[i])
    x = 0.5 * (a - c) / d
    return i + x, 10 ** ((b - 0.25 * (a - c) * x) / 20)


@nb.njit(cache=True)
def _peaks(S, min_freq, max_freq, min_prom, min_snr, min_dist, nb_span, nb_db, max_peaks):
    T, B = S.shape
    P = np.zeros((T, max_peaks, 3))          # Hz, magnitude, score
    count = np.zeros(T, np.int64)
    half = 17                                # 36 log2(1.4) bins, the whitening window's half width
    first = max(1, int(np.ceil(BPO * np.log2(min_freq / FMIN))))
    last = min(B - 2, int(np.floor(BPO * np.log2(max_freq / FMIN))))
    ratio = 10 ** (nb_db / 20)
    nb_bins = nb_span * BPO / 12
    for f in range(T):
        s = S[f]
        cand = np.zeros((B, 5))              # bin, height, prominence, floor dB, score
        n = 0
        for i in range(first, last + 1):
            if not is_max(s, i):
                continue
            b, height = log_top(s, i)
            lo = i
            while lo > 0 and i - lo < half and s[lo - 1] < s[lo]:
                lo -= 1
            hi = i
            while hi + 1 < B and hi - i < half and s[hi + 1] <= s[hi]:
                hi += 1
            prom = height - max(s[lo], s[hi])
            if prom <= 0:
                continue
            med = np.median(s[max(0, i - half):min(B, i + half + 1)])
            floor = db(med)
            if db(height) - floor < min_snr or prom < min_prom * med:
                continue
            hz = FMIN * 2 ** (b / BPO)
            if hz < min_freq or hz > max_freq:
                continue
            louder = False
            if nb_span > 0:
                for j in range(max(1, int(np.floor(b - nb_bins))), min(B - 2, int(np.ceil(b + nb_bins))) + 1):
                    if j != i and is_max(s, j):
                        bj, hj = log_top(s, j)
                        if hj > height * ratio and abs(bj - b) <= nb_bins:
                            louder = True
                            break
            if louder:
                continue
            cand[n] = np.array([b, height, prom, floor, 0.0])
            n += 1
        if n == 0:
            continue
        top = max(s[first:last + 1].max(), cand[:n, 1].max())
        for c in range(n):
            snr = min(1.0, max(0.0, (db(cand[c, 1]) - cand[c, 3]) / 60))
            pr = min(1.0, max(0.0, (db(cand[c, 2]) - cand[c, 3]) / 60))
            cand[c, 4] = 0.25 * snr + 0.30 * min(1.0, cand[c, 1] / top) + 0.45 * pr
        chosen = []
        for c in np.argsort(-cand[:n, 4]):
            if len(chosen) >= max_peaks:
                break
            ok = True
            for o in chosen:
                if abs(cand[c, 0] - cand[o, 0]) * 12 / BPO < min_dist:
                    ok = False
                    break
            if ok:
                chosen.append(c)
        sel = np.array(chosen)
        sel = sel[np.argsort(cand[sel, 0])]
        for q in range(len(sel)):
            P[f, q, 0] = FMIN * 2 ** (cand[sel[q], 0] / BPO)
            P[f, q, 1] = cand[sel[q], 1]
            P[f, q, 2] = cand[sel[q], 4]
        count[f] = len(sel)
    return P, count


def peaks(S, **kw):
    return _peaks(np.asarray(S, np.float64), **{**PEAK, **kw})


# --- PresenceFilter to ChordPredictor -------------------------------------------------------------------------------

TPL = np.zeros((len(TEMPLATES), 12))
for _i, (_, _iv) in enumerate(TEMPLATES):
    TPL[_i, _iv] = 1
STEPS = np.array([0, 2, 4, 5, 7, 9, 11])
TELL = np.array([[-1, -1], [9, 8], [1, 2], [6, 5], [10, 11], [-1, -1]])
MODES = ['Ionian', 'Dorian', 'Phrygian', 'Lydian', 'Mixolydian', 'Aeolian']
MAXN = 128


@nb.njit(cache=True)
def _track(P, count, times, a4, tpl, steps, tell, presence, octave_hold, key_window, root_weight, modes, margin, warm_up,
           change_hold, mode_ratio, gate_hold, adjacent, chord_window, cost, bonus, bass_below, chord_hold):
    T = len(times)
    notes = np.zeros((T, MAXN, 4))           # midi, score, magnitude, cents
    nn = np.zeros(T, np.int64)
    key = np.full((T, 4), -1)                # tonic, minor, modal degree, modal tonic
    chord = np.full((T, 2), -1)              # root, template
    tr = np.zeros((1024, 6))                 # Hz, magnitude, score, presence, octave held, on
    m = 0
    keep = 0.0
    classes, roots = np.zeros(12), np.zeros(12)
    decay = np.exp(-DT / (key_window / 3))
    heard = scale_s = 0.0
    scale = -1
    held = np.zeros(128)
    hist_t, bass_t = np.zeros((T, 12)), np.zeros((T, 12))
    heard_t = np.zeros((T, 12))              # what KeyDetector adds each frame, before the gate
    head = 0
    prev_root = prev_q = -1
    last_root = -1
    sizes = tpl.sum(axis=1)
    for f in range(T):
        # PresenceFilter
        el = times[f] - times[f - 1] if f else 0.0
        keep = np.exp(-el / (presence / 3)) if f and presence > 0 else 0.0
        seen = np.zeros(len(tr), np.bool_)
        for p in range(count[f]):
            match, closest = -1, 50.0
            for i in range(m):
                c = abs(1200 * np.log2(P[f, p, 0] / tr[i, 0]))
                if c < closest:
                    closest, match = c, i
            if match == -1:
                tr[m] = np.array([P[f, p, 0], P[f, p, 1], P[f, p, 2], 0.0, 0.0, 0.0])
                seen[m] = True
                m += 1
            else:
                tr[match, :3] = P[f, p]
                tr[match, 4] = 0
                seen[match] = True
        if el > 0:
            matched = seen.copy()
            for i in range(m):
                if matched[i] or not tr[i, 5] or tr[i, 4] >= octave_hold:
                    continue
                for j in range(m):
                    if matched[j] and tr[j, 5] and abs(1200 * np.log2(tr[j, 0] / (2 * tr[i, 0]))) < 50:
                        seen[i] = True
                        tr[i, 4] += el
                        break
        out = []
        w = 0
        for i in range(m):
            tr[i, 3] = keep * tr[i, 3] + (1 - keep) * seen[i]
            if tr[i, 3] >= 0.6:
                tr[i, 5] = 1
                out.append((tr[i, 0], tr[i, 1], tr[i, 2]))
            elif tr[i, 3] < 0.25:
                tr[i, 5] = 0
            if tr[i, 5] or tr[i, 3] >= 0.01:
                tr[w] = tr[i]
                w += 1
        m = w
        out.sort()

        # NoteDetector
        cur = []
        for hz, mag, score in out:
            x = 69 + 12 * np.log2(hz / a4)
            midi = int(np.floor(x + 0.5))
            cur.append((midi, score, mag, 100 * (x - midi), hz))

        # KeyDetector, Scale Match
        classes *= decay
        roots *= decay
        for c in cur:
            classes[c[0] % 12] += c[1] * DT
            heard_t[f, c[0] % 12] += c[1] * DT
        if last_root >= 0:
            roots[last_root] += DT
        total = classes.sum()
        allowed = np.ones(12, np.bool_)
        if total > 0:
            h = classes / total
            r = roots / roots.sum() if roots.sum() > 0 else roots.copy()
            heard += DT
            best, best_v = 0, 0.0
            for k in range(12):
                v = 0.0
                for q in steps:
                    v += h[(k + q) % 12]
                if v > best_v:
                    best, best_v = k, v
            if best != scale:
                scale, scale_s = best, 0.0
            else:
                scale_s += DT
            rel = (best + 9) % 12
            minor = h[rel] + root_weight * r[rel] > h[best] + root_weight * r[best]
            deg, mt = -1, -1
            if modes and heard >= warm_up and scale_s >= change_hold:
                sc = np.zeros(6)
                for d in range(6):
                    to = (best + steps[d]) % 12
                    sc[d] = h[to] + 0.5 * h[(to + 7) % 12] + 0.5 * h[(best + steps[(d + 2) % 7]) % 12]
                pair = 5 if minor else 0
                bd = int(np.argmax(sc))
                if bd != pair and sc[bd] > (1 + margin) * sc[pair]:
                    if bd == 0 or bd == 5:
                        minor = bd == 5
                    else:
                        to = (best + steps[bd]) % 12
                        te, pl = h[(to + tell[bd, 0]) % 12], h[(to + tell[bd, 1]) % 12]
                        mn = bd == 1 or bd == 2
                        if (h[(to + 3) % 12] > h[(to + 4) % 12]) == mn and te >= 0.02 and te > mode_ratio * pl:
                            minor, deg, mt = mn, bd, to
            key[f] = np.array([rel if minor else best, int(minor), deg, mt])
            allowed[:] = False
            for st in range(-adjacent, adjacent + 1):
                for q in steps:
                    allowed[(best + q + 7 * st) % 12] = True

        # KeyGate
        on = np.zeros(128, np.bool_)
        for c in cur:
            on[c[0]] = True
        for k in range(128):
            held[k] = held[k] + DT if on[k] else 0.0
        for c in cur:
            if allowed[c[0] % 12] or held[c[0]] >= gate_hold - 1e-6:
                i = nn[f]
                notes[f, i] = np.array([float(c[0]), c[1], c[2], c[3]])
                nn[f] += 1
                hist_t[f, c[0] % 12] += c[1] * DT
                if c[4] < bass_below:
                    bass_t[f, c[0] % 12] += c[1] * DT

        # ChordPredictor
        while times[f] - times[head] > chord_window:
            head += 1
        hi = np.zeros(12)
        ba = np.zeros(12)
        any_note = False
        for g in range(head, f + 1):
            hi += hist_t[g]
            ba += bass_t[g]
            any_note = any_note or nn[g] > 0
        last_root = -1
        if not any_note or hi.sum() <= 0:
            continue
        hi /= hi.sum()
        bm = ba.max()
        bs = -1e9
        for root in range(12):
            extra = 1e-3 * hi[root] + (bonus * cost * ba[root] / bm if bm > 0 else 0.0)
            for q in range(len(tpl)):
                v = extra - cost * sizes[q]
                for c in range(12):
                    if tpl[q, c]:
                        v += hi[(root + c) % 12]
                if root == prev_root and q == prev_q:
                    v += chord_hold * cost
                if v > bs + 1e-12:
                    bs = v
                    chord[f] = np.array([root, q])
        prev_root, prev_q = chord[f]
        last_root = prev_root
    return notes, nn, key, chord, heard_t


def track_notes(P, count, times, a4, **kw):
    """The run's frames, in the form adagio.py saves and metric.py scores."""
    notes, nn, key, chord, _ = _track(P, count, times, a4, TPL, STEPS, TELL, **{**TRACK, **kw})
    frames = []
    for i, t in enumerate(times):
        tonic, minor, deg, mt = key[i]
        frames.append({
            't': float(t),
            'notes': [(int(x[0]), x[1], x[2], x[3]) for x in notes[i, :nn[i]]],
            'chords': [(ENGINE_NAMES[chord[i, 0]] + TEMPLATES[chord[i, 1]][0], 1.0)] if chord[i, 0] >= 0 else [],
            'key': f'{ENGINE_NAMES[tonic]} {"Minor" if minor else "Major"}' if tonic >= 0 else '',
            'modal': f'{ENGINE_NAMES[mt]} {MODES[deg]}' if deg >= 0 else None})
    return frames


# --- scoring --------------------------------------------------------------------------------------------------------

class CachedReference(Reference):
    """metric.py's Reference with its lookups remembered: every variant is scored at the same frame times."""

    def __init__(self, grid, truth):
        super().__init__(grid, truth)
        for name in ('notes_through', 'notes_within', 'chords_within'):
            setattr(self, name, functools.lru_cache(None)(getattr(self, name)))


@functools.lru_cache(None)
def reference(track, sung_octave=False):
    """The track's truth. sung_octave: HDIYL's sung bars (score bars 5 on) an octave down, where the voice really is
    (TRANSCRIPTION-PLAN.md, Phase 1); TOM's truth already has them there."""
    cfg = workspace.load(EXAMPLES / TRACKS[track][0])
    truth = Truth(cfg['truth'])
    if sung_octave and track == 'hdiyl':
        for b in truth.bars[4:]:
            b['melody'] = [(s, l, m - 12) for s, l, m in b['melody']]
    return CachedReference(cfg['grid'], truth)


def score(track, frames, sung_octave=False):
    return score_frames(frames, reference(track, sung_octave))


def main():
    track, run = sys.argv[1:3]
    t, S = cqt(track)
    P, n = peaks(suppress(S))
    frames = track_notes(P, n, t, TRACKS[track][2], modes='--no-modes' not in sys.argv)
    engine = json.load(open(run))
    print(f'{len(frames)} frames, engine {len(engine)}; time error {max(abs(a["t"] - b["t"]) for a, b in zip(frames, engine)):.6f} s')
    both = only_e = only_s = chords = keys = modal = 0
    mag, cents = [], []
    for a, b in zip(frames, engine):
        x, y = {q[0]: q for q in a['notes']}, {q[0]: q for q in b['notes']}
        both += len(x.keys() & y.keys())
        only_s += len(x.keys() - y.keys())
        only_e += len(y.keys() - x.keys())
        mag += [20 * np.log10(x[k][2] / y[k][2]) for k in x.keys() & y.keys() if x[k][2] > 0 and y[k][2] > 0]
        cents += [x[k][3] - y[k][3] for k in x.keys() & y.keys()]
        chords += (a['chords'][0][0] if a['chords'] else None) == (b['chords'][0][0] if b['chords'] else None)
        keys += a['key'] == b['key']
        modal += a['modal'] == b.get('modal')
    k = min(len(frames), len(engine))
    print(f'notes: {both} shared, {only_s} only here, {only_e} only in the engine (F1 {2 * both / (2 * both + only_s + only_e):.4f}); '
          f'level {np.median(mag):+.2f} dB median, {np.percentile(np.abs(mag), 90):.2f} dB 90th pct; '
          f'cents {np.percentile(np.abs(cents), 90):.2f} 90th pct')
    print(f'top chord {chords / k:.2%}, key {keys / k:.2%}, modal {modal / k:.2%}')
    for name, fr in (('replica', frames), ('engine', engine)):
        r = score(track, fr)
        print(f'{name:8s}' + '  '.join(f'{c} {r[c]:.4f}' for c in r))


if __name__ == '__main__':
    main()
