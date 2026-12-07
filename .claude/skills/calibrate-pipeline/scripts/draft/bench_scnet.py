"""SCNet against Demucs for separation on the CPU (TRANSCRIPTION-PLAN.md, Phase 0 follow-up).

    calibration/.venv/Scripts/python bench_scnet.py <audio> [<audio> ...] [--excerpt 30] [--threads N] [--stems xl]

SCNet's code comes from ZFTurbo's Music-Source-Separation-Training (MIT), cloned to calibration/vendor/MSST;
its MUSDB18HQ checkpoints are downloaded to calibration/models/scnet/. Times each model on the same excerpt from
the middle of each track, in seconds per minute of audio (model load excluded), and with --stems writes that
model's whole-track stems on the GPU to calibration/stems/<track>/scnet_<name>/ for Phase 1 to compare with Demucs's.
"""

import argparse
import json
import pathlib
import sys
import time
import urllib.request

import numpy as np
import soundfile as sf
import torch

ROOT = pathlib.Path(__file__).resolve().parents[5]
VENDOR = ROOT / 'calibration' / 'vendor' / 'MSST'
WEIGHTS = ROOT / 'calibration' / 'models' / 'scnet'
STEMS = ROOT / 'calibration' / 'stems'
sys.path.insert(0, str(VENDOR))

REL = 'https://github.com/ZFTurbo/Music-Source-Separation-Training/releases/download/'
# name: (model_type, config, checkpoint, Multisong bass SDR)
SCNET = {
    'small': ('scnet', 'v.1.0.6/config_musdb18_scnet.yaml', 'v.1.0.6/scnet_checkpoint_musdb18.ckpt', 11.07),
    'large': ('scnet', 'v1.0.9/config_musdb18_scnet_large_starrytong.yaml',
              'v1.0.9/SCNet-large_starrytong_fixed.ckpt', 11.27),
    'xl': ('scnet', 'v1.0.13/config_musdb18_scnet_xl.yaml', 'v1.0.13/model_scnet_ep_54_sdr_9.8051.ckpt', 11.87),
}
DEMUCS = {'htdemucs': 11.5, 'htdemucs_ft': 11.96}  # Multisong bass SDR as the plan quotes it (htdemucs approximate)


def track_name(path):
    return pathlib.Path(path).stem.replace('_Analysis', '').replace(' ', '')


def fetch(rel):
    WEIGHTS.mkdir(parents=True, exist_ok=True)
    dest = WEIGHTS / rel.split('/')[-1]
    if not dest.exists():
        print(f'  downloading {dest.name}')
        urllib.request.urlretrieve(REL + rel, dest)
    return dest


def load_scnet(name, device):
    from utils.settings import get_model_from_config
    model_type, cfg, ckpt, _ = SCNET[name]
    model, config = get_model_from_config(model_type, str(fetch(cfg)))
    state = torch.load(str(fetch(ckpt)), map_location='cpu', weights_only=False)
    if isinstance(state, dict) and 'state_dict' in state:
        state = state['state_dict']
    model.load_state_dict(state)
    model = model.to(device).eval()
    params = sum(p.numel() for p in model.parameters())
    return model, config, params


def run_scnet(model, config, data, device, overlap):
    """overlap: passes over each sample (the configs say 4; Demucs's 0.25 overlap is about 1.33)."""
    from utils.model_utils import demix
    config.inference.num_overlap = overlap
    # The repo's fp16 autocast fails on CUDA here (ptxas memory failure compiling istft); fp32 throughout.
    config.training.use_amp = False
    mix = torch.from_numpy(data.T.copy())
    sync(device)
    start = time.perf_counter()
    with torch.inference_mode():
        out = demix(config, model, mix, torch.device(device), 'scnet', pbar=False)
    sync(device)
    return out, time.perf_counter() - start


