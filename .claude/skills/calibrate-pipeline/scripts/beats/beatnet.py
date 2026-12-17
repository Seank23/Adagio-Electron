"""Beat This! small, written out from the flat array of weights export.py collects, so it exports to a small, fast ONNX file.

export.py checks it against Beat This's own PyTorch model before writing anything. It differs in one way only: attention
runs one sequence at a time, where the original runs a block's sequences as one batch, which at 1500 frames takes a
288 MB score matrix per block instead of 9 MB.

Layout of every tensor: channel last. A linear layer's weights are [in][out]; a convolution's [time][freq][in][out].
"""
import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

MEL_BANDS = 128
STEM_DIM = 32
DIM = 128               # the small model's transformer width (the full model's is 512)
HEAD_DIM = 32
LAYERS = 6
CHUNK_FRAMES = 1500     # 30 s at 50 frames a second
BORDER_FRAMES = 6


def layout(dim=DIM):
    """(name, shape) of every exported tensor, in the order export.py collects them."""
    out = [('stem.bn.scale', (MEL_BANDS,)), ('stem.bn.shift', (MEL_BANDS,)),
           ('stem.conv.w', (3, 4, 1, STEM_DIM)), ('stem.conv.b', (STEM_DIM,))]

    def attention_and_ff(prefix, c):
        h = c // HEAD_DIM
        return [(f'{prefix}.attn.norm', (c,)), (f'{prefix}.attn.qkv', (c, 3 * c)),
                (f'{prefix}.attn.gate.w', (c, h)), (f'{prefix}.attn.gate.b', (h,)), (f'{prefix}.attn.out', (c, c)),
                (f'{prefix}.ff.norm', (c,)), (f'{prefix}.ff.w1', (c, 4 * c)), (f'{prefix}.ff.b1', (4 * c,)),
                (f'{prefix}.ff.w2', (4 * c, c)), (f'{prefix}.ff.b2', (c,))]

    c = STEM_DIM
    for block in range(3):
        out += attention_and_ff(f'block{block}.freq', c)
        out += attention_and_ff(f'block{block}.time', c)
        out += [(f'block{block}.conv.w', (3, 2, c, 2 * c)), (f'block{block}.conv.b', (2 * c,))]
        c *= 2
    out += [('proj.w', (c * 4, dim)), ('proj.b', (dim,))]
    for layer in range(LAYERS):
        out += attention_and_ff(f'layer{layer}', dim)
    out += [('final.norm', (dim,)), ('head.w', (dim, 2)), ('head.b', (2,))]
    return out


VALUE_COUNT = sum(int(np.prod(shape)) for _, shape in layout())     # 2,099,464


def unpack(values):
    """The flat array as a dict of named arrays."""
    tensors, offset = {}, 0
    for name, shape in layout():
        n = int(np.prod(shape))
        tensors[name] = values[offset:offset + n].reshape(shape)
        offset += n
    assert offset == len(values), f'{len(values)} values, layout needs {offset}'
    return tensors


