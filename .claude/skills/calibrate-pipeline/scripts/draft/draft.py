"""Draft a transcription's melody and bass from stems (TRANSCRIPTION-PLAN.md, Phase 1).

    calibration/.venv/Scripts/python draft.py --work examples/how-deep-is-your-love [--stems DIR] [settings]

Reads the workspace's grid.json (the beat times), the stems separate.py wrote (calibration/stems/<track>/), and writes
to calibration/drafts/<track>/<label>/:
    draft.json   truth.json's format, one bar per recorded bar (form 1..N), melody and bass, plus per bar the
                 melody's source ("vocal", "instrumental" or "none") and per note its confidence and cents error
    run.json     a run the metric scores: one frame every 10 ms holding the draft's notes sounding then
    settings.json

Melody: torchcrepe (full, Viterbi) on the vocal stem; a bar where too little is sung takes the top line of Basic
Pitch's notes on `other` instead. Bass: pYIN on the bass stem, 30-400 Hz. Pitch tracks become notes by rounding to
the semitone against A4, keeping a pitch while it holds for MIN_NOTE seconds; the notes are then snapped to the grid.
The stems' pitch tracks are cached (calibration/drafts/<track>/cache/), so a settings sweep costs seconds.
"""

import argparse
import hashlib
import json
import pathlib
import sys

import numpy as np
import soundfile as sf

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import workspace  # noqa: E402

ROOT = HERE.parents[4]
STEMS = ROOT / 'calibration' / 'stems'
DRAFTS = ROOT / 'calibration' / 'drafts'

# The tuning each track was calibrated at (references/case-*.md).
A4 = {'HowDeepIsYourLove': 442.0, 'TakeOnMe': 440.0, 'TheMarias-Carino': 440.0}

DEFAULTS = {
    'melodyStem': 'vocals.wav',     # vocals.wav (RoFormer), lead.wav (karaoke), vocals_demucs.wav, scnet_xl/vocals.wav
    'bassStem': 'bass.wav',         # bass.wav (Demucs) or scnet_xl/bass.wav
    'otherStem': 'other.wav',
    'voicedThreshold': 0.5,         # crepe periodicity a frame needs to count as sung
    'bassThreshold': 0.3,           # pYIN voiced probability for the bass
    'silenceDb': -45.0,             # a frame quieter than this (stem RMS, dBFS) is unvoiced whatever its confidence
    'minNote': 0.12,                # seconds a rounded pitch must hold to be a note
    'bridge': 0.08,                 # a different pitch shorter than this inside a note is absorbed (vibrato, scoops)
    'mergeGap': 0.0,                # same-pitch notes this close are joined (0: an unvoiced frame splits them)
    'onsetSplit': 1,                # split a held pitch at an onset detected in the stem (1) or not (0)
    'onsetDelta': 0.07,             # librosa onset_detect's peak threshold (higher: fewer onsets)
    'bassFmin': 40.0,               # pYIN's lowest frequency (E1 is 41.2 Hz); at 30 it sank onto its floor
    'snap': 0.25,                   # beats: a sixteenth
    'vocalBar': 0.15,               # share of a bar that must be sung for the vocal to be its melody
    'bassBar': 0.15,                # share of a bar the bass stem must carry, else Basic Pitch's bottom line on `other`
    'bassMax': 48,                  # highest MIDI note that bottom line may use (C3)
    'instrumentalMin': 48,          # lowest MIDI note the instrumental top line may use (C3)
    'foldOctaves': 0,               # the top line takes the lower note of an octave sounding together (cost TOM)
    'bpOnset': 0.5,                 # Basic Pitch onset and frame thresholds, minimum note (ms)
    'bpFrame': 0.3,
    'bpMinMs': 58.0,
}
HOP = 0.01  # seconds: crepe's hop, the run's frame step


# --- pitch tracks (cached) -----------------------------------------------------------------------------------------

def cache_path(track, kind, stem, extra=''):
    key = hashlib.sha1(f'{kind}|{stem}|{extra}'.encode()).hexdigest()[:10]
    d = DRAFTS / track / 'cache'
    d.mkdir(parents=True, exist_ok=True)
    return d / f'{kind}-{key}.npz'