def run_demucs(name, data, sr, device):
    from demucs.api import Separator
    sep = Separator(model=name, device=device, progress=False)
    params = sum(p.numel() for p in sep.model.parameters())
    sync(device)
    start = time.perf_counter()
    sep.separate_tensor(torch.from_numpy(data.T.copy()), sr)
    sync(device)
    return time.perf_counter() - start, params


def sync(device):
    if device == 'cuda':
        torch.cuda.synchronize()


def excerpt_of(data, sr, seconds):
    n = min(len(data), int(seconds * sr))
    start = (len(data) - n) // 2
    return data[start:start + n]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('audio', nargs='+')
    ap.add_argument('--excerpt', type=float, default=30.0)
    ap.add_argument('--threads', type=int, default=0, help='torch CPU threads (0: torch default)')
    ap.add_argument('--stems', nargs='*', default=[], help='SCNet sizes to write whole-track stems for, on the GPU')
    ap.add_argument('--overlap', type=int, default=2, help='SCNet passes per sample (configs: 4)')
    ap.add_argument('--no-demucs', action='store_true', help='skip the Demucs CPU timings')
    args = ap.parse_args()
    if args.threads:
        torch.set_num_threads(args.threads)
    results = {'threads': torch.get_num_threads(), 'tracks': {}}
    print(f'CPU threads: {torch.get_num_threads()}')

    for audio in args.audio:
        data, sr = sf.read(audio, dtype='float32', always_2d=True)
        if sr != 44100:  # SCNet's MUSDB models run at 44.1 kHz (Demucs resamples to it too)
            import soxr
            data, sr = soxr.resample(data, sr, 44100).astype(np.float32), 44100
        name = track_name(audio)
        ex = excerpt_of(data, sr, args.excerpt)
        ex_min = len(ex) / sr / 60.0
        rows = {}
        print(f'{name}: {len(ex) / sr:.0f} s excerpt')

        for demucs in ([] if args.no_demucs else DEMUCS):
            secs, params = run_demucs(demucs, ex, sr, 'cpu')
            rows[demucs] = {'cpuPerMinute': round(secs / ex_min, 1), 'params': params, 'bassSdr': DEMUCS[demucs]}
            print(f'  {demucs:12s} CPU {secs / ex_min:6.1f} s/min  {params / 1e6:6.1f} M params')

        for size in SCNET:
            model, config, params = load_scnet(size, 'cpu')
            model_sr = config.audio.get('sample_rate', 44100)
            if model_sr != sr:
                raise SystemExit(f'{name}: SCNet expects {model_sr} Hz, the file is {sr} Hz')
            _, secs = run_scnet(model, config, ex, 'cpu', args.overlap)
            rows[f'scnet_{size}'] = {'cpuPerMinute': round(secs / ex_min, 1), 'overlap': args.overlap,
                                     'cpuPerMinutePerPass': round(secs / ex_min / args.overlap, 1),
                                     'params': params, 'bassSdr': SCNET[size][3]}
            print(f'  scnet_{size:6s} CPU {secs / ex_min:6.1f} s/min at {args.overlap} passes '
                  f'({secs / ex_min / args.overlap:.1f} a pass)  {params / 1e6:6.1f} M params')
            del model

        for size in args.stems:
            model, config, _ = load_scnet(size, 'cuda')
            out, secs = run_scnet(model, config, data, 'cuda', 4)
            dest = STEMS / name / f'scnet_{size}'
            dest.mkdir(parents=True, exist_ok=True)
            for stem, samples in out.items():
                sf.write(str(dest / f'{stem}.wav'), np.asarray(samples).T, sr)
            rows.setdefault(f'scnet_{size}', {})['gpuPerMinute'] = round(secs / (len(data) / sr / 60.0), 2)
            print(f'  scnet_{size} GPU, whole track: {secs:.1f} s -> {dest}')
            del model
            torch.cuda.empty_cache()

        results['tracks'][name] = rows

    out = STEMS / 'scnet-bench.json'
    out.write_text(json.dumps(results, indent=2))
    print(f'wrote {out}')


if __name__ == '__main__':
    main()
