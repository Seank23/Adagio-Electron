"""Writes Beat This! small out for the engine: an ONNX file, and a test fixture the engine's tests check.

    python export.py [CHECKPOINT]       default small0, which Beat This downloads on first use
        -> engine/models/beat-this-small.onnx
        -> engine/tests/data/beat-this-small.fixture.bin

Each batch norm after a convolution is folded into it; the one on the input spectrogram becomes a scale and a shift per
band. Only then is every weight rounded to a half float, in Beat This's own model too, so both have the same weights. beatnet.py is the same network written to export well; before the fixture
is written, its ONNX file, run by ONNX Runtime as the engine runs it, must give the answers of Beat This's own model.
"""
import struct
import sys
from pathlib import Path

import numpy as np
import onnxruntime as ort
import torch

import beatnet
import synth

HERE = Path(__file__).resolve().parent
ENGINE = HERE.parents[4] / 'engine'          # scripts/beats -> scripts -> calibrate-pipeline -> skills -> .claude -> repo
FORMAT_VERSION = 1


def load_model(checkpoint):
    from beat_this.inference import load_model
    model = load_model(checkpoint, device='cpu')
    assert model.transformer_blocks.layers[0][0].to_qkv.weight.shape[1] == beatnet.DIM, 'not the small model'
    return model.eval()


def fold_norms(model):
    """Folds the batch norms away, in place. The model's answers stay the same, within float rounding."""
    stem = model.frontend.stem
    with torch.no_grad():
        for layers, conv, norm_name in [(stem, stem.conv2d, 'bn2d')] + [(b, b.conv2d, 'norm') for b in model.frontend.blocks]:
            scale, shift = scale_and_shift(getattr(layers, norm_name))
            conv.weight.mul_(scale[:, None, None, None])               # [out][in][freq][time]
            conv.bias = torch.nn.Parameter(shift)
            setattr(layers, norm_name, torch.nn.Identity())
        norm = stem.bn1d                                                # no layer before it: keeps only its scale and shift
        scale, shift = scale_and_shift(norm)
        norm.weight.copy_(scale)
        norm.bias.copy_(shift)
        norm.running_mean.zero_()
        norm.running_var.fill_(1.0)
        norm.eps = 0.0
    return model


def scale_and_shift(norm):
    scale = norm.weight / torch.sqrt(norm.running_var + norm.eps)
    return scale, norm.bias - norm.running_mean * scale


def conv(layer):
    return [layer.weight.permute(3, 2, 1, 0), layer.bias]               # weights as [time][freq][in][out]


def linear(layer):
    return layer.weight.T                                               # PyTorch keeps [out][in]


def attention_and_ff(attn, ff):
    return [attn.norm.gamma, linear(attn.to_qkv), linear(attn.to_gates), attn.to_gates.bias, linear(attn.to_out[0]),
            ff.net[0].gamma, linear(ff.net[1]), ff.net[1].bias, linear(ff.net[4]), ff.net[4].bias]


def export_tensors(model):
    """Every weight of a model that has been through fold_norms, as one flat array in beatnet.layout()'s order."""
    stem = model.frontend.stem
    tensors = [stem.bn1d.weight, stem.bn1d.bias, *conv(stem.conv2d)]
    for block in model.frontend.blocks:
        partial = block.partial
        tensors += attention_and_ff(partial.attnF, partial.ffF)
        tensors += attention_and_ff(partial.attnT, partial.ffT)
        tensors += conv(block.conv2d)
    tensors += [linear(model.frontend.linear), model.frontend.linear.bias]
    for attn, ff in model.transformer_blocks.layers:
        tensors += attention_and_ff(attn, ff)
    tensors += [model.transformer_blocks.norm.gamma, linear(model.task_heads.beat_downbeat_lin), model.task_heads.beat_downbeat_lin.bias]

    for tensor, (name, shape) in zip(tensors, beatnet.layout(), strict=True):
        assert tuple(tensor.shape) == shape, f'{name}: {tuple(tensor.shape)}, layout says {shape}'
    return np.concatenate([t.detach().float().contiguous().numpy().ravel() for t in tensors])


def round_model_to_half(model):
    """Rounds a folded model's weights through float16, in place, as the engine has them. Not the rotary frequencies: they
    aren't exported, the engine computes them exactly, and rounded they drift by 0.24 rad by the end of a chunk."""
    with torch.no_grad():
        for name, weights in model.named_parameters():
            if not name.endswith('rotary_embed.freqs'):
                weights.copy_(weights.half().float())
    return model


