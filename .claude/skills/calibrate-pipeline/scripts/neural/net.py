"""The learned suppressor: from the engine's CQT to the share of each bin that is a note's fundamental.

Input: log magnitude under the loudest bin nearby, stacked at harmonics 1/3, 1/2, 1-7 (shifted copies, so one small
convolution sees a note's whole series). Output: one mask value per bin. Trained on synth.py's clips against
|fundamentals| / |mix|.

    python net.py NAME [--clips 12000] [--steps 12000] [--width 32] [--seed 0] [--dense] [--overlap W]
                                                                                  -> calibration/neural/NAME.pt
    predict(NAME, track)    (frames, NBINS) masks at every engine frame
"""
import argparse
import time

import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

import cqsim

MODELS = cqsim.CACHE.parent
HARMONICS = (1 / 3, 1 / 2, 1, 2, 3, 4, 5, 6, 7)
SHIFTS = [int(round(36 * np.log2(h))) for h in HARMONICS]
STRIDE = 4                                  # engine frames (hop 64) between network frames: synth.STEP
CONTEXT = 94                                # network frames either side (3 s) over which the level is taken


def features(M, gain=0.0):
    """(batch, frames, bins) magnitudes -> (batch, harmonics, frames, bins)."""
    db = 20 * torch.log10(M.clamp(min=1e-6))
    top = db.amax(-1, keepdim=True).transpose(1, 2)
    top = F.max_pool1d(top, 2 * CONTEXT + 1, 1, CONTEXT).transpose(1, 2)
    x = ((db - top + gain) / 80 + 1).clamp(0, 1.2)
    out = []
    for s in SHIFTS:
        out.append(F.pad(x[..., s:], (0, s)) if s >= 0 else F.pad(x[..., :s], (-s, 0)))
    return torch.stack(out, 1)


class Net(nn.Module):
    def __init__(self, width=32):
        super().__init__()
        def block(a, b, k):
            return nn.Sequential(nn.Conv2d(a, b, k, padding=(k[0] // 2, k[1] // 2), bias=False), nn.BatchNorm2d(b), nn.ReLU())
        self.width = width
        self.first = block(len(SHIFTS), width, (3, 5))
        self.body = nn.ModuleList([block(width, width, k) for k in ((3, 9), (3, 25), (3, 9))])
        self.last = nn.Conv2d(width, 1, (1, 3), padding=(0, 1))

    def forward(self, x):
        x = self.first(x)
        for b in self.body:
            x = x + b(x)
        return self.last(x)[:, 0]


def weights(M):
    """Where the loss looks: bins that stand over the frame's median, peaks most."""
    med = M.median(-1, keepdim=True)[0] + 1e-6
    w = (20 * torch.log10(M.clamp(min=1e-6) / med) / 20).clamp(0.02, 1)
    peak = F.pad(((M[..., 1:-1] > M[..., :-2]) & (M[..., 1:-1] >= M[..., 2:])).float(), (1, 1))
    near = F.max_pool1d(peak, 3, 1, 1) if peak.dim() == 3 else peak
    return w * (0.1 + 0.9 * near)


def on_harmonic(T):
    """Bins where a fundamental sits on harmonic 3, 5, 6 or 7 of a lower fundamental."""
    strong = T > 0.1 * T.amax(-1, keepdim=True)
    root = F.max_pool1d(strong.float(), 3, 1, 1)
    below = torch.zeros_like(T)
    for h in (3, 5, 6, 7):
        s = int(round(36 * np.log2(h)))
        below = torch.maximum(below, F.pad(root[..., :-s], (s, 0)))
    return below * (T > 0.02 * T.amax(-1, keepdim=True))


def loss_of(net, M, T, gain=0.0, overlap=0.0):
    """overlap: extra weight on the fundamentals on_harmonic finds."""
    M, T = M.float(), T.float()
    y = (T / M.clamp(min=1e-6)).clamp(0, 1)
    w = weights(M)
    if overlap:
        w = w * (1 + overlap * on_harmonic(T) * y)
    return (F.binary_cross_entropy_with_logits(net(features(M, gain)), y, reduction='none') * w).sum() / w.sum()


def peak_accuracy(net, M, T):
    M, T = M.float(), T.float()
    with torch.no_grad():
        p = torch.sigmoid(net(features(M)))
    med = M.median(-1, keepdim=True)[0]
    pk = F.pad((M[..., 1:-1] > M[..., :-2]) & (M[..., 1:-1] >= M[..., 2:]), (1, 1)) & (M > 4 * med)
    y = (T / M.clamp(min=1e-6)).clamp(0, 1)[pk] > 0.5
    q = p[pk] > 0.5
    return ((q & y).sum() / y.sum()).item(), ((~q & ~y).sum() / (~y).sum()).item()


def train(name, clips, steps, width, seed, dense=False, overlap=0.0, batch=24):
    import synth
    t0 = time.time()
    say = lambda s: print(f'[{time.time() - t0:5.0f} s] {s}', flush=True)
    M, T = synth.pool(clips, seed + 1, log=say, dense=dense)
    Mv, Tv = synth.pool(200, 10_000 + seed)
    torch.manual_seed(seed)
    net = Net(width).cuda()
    say(f'{sum(p.numel() for p in net.parameters())} parameters')
    opt = torch.optim.AdamW(net.parameters(), 2e-3, weight_decay=1e-3)
    sched = torch.optim.lr_scheduler.OneCycleLR(opt, 4e-3, steps)
    run = 0.0
    for i in range(1, steps + 1):
        j = torch.randint(clips, (batch,), device='cuda')
        loss = loss_of(net, M[j], T[j], torch.empty(batch, 1, 1, device='cuda').uniform_(-8, 4), overlap)
        opt.zero_grad()
        loss.backward()
        opt.step()
        sched.step()
        run += loss.item()
        if i % 1000 == 0:
            net.eval()
            with torch.no_grad():
                v = np.mean([loss_of(net, a, b).item() for a, b in zip(Mv.split(25), Tv.split(25))])
            keep, drop = peak_accuracy(net, Mv[:100], Tv[:100])
            say(f'step {i}: loss {run / 1000:.4f}, unseen clips {v:.4f}; fundamentals kept {keep:.3f}, other peaks dropped {drop:.3f}')
            run = 0.0
            net.train()
    MODELS.mkdir(parents=True, exist_ok=True)
    torch.save({'width': width, 'state': net.state_dict()}, MODELS / f'{name}.pt')


def load(name):
    d = torch.load(MODELS / f'{name}.pt', weights_only=True)
    net = Net(d['width']).cuda().eval()
    net.load_state_dict(d['state'])
    return net


def predict(name, track):
    net = load(name) if isinstance(name, str) else name
    S = torch.from_numpy(cqsim.cqt(track)[1]).cuda()
    out = np.zeros(S.shape, np.float32)
    with torch.no_grad():
        for o in range(STRIDE):
            X = features(S[None, o::STRIDE])
            out[o::STRIDE] = torch.sigmoid(net(X))[0].cpu().numpy()
    return out


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('name')
    ap.add_argument('--clips', type=int, default=12000)
    ap.add_argument('--steps', type=int, default=12000)
    ap.add_argument('--width', type=int, default=32)
    ap.add_argument('--seed', type=int, default=0)
    ap.add_argument('--dense', action='store_true')
    ap.add_argument('--overlap', type=float, default=0.0)
    a = ap.parse_args()
    train(**vars(a))