def load_mono(path, sr):
    import soxr
    data, file_sr = sf.read(str(path), dtype='float32', always_2d=True)
    mono = data.mean(axis=1)
    return soxr.resample(mono, file_sr, sr).astype(np.float32) if file_sr != sr else mono


def frame_db(audio, sr, hop, n_frames, win=1024):
    pad = np.pad(audio, (win // 2, win // 2 + hop * n_frames))
    idx = np.arange(n_frames) * hop
    rms = np.array([np.sqrt(np.mean(pad[i:i + win] ** 2)) for i in idx])
    return 20 * np.log10(rms + 1e-9)


def crepe_track(track, stem_path):
    """(times, f0 Hz, periodicity, dB) at 10 ms."""
    cp = cache_path(track, 'crepe', str(stem_path))
    if cp.exists():
        z = np.load(cp)
        return z['t'], z['f0'], z['p'], z['db']
    import torch
    import torchcrepe
    sr = 16000
    audio = load_mono(stem_path, sr)
    hop = int(HOP * sr)
    x = torch.from_numpy(audio)[None]
    f0, p = torchcrepe.predict(x, sr, hop_length=hop, fmin=50.0, fmax=1500.0, model='full',
                               decoder=torchcrepe.decode.viterbi, return_periodicity=True, batch_size=2048,
                               device='cuda' if torch.cuda.is_available() else 'cpu')
    f0 = f0[0].cpu().numpy()
    p = p[0].cpu().numpy()
    t = np.arange(len(f0)) * HOP
    db = frame_db(audio, sr, hop, len(f0))
    np.savez(cp, t=t, f0=f0, p=p, db=db)
    return t, f0, p, db


def pyin_track(track, stem_path, fmin):
    """(times, f0 Hz or nan, voiced probability, dB), resampled onto the 10 ms grid."""
    cp = cache_path(track, 'pyin', str(stem_path), str(fmin))
    if cp.exists():
        z = np.load(cp)
        return z['t'], z['f0'], z['p'], z['db']
    import librosa
    sr = 11025
    audio = load_mono(stem_path, sr)
    hop = 110  # about 10 ms
    f0, _, prob = librosa.pyin(audio, fmin=fmin, fmax=400.0, sr=sr, frame_length=2048, hop_length=hop, center=True)
    t = np.arange(len(f0)) * hop / sr
    db = frame_db(audio, sr, hop, len(f0), win=2048)
    np.savez(cp, t=t, f0=f0, p=prob, db=db)
    return t, f0, prob, db


def basic_pitch_notes(track, stem_path, s):
    """[(start s, end s, midi)] from Basic Pitch's ONNX model (CPU)."""
    extra = f"{s['bpOnset']}|{s['bpFrame']}|{s['bpMinMs']}"
    cp = cache_path(track, 'bp', str(stem_path), extra)
    if cp.exists():
        return [(a, b, int(p)) for a, b, p in np.load(cp)['notes'].tolist()]
    import logging
    logging.getLogger().setLevel(logging.ERROR)
    from basic_pitch import ICASSP_2022_MODEL_PATH
    from basic_pitch.inference import Model, predict
    onnx = pathlib.Path(ICASSP_2022_MODEL_PATH).parent / 'nmp.onnx'
    _, _, events = predict(str(stem_path), Model(onnx), onset_threshold=s['bpOnset'], frame_threshold=s['bpFrame'],
                           minimum_note_length=s['bpMinMs'])
    notes = [(float(a), float(b), int(p)) for a, b, p, *_ in events]
    np.savez(cp, notes=np.array(notes, dtype=float).reshape(-1, 3))
    return notes


def onset_times(track, stem_path, delta):
    """Onset times (s) in a stem, backtracked to the preceding energy minimum."""
    cp = cache_path(track, 'onset', str(stem_path), str(delta))
    if cp.exists():
        return np.load(cp)['t']
    import librosa
    sr = 22050
    audio = load_mono(stem_path, sr)
    env = librosa.onset.onset_strength(y=audio, sr=sr, hop_length=220)
    on = librosa.onset.onset_detect(onset_envelope=env, sr=sr, hop_length=220, delta=delta, backtrack=True,
                                    units='time')
    np.savez(cp, t=on)
    return on


# --- pitch track -> notes -------------------------------------------------------------------------------------------

def track_to_notes(t, f0, conf, db, a4, threshold, s, onsets=()):
    """[(start s, end s, midi, mean confidence, mean cents error)] from a pitch track."""
    with np.errstate(invalid='ignore', divide='ignore'):
        mf = 69 + 12 * np.log2(f0 / a4)
    voiced = (conf >= threshold) & np.isfinite(mf) & (db > s['silenceDb'])
    r = np.where(voiced, np.round(mf), -1).astype(int)

    # Runs of one rounded pitch (-1 = unvoiced).
    runs = []
    start = 0
    for i in range(1, len(r) + 1):
        if i == len(r) or r[i] != r[start]:
            runs.append([r[start], start, i])
            start = i
    # Absorb a short voiced excursion between two runs of the same pitch (vibrato across a boundary, a scoop).
    bridge = max(1, int(round(s['bridge'] / HOP)))
    changed = True
    while changed:
        changed = False
        for k in range(1, len(runs) - 1):
            p, a, b = runs[k]
            if p >= 0 and b - a <= bridge and runs[k - 1][0] == runs[k + 1][0] and runs[k - 1][0] >= 0:
                runs[k - 1][2] = runs[k + 1][2]
                del runs[k:k + 2]
                changed = True
                break
    # Join same-pitch notes across a short gap.
    gap = int(round(s['mergeGap'] / HOP))
    if gap:
        k = 0
        while k < len(runs) - 2:
            if runs[k][0] >= 0 and runs[k + 1][0] < 0 and runs[k + 2][0] == runs[k][0] \
                    and runs[k + 1][2] - runs[k + 1][1] <= gap:
                runs[k][2] = runs[k + 2][2]
                del runs[k + 1:k + 3]
            else:
                k += 1
    min_frames = int(round(s['minNote'] / HOP))
    # Split a held pitch at each onset inside it, where both parts can stand as notes: a repeated note.
    if len(onsets):
        cuts = np.searchsorted(t, onsets)
        split = []
        for p, a, b in runs:
            if p < 0:
                split.append([p, a, b])
                continue
            start = a
            for c in cuts[(cuts > a) & (cuts < b)]:
                if c - start >= min_frames and b - c >= min_frames:
                    split.append([p, start, c])
                    start = c
            split.append([p, start, b])
        runs = split
    notes = []
    for p, a, b in runs:
        if p < 0 or b - a < min_frames:
            continue
        seg = slice(a, b)
        cents = float(np.nanmean((mf[seg] - p) * 100))
        notes.append((float(t[a]), float(t[b - 1] + HOP), int(p), float(np.mean(conf[seg])), cents))
    return notes


def top_line(notes, floor, highest=True, ceiling=999, fold_octaves=False):
    """The highest (or lowest) note sounding at each moment, as non-overlapping notes."""
    notes = sorted((n for n in notes if floor <= n[2] <= ceiling), key=lambda n: n[0])
    if not notes:
        return []
    edges = sorted({n[0] for n in notes} | {n[1] for n in notes})
    out = []
    for a, b in zip(edges, edges[1:]):
        sounding = [n for n in notes if n[0] <= a and n[1] >= b]
        if not sounding:
            continue
        top = (max if highest else min)(sounding, key=lambda n: n[2])
        if highest and fold_octaves:
            # An octave doubling, or the model's octave-up partial: the line is the lower note.
            while any(n[2] == top[2] - 12 for n in sounding):
                top = next(n for n in sounding if n[2] == top[2] - 12)
        if out and out[-1][2] == top[2] and abs(out[-1][1] - a) < 1e-6 and out[-1][3] == top[0]:
            out[-1][1] = b
        else:
            out.append([a, b, top[2], top[0]])
    return [(a, b, p, 1.0, 0.0) for a, b, p, _ in out]


# --- time <-> beats -------------------------------------------------------------------------------------------------

class Grid:
    def __init__(self, grid):
        self.g = grid
        self.times = np.array([e['time'] for e in grid])
        self.bpb = max(e['beat'] for e in grid) + 1

    def beat_of(self, t):
        """Absolute beat index (0 = the grid's first beat), or None outside it."""
        if t < self.g[0]['time'] or t >= self.g[-1]['next']:
            return None
        i = int(np.searchsorted(self.times, t, side='right') - 1)
        e = self.g[i]
        return i + (t - e['time']) / (e['next'] - e['time'])

    def time_of(self, b):
        i = min(int(np.floor(b)), len(self.g) - 1)
        e = self.g[i]
        return e['time'] + (b - i) * (e['next'] - e['time'])

    def bar_of(self, b):
        """(recorded bar, beat within it) for an absolute beat."""
        e = self.g[min(int(np.floor(b + 1e-9)), len(self.g) - 1)]
        return e['audioBar'], e['beat'] + (b - np.floor(b + 1e-9))

    def bar_start(self, b):
        """Absolute beat at which the recorded bar holding absolute beat b starts."""
        i = min(int(np.floor(b + 1e-9)), len(self.g) - 1)
        return i - self.g[i]['beat']


def snap_notes(notes, grid, snap):
    """Time notes -> [(absolute beat, length, midi, conf, cents)], snapped, split at barlines, one per onset."""
    out = {}
    for a, b, p, c, cents in notes:
        ba, bb = grid.beat_of(a), grid.beat_of(min(b, grid.g[-1]['next'] - 1e-6))
        if ba is None or bb is None:
            continue
        on = round(ba / snap) * snap
        off = max(on + snap, round(bb / snap) * snap)
        while on < off - 1e-9:
            bar_end = grid.bar_start(on) + grid.bpb
            seg_off = min(off, bar_end)
            if on not in out or seg_off - on > out[on][1]:
                out[on] = (on, seg_off - on, p, c, cents)
            on = seg_off
    # Overlaps after snapping: cut each note at the next onset.
    notes = sorted(out.values())
    for k in range(len(notes) - 1):
        on, ln, p, c, cents = notes[k]
        if on + ln > notes[k + 1][0]:
            notes[k] = (on, notes[k + 1][0] - on, p, c, cents)
    return [n for n in notes if n[1] > 1e-9]


# --- the draft ------------------------------------------------------------------------------------------------------

def make_draft(cfg, stems, settings):
    s = {**DEFAULTS, **settings}
    track = stems.name
    a4 = s.get('a4') or A4.get(track, 440.0)
    grid = Grid(json.load(open(cfg['grid'])))
    n_bars = grid.g[-1]['audioBar']

    t, f0, p, db = crepe_track(track, stems / s['melodyStem'])
    on_v = onset_times(track, stems / s['melodyStem'], s['onsetDelta']) if s['onsetSplit'] else ()
    vocal = track_to_notes(t, f0, p, db, a4, s['voicedThreshold'], s, on_v)
    bar_len = np.zeros(n_bars + 1)
    for e in grid.g:
        bar_len[e['audioBar']] += e['next'] - e['time']

    def bars_carried(notes, share):
        """Recorded bars in which the notes sound for at least share of the bar."""
        held = np.zeros(n_bars + 1)
        for a, b, *_ in notes:
            for tt in np.arange(a, b, HOP):
                bt = grid.beat_of(tt)
                if bt is not None:
                    held[grid.bar_of(bt)[0]] += HOP
        return {k for k in range(1, n_bars + 1) if held[k] >= share * bar_len[k]}

    vocal_bars = bars_carried(vocal, s['vocalBar'])

    bp = basic_pitch_notes(track, stems / s['otherStem'], s)
    inst = top_line(bp, s['instrumentalMin'], fold_octaves=bool(s['foldOctaves']))

    melody = [n for n in snap_notes(vocal, grid, s['snap']) if grid.bar_of(n[0])[0] in vocal_bars]
    melody += [n for n in snap_notes(inst, grid, s['snap']) if grid.bar_of(n[0])[0] not in vocal_bars]
    melody.sort()

    tb, fb, pb, dbb = pyin_track(track, stems / s['bassStem'], s['bassFmin'])
    on_b = onset_times(track, stems / s['bassStem'], s['onsetDelta']) if s['onsetSplit'] else ()
    stem_bass = track_to_notes(tb, fb, pb, dbb, a4, s['bassThreshold'], s, on_b)
    bass_bars = bars_carried(stem_bass, s['bassBar'])
    bass = [n for n in snap_notes(stem_bass, grid, s['snap']) if grid.bar_of(n[0])[0] in bass_bars]
    low = top_line(bp, 0, highest=False, ceiling=s['bassMax'])
    bass += [n for n in snap_notes(low, grid, s['snap']) if grid.bar_of(n[0])[0] not in bass_bars]
    bass.sort()

    bars = []
    for k in range(1, n_bars + 1):
        has_inst = any(grid.bar_of(n[0])[0] == k for n in melody) and k not in vocal_bars
        bar = {'bar': k, 'melodySource': 'vocal' if k in vocal_bars else ('instrumental' if has_inst else 'none'),
               'bassSource': 'stem' if k in bass_bars else 'other',
               'melody': [], 'bass': []}
        for part, notes in (('melody', melody), ('bass', bass)):
            for on, ln, m, c, cents in notes:
                if grid.bar_of(on)[0] == k:
                    bar[part].append([round(grid.bar_of(on)[1], 4), round(ln, 4), m, round(c, 3), round(cents, 1)])
        bars.append(bar)
    draft = {'title': f'{track}: machine draft', 'a4': a4, 'beatsPerBar': grid.bpb, 'form': list(range(1, n_bars + 1)),
             'settings': s, 'bars': bars}

    # A run: every 10 ms, the draft's notes sounding then.
    timed = [(grid.time_of(on), grid.time_of(on + ln), m) for on, ln, m, *_ in melody + bass]
    frames = []
    for tt in np.arange(grid.g[0]['time'], grid.g[-1]['next'], HOP):
        frames.append({'t': round(float(tt), 4), 'notes': [[m] for a, b, m in timed if a <= tt < b],
                       'chords': [], 'key': ''})
    return draft, frames, a4


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--work', required=True, help='the track workspace (calibration.json, grid.json)')
    ap.add_argument('--stems', help='stem directory (default calibration/stems/<track>)')
    ap.add_argument('--label', default='default')
    ap.add_argument('--set', nargs='*', default=[], metavar='KEY=VALUE', help='override a DEFAULTS setting')
    ap.add_argument('--a4', type=float)
    args = ap.parse_args()
    cfg = workspace.load(args.work)
    track = pathlib.Path(cfg['wav']).stem.replace('_Analysis', '').replace(' ', '')
    stems = pathlib.Path(args.stems) if args.stems else STEMS / track
    settings = {}
    for kv in args.set:
        k, v = kv.split('=', 1)
        if k not in DEFAULTS:
            raise SystemExit(f'unknown setting {k}')
        settings[k] = type(DEFAULTS[k])(v) if not isinstance(DEFAULTS[k], str) else v
    if args.a4:
        settings['a4'] = args.a4
    draft, frames, a4 = make_draft(cfg, stems, settings)
    out = DRAFTS / track / args.label
    out.mkdir(parents=True, exist_ok=True)
    (out / 'draft.json').write_text(json.dumps(draft, indent=1))
    (out / 'run.json').write_text(json.dumps(frames))
    n_mel = sum(len(b['melody']) for b in draft['bars'])
    n_bass = sum(len(b['bass']) for b in draft['bars'])
    src = [b['melodySource'][0] for b in draft['bars']]
    print(f'{track} (A4 {a4}): {n_mel} melody notes, {n_bass} bass notes; bars {"".join(src)} (v/i/n) -> {out}')


if __name__ == '__main__':
    main()
