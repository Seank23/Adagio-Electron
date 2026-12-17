"""A bar-pointer DBN (Krebs, Böck & Widmer 2015, as madmom's DBNDownBeatTrackingProcessor builds it), in numpy.

This is the reference the engine's C++ port is checked against. One HMM per candidate meter; the meter whose best
path is likeliest wins. Backpointers are kept only for the states that start a beat (every other state has exactly one
predecessor, the state before it), so memory is frames x (beats per bar x tempi), not frames x states.
"""
import numpy as np


def sigmoid(x):
    return 1.0 / (1.0 + np.exp(-x))


def refine(act, frame):
    """A beat's time in frames, between frames: the peak of a parabola through the frame and its neighbours."""
    if frame <= 0 or frame >= len(act) - 1:
        return float(frame)
    a, b, c = act[frame - 1], act[frame], act[frame + 1]
    curve = a - 2.0 * b + c
    if curve >= 0.0:                    # not a peak: a flat top or a slope
        return float(frame)
    return frame + float(np.clip(0.5 * (a - c) / curve, -0.5, 0.5))


class BarModel:
    def __init__(self, beats_per_bar, fps, min_bpm=55.0, max_bpm=215.0, transition_lambda=100.0, observation_lambda=16):
        self.bpb = beats_per_bar
        self.fps = fps
        lo, hi = 60.0 * fps / max_bpm, 60.0 * fps / min_bpm
        self.intervals = np.arange(int(np.round(lo)), int(np.round(hi)) + 1)     # frames per beat
        n_tempi = len(self.intervals)
        self.obs_lambda = observation_lambda

        # States: for each beat b, for each tempo k, positions 0 .. interval-1, contiguous.
        beat, tempo, pos = [], [], []
        self.first = np.zeros((beats_per_bar, n_tempi), dtype=np.int64)
        self.last = np.zeros((beats_per_bar, n_tempi), dtype=np.int64)
        s = 0
        for b in range(beats_per_bar):
            for k, i in enumerate(self.intervals):
                self.first[b, k] = s
                self.last[b, k] = s + i - 1
                beat += [b] * i
                tempo += [k] * i
                pos += list(range(i))
                s += i
        self.n_states = s
        self.beat = np.array(beat)
        self.tempo = np.array(tempo)
        self.pos = np.array(pos)
        is_first = np.zeros(s, dtype=bool)
        is_first[self.first.ravel()] = True
        self.is_first = is_first
        self.nonfirst = np.nonzero(~is_first)[0]

        # Tempo change at a beat boundary: from tempo j to k, exp(-lambda |i_k / i_j - 1|), each row normalised.
        ratio = self.intervals[None, :] / self.intervals[:, None]
        p = np.exp(-transition_lambda * np.abs(ratio - 1.0))
        p[p <= np.spacing(1)] = 0.0
        p /= p.sum(axis=1, keepdims=True)
        with np.errstate(divide='ignore'):
            self.log_trans = np.log(p)                                       # [from j, to k]

        # Observation classes: 2 = downbeat region, 1 = other beat region, 0 = between beats.
        in_beat = self.pos < self.intervals[self.tempo] / observation_lambda
        self.obs_class = np.where(in_beat, np.where(self.beat == 0, 2, 1), 0)

    def decode(self, p_beat, p_down):
        """p_beat: probability of any beat, p_down: of a downbeat, per frame. Returns (log prob, state path)."""
        eps = 1e-5
        beat_only = np.maximum(p_beat - p_down, eps / 2)
        down = np.maximum(p_down, eps / 2)
        between = np.maximum((1.0 - beat_only - down) / (self.obs_lambda - 1), eps / 2)
        log_obs = np.log(np.stack([between, beat_only, down], axis=1))       # [frame, class]

        T = len(p_beat)
        n_tempi = len(self.intervals)
        delta = np.full(self.n_states, -np.log(self.n_states)) + log_obs[0][self.obs_class]
        bp = np.zeros((T, self.bpb, n_tempi), dtype=np.int16)               # chosen previous tempo, beat-start states only
        new = np.empty_like(delta)
        prev_of_beat = [(b - 1) % self.bpb for b in range(self.bpb)]
        for t in range(1, T):
            new[self.nonfirst] = delta[self.nonfirst - 1]
            for b in range(self.bpb):
                from_scores = delta[self.last[prev_of_beat[b]]]              # [j]
                cand = from_scores[:, None] + self.log_trans                  # [j, k]
                j = np.argmax(cand, axis=0)
                bp[t, b] = j
                new[self.first[b]] = cand[j, np.arange(n_tempi)]
            delta = new + log_obs[t][self.obs_class]
            new = np.empty_like(delta)

        path = np.empty(T, dtype=np.int64)
        s = int(np.argmax(delta))
        best = float(delta[s])
        for t in range(T - 1, -1, -1):
            path[t] = s
            if t == 0:
                break
            if self.is_first[s]:
                b, k = self.beat[s], self.tempo[s]
                s = int(self.last[prev_of_beat[b], bp[t, b, k]])
            else:
                s = s - 1
        return best, path

    def beats(self, path, p_beat, p_down, correct=True):
        """Beat frames and their numbers in the bar (1 = downbeat), from a state path."""
        in_beat = self.obs_class[path] >= 1
        frames, numbers = [], []
        if correct:
            # Each run of frames in a beat region becomes one beat, at the frame where the network is surest.
            act = np.maximum(p_beat, p_down)
            t = 0
            T = len(path)
            while t < T:
                if in_beat[t]:
                    u = t
                    while u + 1 < T and in_beat[u + 1] and self.beat[path[u + 1]] == self.beat[path[t]]:
                        u += 1
                    f = t + int(np.argmax(act[t:u + 1]))
                    frames.append(f)
                    numbers.append(int(self.beat[path[f]]) + 1)
                    t = u + 1
                else:
                    t += 1
        else:
            starts = np.nonzero(self.pos[path] == 0)[0]
            frames = list(starts)
            numbers = [int(self.beat[path[f]]) + 1 for f in starts]
        return np.array(frames), np.array(numbers)


def track(p_beat, p_down, fps, meters=(3, 4), **kw):
    """Runs one HMM per meter, keeps the likeliest. Returns dict with beat times, numbers, meter, log probs."""
    results = {}
    for m in meters:
        model = BarModel(m, fps, **kw)
        lp, path = model.decode(p_beat, p_down)
        results[m] = (lp, model, path)
    best = max(results, key=lambda m: results[m][0])
    lp, model, path = results[best]
    frames, numbers = model.beats(path, p_beat, p_down)
    act = np.maximum(p_beat, p_down)
    tempo_frames = model.intervals[model.tempo[path]]
    return {
        'meter': best,
        'logp': {m: results[m][0] for m in results},
        'frames': frames,
        'beats': np.array([refine(act, f) for f in frames]) / fps,
        'numbers': numbers,
        'bpm_path': 60.0 * fps / tempo_frames,
    }
