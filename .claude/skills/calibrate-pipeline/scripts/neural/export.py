"""Writes a trained network out for the engine: its weights, and a small test fixture the engine's tests check against.

    python export.py NAME        e.g. v2-dense
        -> engine/models/harmonics-NAME.bin
        -> engine/tests/data/harmonics-NAME.fixture.bin

The engine only runs convolutions, so each batch norm is folded into the convolution before it here.
"""
import struct
import sys

import torch
from torch.nn import functional as F

import cqsim
import net
import synth

ENGINE = cqsim.ROOT / 'engine'
FORMAT_VERSION = 1
# (input channels, output channels, kernel frames, kernel bins), in the order the engine runs them.
LAYERS = [(9, 32, 3, 5), (32, 32, 3, 9), (32, 32, 3, 25), (32, 32, 3, 9), (32, 1, 1, 3)]


def folded_layers(network):
    """Each layer as (weights, bias), batch norm folded in, weights laid out [frame][bin][input][output]."""
    layers = []
    for block in [network.first, *network.body]:
        conv, batch_norm = block[0], block[1]
        # At inference a batch norm is y * scale + shift per channel, so it can be moved into the weights and bias.
        scale = batch_norm.weight / torch.sqrt(batch_norm.running_var + batch_norm.eps)
        weights = conv.weight * scale[:, None, None, None]
        bias = batch_norm.bias - scale * batch_norm.running_mean
        layers.append((weights, bias))
    layers.append((network.last.weight, network.last.bias))
    # PyTorch stores weights as [output][input][frame][bin]. Output last lets the engine multiply
    # one input value into 32 neighbouring weights at once.
    return [(weights.permute(2, 3, 1, 0).contiguous(), bias) for weights, bias in layers]


def write_weights(network, path):
    values = torch.cat([torch.cat([weights.flatten(), bias.flatten()]) for weights, bias in folded_layers(network)])
    values = values.detach().cpu().numpy().astype('<f4')
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, 'wb') as file:
        file.write(b'AHN1')                                         # so the engine can tell it's the right kind of file
        file.write(struct.pack('<II', FORMAT_VERSION, len(values)))
        file.write(values.tobytes())
    return values


def run_from_exported(values, magnitudes):
    """Runs the network from the exported numbers alone, so a layout mistake shows up here and not in the engine."""
    x = net.features(magnitudes[None])
    offset = 0
    for index, (inputs, outputs, frames, bins) in enumerate(LAYERS):
        count = frames * bins * inputs * outputs
        weights = torch.from_numpy(values[offset:offset + count].copy()).reshape(frames, bins, inputs, outputs)
        bias = torch.from_numpy(values[offset + count:offset + count + outputs].copy())
        offset += count + outputs
        y = F.conv2d(x, weights.permute(3, 2, 0, 1), bias, padding=(frames // 2, bins // 2))
        if index == 0:
            x = F.relu(y)                    # first layer
        elif index < len(LAYERS) - 1:
            x = x + F.relu(y)                # the three body layers add their input back
        else:
            x = y                            # last layer
    assert offset == len(values)
    return torch.sigmoid(x)[0, 0]


def main(name):
    network = net.load(name).cpu()
    weights_path = ENGINE / 'models' / f'harmonics-{name}.bin'
    values = write_weights(network, weights_path)
    print(f'{weights_path}: {len(values)} weights')

    # Two synthetic clips back to back: 312 frames, enough to cross a 128-frame chunk and a 3 s level window.
    # Synthetic, so the fixture holds nothing from a recording.
    mixes, _ = synth.pool(2, seed=20261207)
    magnitudes = mixes.float().cpu().reshape(-1, mixes.shape[-1])
    with torch.no_grad():
        expected = torch.sigmoid(network(net.features(magnitudes[None])))[0]
        rebuilt = run_from_exported(values, magnitudes)
    difference = (expected - rebuilt).abs().max().item()
    print(f'largest difference between PyTorch and the exported weights: {difference:.2e}')
    assert difference < 1e-5, 'the exported weights do not reproduce the network'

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