class BeatNet(nn.Module):
    """Log-mel spectrogram [frames][128], at most 1500 frames -> logits [frames][beat, downbeat]."""
    def __init__(self, values):
        super().__init__()
        for name, array in unpack(values).items():
            # Kept as half floats, so the file is 4 MB; weight() widens them, and ONNX Runtime does that once, on loading.
            self.register_buffer(name.replace('.', '_'), torch.from_numpy(array.astype(np.float16)))

    def weight(self, name):
        return getattr(self, name.replace('.', '_')).float()

    def rms_norm(self, x, name):
        return x * torch.rsqrt(x.square().mean(-1, keepdim=True).clamp(min=1e-24)) * self.weight(name)

    def rotary(self, frames):
        """cos and sin of position x 10000^(-i/16), for rotating the pairs (2i, 2i+1), as rotary-embedding-torch does."""
        steps = torch.arange(0, HEAD_DIM, 2, dtype=torch.float32) / HEAD_DIM
        angles = torch.arange(frames, dtype=torch.float32)[:, None] * (10000.0 ** -steps)[None, :]
        return angles.cos(), angles.sin()

    def attention(self, x, name, batches):
        """x [sequences][length][channels], worked through in that many batches. Returns the residual to add."""
        channels = x.shape[-1]
        heads = channels // HEAD_DIM
        normed = self.rms_norm(x, f'{name}.attn.norm')
        split = lambda t: t.unflatten(-1, (heads, HEAD_DIM)).transpose(1, 2)                # [sequence][head][length][32]
        queries, keys, values = (split(t) for t in (normed @ self.weight(f'{name}.attn.qkv')).split(channels, dim=-1))
        cos, sin = self.rotary(x.shape[1])

        def rotate(t):
            even, odd = t[..., 0::2], t[..., 1::2]
            return torch.stack([even * cos - odd * sin, odd * cos + even * sin], dim=-1).flatten(-2)

        def attend(q, k, v):
            return torch.softmax(q @ k * HEAD_DIM ** -0.5, dim=-1) @ v

        queries, keys = rotate(queries), rotate(keys).transpose(-1, -2)
        if batches == 1:
            attended = attend(queries, keys, values)
        else:
            attended = torch.cat([attend(queries[i:i + 1], keys[i:i + 1], values[i:i + 1]) for i in range(batches)])
        gates = torch.sigmoid(normed @ self.weight(f'{name}.attn.gate.w') + self.weight(f'{name}.attn.gate.b'))
        attended = attended * gates.transpose(1, 2)[..., None]
        return attended.transpose(1, 2).flatten(-2) @ self.weight(f'{name}.attn.out')

    def feed_forward(self, x, name):
        hidden = F.gelu(self.rms_norm(x, f'{name}.ff.norm') @ self.weight(f'{name}.ff.w1') + self.weight(f'{name}.ff.b1'))
        return hidden @ self.weight(f'{name}.ff.w2') + self.weight(f'{name}.ff.b2')

    def sublayers(self, x, name, batches=1):
        x = x + self.attention(x, name, batches)
        return x + self.feed_forward(x, name)

    def conv(self, x, name, stride):
        """x [frames][bands][channels]: 3 frames, padded, by stride bands."""
        weights = self.weight(f'{name}.w').permute(3, 2, 0, 1)
        y = F.conv2d(x.permute(2, 0, 1)[None], weights, self.weight(f'{name}.b'), stride=(1, stride), padding=(1, 0))
        return F.gelu(y[0].permute(1, 2, 0))

    def forward(self, spect):
        frames = spect.shape[0]
        x = spect * self.weight('stem.bn.scale') + self.weight('stem.bn.shift')
        x = self.conv(x[:, :, None], 'stem.conv', 4)                                        # [frames][32 bands][32]
        bands = 32
        for block in range(3):
            # Every frame is a sequence over the bands: short, so all at once. Every band is one over the frames: one at a time.
            x = self.sublayers(x, f'block{block}.freq')
            x = self.sublayers(x.transpose(0, 1), f'block{block}.time', batches=bands).transpose(0, 1)
            x = self.conv(x, f'block{block}.conv', 2)
            bands //= 2
        x = x.transpose(1, 2).reshape(frames, -1)                                           # feature = channel * 4 + band
        x = (x @ self.weight('proj.w') + self.weight('proj.b'))[None]
        for layer in range(LAYERS):
            x = self.sublayers(x, f'layer{layer}')
        z = self.rms_norm(x[0], 'final.norm') @ self.weight('head.w') + self.weight('head.b')
        return torch.stack([z[:, 0] + z[:, 1], z[:, 1]], dim=1)                             # the sum head


def chunk_starts(n):
    """Beat This's split_piece: chunks of 1500 overlapping by 2 x 6, the last moved back to end with the track."""
    starts = list(range(-BORDER_FRAMES, n - BORDER_FRAMES, CHUNK_FRAMES - 2 * BORDER_FRAMES))
    if n > CHUNK_FRAMES - 2 * BORDER_FRAMES:
        starts[-1] = n - (CHUNK_FRAMES - BORDER_FRAMES)
    return starts


def run_track(run_chunk, spect):
    """A whole track's spectrogram [N, 128] -> logits [N, 2], chunked and stitched as Beat This's inference does."""
    n = spect.shape[0]
    out = np.full((n, 2), -1000.0, dtype=np.float32)
    owned_from = 0
    for start in chunk_starts(n):
        first, last = max(start, 0), min(start + CHUNK_FRAMES, n)
        left = first - start
        right = max(0, min(BORDER_FRAMES, start + CHUNK_FRAMES - n))
        chunk = np.concatenate([np.zeros((left, MEL_BANDS), np.float32), spect[first:last], np.zeros((right, MEL_BANDS), np.float32)])
        logits = run_chunk(chunk)
        # Keep the first chunk's answer where two overlap; never the 6 frames at either edge of a chunk.
        lo, hi = max(start + BORDER_FRAMES, owned_from), min(start + CHUNK_FRAMES - BORDER_FRAMES, n)
        if hi > lo:
            out[lo:hi] = logits[lo - start:hi - start]
            owned_from = hi
    return out