def write_model(values, path):
    """Any number of frames up to 1500. No constant folding, which would widen the half floats and double the file."""
    path.parent.mkdir(parents=True, exist_ok=True)
    example = torch.zeros(beatnet.CHUNK_FRAMES, beatnet.MEL_BANDS)
    torch.onnx.export(beatnet.BeatNet(values).eval(), (example,), str(path), opset_version=17, dynamo=False,
                      do_constant_folding=False, input_names=['spect'], output_names=['logits'],
                      dynamic_axes={'spect': {0: 'frames'}, 'logits': {0: 'frames'}})
    print(f'{path}: {path.stat().st_size} bytes')


def run_model(path, spect):
    session = ort.InferenceSession(str(path), providers=['CPUExecutionProvider'])
    return beatnet.run_track(lambda chunk: session.run(None, {'spect': chunk})[0], spect)


def main(checkpoint='small0'):
    model = fold_norms(load_model(checkpoint))
    values = export_tensors(model)
    assert len(values) == beatnet.VALUE_COUNT, f'{len(values)} values, expected {beatnet.VALUE_COUNT}'
    halves = values.astype('<f2')
    print(f'{len(values)} values; largest change from rounding to half floats: {np.abs(halves.astype(np.float32) - values).max():.2e}')

    model_path = ENGINE / 'models' / 'beat-this-small.onnx'
    write_model(halves, model_path)

    # The fixture: a synthetic drum loop, so it holds nothing from a recording. 36 s: long enough for two chunks.
    audio = synth.drum_loop(seconds=36.0, bpm=112.0, beats_per_bar=4, seed=20261213).astype(np.float32)
    short = audio[:3 * synth.SAMPLE_RATE]                              # 3 s, for the spectrogram test
    from beat_this.preprocessing import LogMelSpect
    mel = LogMelSpect()
    with torch.no_grad():
        spect = mel(torch.from_numpy(audio)).numpy()                   # [frames, 128]
        short_spect = mel(torch.from_numpy(short)).numpy()

    model = round_model_to_half(model)
    from beat_this.inference import split_predict_aggregate
    with torch.no_grad():
        logits = split_predict_aggregate(torch.from_numpy(spect), 1500, 6, 'keep_first', model)
    expected = np.stack([logits['beat'].numpy(), logits['downbeat'].numpy()], axis=1)

    difference = np.abs(run_model(model_path, spect) - expected).max()
    print(f'largest difference between Beat This and the ONNX file: {difference:.2e}')
    assert difference < 1e-3, 'the exported network does not reproduce Beat This'

    import dbn
    tracked = dbn.track(dbn.sigmoid(expected[:, 0]), dbn.sigmoid(expected[:, 1]), 50)
    print(f'fixture: meter {tracked["meter"]}, {len(tracked["beats"])} beats, '
          f'{60 / np.median(np.diff(tracked["beats"])):.1f} bpm (the loop is 4/4 at 112)')

    fixture_path = ENGINE / 'tests' / 'data' / 'beat-this-small.fixture.bin'
    fixture_path.parent.mkdir(parents=True, exist_ok=True)
    with open(fixture_path, 'wb') as file:
        file.write(b'ABF1')
        file.write(struct.pack('<IIII', FORMAT_VERSION, len(short), short_spect.shape[0], spect.shape[0]))
        file.write(short.astype('<f4').tobytes())                       # 3 s of audio at 22,050 Hz
        file.write(short_spect.astype('<f4').tobytes())                 # its spectrogram, [frame][band]
        file.write(spect.astype('<f4').tobytes())                       # the 36 s spectrogram
        file.write(expected.astype('<f4').tobytes())                    # PyTorch's logits for it, [frame][beat, downbeat]
        beats = tracked['frames'].astype('<i4')
        file.write(struct.pack('<II', tracked['meter'], len(beats)))
        file.write(beats.tobytes())                                     # dbn.py's beat frames
        file.write(tracked['numbers'].astype('<i4').tobytes())          # and their numbers in the bar
    print(f'{fixture_path}: {fixture_path.stat().st_size} bytes')


if __name__ == '__main__':
    main(*sys.argv[1:2])
