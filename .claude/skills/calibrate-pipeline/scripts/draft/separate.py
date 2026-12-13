"""Separate a track into stems for drafting a transcription (TRANSCRIPTION-PLAN.md, Phase 0).

    calibration/.venv/Scripts/python separate.py <audio> [<audio> ...] [--cpu-excerpt 30]

Writes calibration/stems/<track>/:
    bass.wav drums.wav other.wav vocals_demucs.wav   Demucs v4 htdemucs_ft
    vocals.wav instrumental.wav                       Mel-Band RoFormer (Kimberley Jensen)
    lead.wav backing.wav                              karaoke Mel-Band RoFormer on vocals.wav
    timing.json                                       seconds per minute of audio, per model and device

The CPU figure is measured on an excerpt (--cpu-excerpt seconds, 0 to skip), since Phase 4 asks only for a
rate: a packaged Adagio can't assume CUDA.
"""

import argparse
import json
import os
import pathlib
import shutil
import sys
import tempfile
import time

import numpy as np
import soundfile as sf
import torch

ROOT = pathlib.Path(__file__).resolve().parents[5]
STEMS = ROOT / 'calibration' / 'stems'
MODELS = ROOT / 'calibration' / 'models'

DEMUCS_MODEL = 'htdemucs_ft'
VOCAL_MODEL = 'vocals_mel_band_roformer.ckpt'
KARAOKE_MODEL = 'mel_band_roformer_karaoke_aufr33_viperx_sdr_10.1956.ckpt'

# audio-separator runs ffmpeg; the venv carries one (imageio-ffmpeg's, copied to Scripts/ffmpeg.exe).
os.environ['PATH'] = str(pathlib.Path(sys.prefix) / 'Scripts') + os.pathsep + os.environ['PATH']


def track_name(path):
    return pathlib.Path(path).stem.replace('_Analysis', '').replace(' ', '')


def read_audio(path):
    data, sr = sf.read(str(path), dtype='float32', always_2d=True)
    return data, sr


def run_demucs(data, sr, device):
    """Returns ({stem: (samples, channels)}, seconds)."""
    from demucs.api import Separator
    sep = Separator(model=DEMUCS_MODEL, device=device, progress=False)
    wav = torch.from_numpy(data.T.copy())
    if device == 'cuda':
        torch.cuda.synchronize()
    start = time.perf_counter()
    _, stems = sep.separate_tensor(wav, sr)
    if device == 'cuda':
        torch.cuda.synchronize()
    seconds = time.perf_counter() - start
    return {name: s.cpu().numpy().T for name, s in stems.items()}, sep.samplerate, seconds


def run_roformer(model, in_path, out_dir, cpu):
    """Runs an audio-separator model; returns ({stem name: path}, seconds)."""
    from audio_separator.separator import Separator
    if cpu:
        saved = torch.cuda.is_available
        torch.cuda.is_available = lambda: False
    try:
        sep = Separator(log_level=30, model_file_dir=str(MODELS), output_dir=str(out_dir), use_soundfile=True,
                        normalization_threshold=1.0)
        sep.load_model(model)
        start = time.perf_counter()
        files = sep.separate(str(in_path))
        seconds = time.perf_counter() - start
    finally:
        if cpu:
            torch.cuda.is_available = saved
    out = {}
    for f in files:
        p = pathlib.Path(f)
        if not p.is_absolute():
            p = pathlib.Path(out_dir) / p
        # Named <input>_(<stem>)_<model>.wav.
        out[p.stem.split('_(')[-1].split(')')[0].lower()] = p
    return out, seconds


def per_minute(seconds, audio_seconds):
    return round(seconds / (audio_seconds / 60.0), 2)


def separate(audio, cpu_excerpt):
    name = track_name(audio)
    out = STEMS / name
    out.mkdir(parents=True, exist_ok=True)
    data, sr = read_audio(audio)
    duration = len(data) / sr
    timing = {'track': str(audio), 'seconds': round(duration, 2), 'gpu': torch.cuda.get_device_name(0), 'perMinute': {}}
    print(f'{name}: {duration:.1f} s at {sr} Hz')

    # Demucs: bass, drums, other, vocals.
    stems, stem_sr, secs = run_demucs(data, sr, 'cuda')
    for stem, samples in stems.items():
        sf.write(str(out / (f'{stem}_demucs.wav' if stem == 'vocals' else f'{stem}.wav')), samples, stem_sr)
    timing['perMinute']['demucs_gpu'] = per_minute(secs, duration)
    print(f'  demucs {DEMUCS_MODEL} (GPU): {secs:.1f} s')

    # RoFormer vocals, then the karaoke split of the vocal stem into lead and backing.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        src = tmp / f'{name}.wav'
        sf.write(str(src), data, sr)
        files, secs = run_roformer(VOCAL_MODEL, src, tmp / 'voc', cpu=False)
        shutil.copy(files['vocals'], out / 'vocals.wav')
        other = next(p for s, p in files.items() if s != 'vocals')
        shutil.copy(other, out / 'instrumental.wav')
        timing['perMinute']['vocals_roformer_gpu'] = per_minute(secs, duration)
        print(f'  vocals RoFormer (GPU): {secs:.1f} s')

        files, secs = run_roformer(KARAOKE_MODEL, out / 'vocals.wav', tmp / 'kar', cpu=False)
        shutil.copy(files['vocals'], out / 'lead.wav')
        other = next(p for s, p in files.items() if s != 'vocals')
        shutil.copy(other, out / 'backing.wav')
        timing['perMinute']['karaoke_roformer_gpu'] = per_minute(secs, duration)
        print(f'  karaoke RoFormer (GPU): {secs:.1f} s')

        # CPU rates, on an excerpt from the middle of the track.
        if cpu_excerpt > 0:
            n = min(len(data), int(cpu_excerpt * sr))
            start = (len(data) - n) // 2
            excerpt = data[start:start + n]
            ex_secs = n / sr
            _, _, secs = run_demucs(excerpt, sr, 'cpu')
            timing['perMinute']['demucs_cpu'] = per_minute(secs, ex_secs)
            print(f'  demucs (CPU, {ex_secs:.0f} s excerpt): {secs:.1f} s')
            ex_path = tmp / 'excerpt.wav'
            sf.write(str(ex_path), excerpt, sr)
            _, secs = run_roformer(VOCAL_MODEL, ex_path, tmp / 'cpu', cpu=True)
            timing['perMinute']['vocals_roformer_cpu'] = per_minute(secs, ex_secs)
            print(f'  vocals RoFormer (CPU, {ex_secs:.0f} s excerpt): {secs:.1f} s')
            timing['cpuExcerptSeconds'] = round(ex_secs, 2)

    (out / 'timing.json').write_text(json.dumps(timing, indent=2))
    return timing


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('audio', nargs='+')
    ap.add_argument('--cpu-excerpt', type=float, default=30.0)
    args = ap.parse_args()
    MODELS.mkdir(parents=True, exist_ok=True)
    for audio in args.audio:
        print(json.dumps(separate(pathlib.Path(audio).resolve(), args.cpu_excerpt)['perMinute']))


if __name__ == '__main__':
    main()
