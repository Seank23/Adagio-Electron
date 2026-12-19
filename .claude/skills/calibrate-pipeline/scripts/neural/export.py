"""Writes a trained network out for the engine: its weights, and a small test fixture the engine's tests check against.

    python export.py NAME        e.g. v2-dense
        -> engine/models/harmonics-NAME.onnx
        -> engine/tests/data/harmonics-NAME.fixture.bin

Before anything is kept, ONNX Runtime, the library the engine runs it with, has to give PyTorch's answers.
"""
import struct
import sys

import numpy as np
import onnxruntime as ort
import torch
from torch import nn

import cqsim
import net
import synth

ENGINE = cqsim.ROOT / 'engine'
FORMAT_VERSION = 1


class EngineNet(nn.Module):
    """The network as the engine calls it: features [frame][bin][harmonic] in, shares [frame][bin] out."""
    def __init__(self, network):
        super().__init__()
        self.network = network

    def forward(self, features):
        return torch.sigmoid(self.network(features.permute(2, 0, 1)[None]))[0]


def write_model(network, example, path):
    """Any number of frames. The exporter folds each batch norm into the convolution before it."""
    path.parent.mkdir(parents=True, exist_ok=True)
    torch.onnx.export(EngineNet(network).eval(), (example,), str(path), opset_version=17, dynamo=False,
                      input_names=['features'], output_names=['shares'],
                      dynamic_axes={'features': {0: 'frames'}, 'shares': {0: 'frames'}})


def run_model(path, features):
    session = ort.InferenceSession(str(path), providers=['CPUExecutionProvider'])
    return session.run(None, {'features': features.numpy()})[0]


def main(name):
    network = net.load(name).cpu()
    # Two synthetic clips back to back: 312 frames, enough to cross a 128-frame chunk and a 3 s level window.
    # Synthetic, so the fixture holds nothing from a recording.
    mixes, _ = synth.pool(2, seed=20261207)
    magnitudes = mixes.float().cpu().reshape(-1, mixes.shape[-1])
    features = net.features(magnitudes[None])[0].permute(1, 2, 0).contiguous()     # [frame][bin][harmonic]
    with torch.no_grad():
        expected = torch.sigmoid(network(net.features(magnitudes[None])))[0]

    model_path = ENGINE / 'models' / f'harmonics-{name}.onnx'
    write_model(network, features[:128], model_path)
    difference = np.abs(expected.numpy() - run_model(model_path, features)).max()
    print(f'{model_path}: {model_path.stat().st_size} bytes; largest difference between PyTorch and ONNX Runtime {difference:.2e}')
    assert difference < 1e-5, 'ONNX Runtime does not reproduce the network'

    fixture_path = ENGINE / 'tests' / 'data' / f'harmonics-{name}.fixture.bin'
    fixture_path.parent.mkdir(parents=True, exist_ok=True)
    frames, bins = magnitudes.shape
    with open(fixture_path, 'wb') as file:
        file.write(b'AHF1')
        file.write(struct.pack('<III', FORMAT_VERSION, frames, bins))
        file.write(magnitudes.numpy().astype('<f4').tobytes())
        file.write(expected.numpy().astype('<f4').tobytes())
    print(f'{fixture_path}: {frames} frames of {bins} bins')


if __name__ == '__main__':
    main(sys.argv[1])