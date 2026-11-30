"""ChordPredictor (engine/src/Analysis/Stages/ChordPredictor.h) in Python, run on a saved run's notes, so a change to
what the chord stage sees, or to how it chooses, can be scored in seconds without an engine run. The saved notes are
what the stage saw: the analysis event carries the notes after every stage before it, the Key Gate included.

Both of the stage's algorithms:
  Rotations   every class over SCORE_THRESHOLD in every candidate, one candidate per root (hps and partialTracking, and
              constantQ before 2026-11-29). It reproduced the engine's top chord on 99.5% (How Deep Is Your Love, run
              140) and 100% (Take On Me, run 62) of frames; the rest were ties between chords of the same classes,
              which std::sort may order either way. It needs no A4: a root's frequency counts only against the others'.
  Templates   each quality on each root, scored by its classes' share of the histogram less NOTE_COST apiece, plus the
              bass and hold priors (constantQ's since 2026-11-29). It needs the run's A4 to place notes against
              BASS_BELOW, since the saved notes carry MIDI and cents, not Hz.

  predict(frames, weight=None, algorithm='Templates', a4=440.0, **settings)
      the top chord name per frame (None where the engine names none). settings override constantQ's values
      (ROLLING_WINDOW, SCORE_THRESHOLD, NOTE_COST, BASS_PRIOR, BASS_BELOW, CHORD_HOLD). weight(i, ni, note) multiplies
      note ni of frame i in the histogram; 0 leaves it out of the window altogether (histogram, presence and the
      prominent note), as if it had never reached the stage.
  with_chords(frames, names)   copies of the frames carrying those names, for metric.py

usage: python chordsim.py runs/NNN.json [--work DIR] [--a4 HZ]
       replays both algorithms with constantQ's values and checks each against the run's own chords. A4 comes from
       the run's entry in runs/log.jsonl unless given.
"""
import argparse
import collections
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import workspace
from metric import Reference, score_frames

NOTE_NAMES = ['C', 'Db', 'D', 'Eb', 'E', 'F', 'Gb', 'G', 'Ab', 'A', 'Bb', 'B']
EXT = {1: 'b9', 2: '9', 3: '#9', 4: 'b11', 5: '11', 6: '+11', 8: '#5', 9: '6', 10: 'm7', 11: 'maj7'}
HOP_SECONDS = 64 / 8000     # stepFrame weights each frame by one hop
CONSTANT_Q = {'ROLLING_WINDOW': 0.5, 'SCORE_THRESHOLD': 0.07, 'NOTE_COST': 0.09, 'BASS_PRIOR': 1.0, 'BASS_BELOW': 160.0,
              'CHORD_HOLD': 0.25}
ROOT_TIE_BREAK = 1e-3
# ChordPredictor's Templates table, in its order: a tie goes to the earlier root, then the earlier quality.
TEMPLATES = [('', [0, 4, 7]), ('6/9', [0, 4, 7, 2, 9]), ('11', [0, 4, 7, 2, 10, 5]), ('9', [0, 4, 7, 2, 10]),
             ('maj13', [0, 4, 7, 2, 11, 9]), ('maj9', [0, 4, 7, 2, 11]), ('add9', [0, 4, 7, 2]), ('6', [0, 4, 7, 9]),
             ('7b9', [0, 4, 7, 10, 1]), ('7#9', [0, 4, 7, 10, 3]), ('7', [0, 4, 7, 10]), ('maj7', [0, 4, 7, 11]),
             ('m6', [0, 3, 7, 9]), ('m9', [0, 3, 7, 10, 2]), ('m7', [0, 3, 7, 10]), ('mM7', [0, 3, 7, 11]),
             ('m', [0, 3, 7]), ('7sus2', [0, 2, 7, 10]), ('sus2', [0, 2, 7]), ('9sus4', [0, 5, 7, 10, 2]),
             ('7sus4', [0, 5, 7, 10]), ('sus4', [0, 5, 7]), ('dim7', [0, 3, 6, 9]), ('m7b5', [0, 3, 6, 10]),
             ('dim', [0, 3, 6]), ('aug', [0, 4, 8]), ('5', [0, 7])]


def remaining(iv):
    """AddRemainingNotes."""
    if not iv:
        return ''
    out = ' ('
    for x in iv:
        out += EXT.get(x, '')
        if x != iv[-1]:
            out += ', '
    return out + ')'


def quality(intervals):
    """GetChordQuality: (quality or 'N/A', fifthOmitted)."""
    iv = list(intervals)
    omitted = 0
    has = lambda v: v in iv

    def rm(*vs):
        for v in vs:
            while v in iv:
                iv.remove(v)

    while omitted <= 1:
        if has(4) and has(7):
            rm(4, 7)
            if has(2):
                rm(2)
                if has(9):
                    rm(9)
                    return '6/9' + remaining(iv), omitted
                if has(10):
                    rm(10)
                    if has(5):
                        rm(5)
                        return '11' + remaining(iv), omitted
                    return '9' + remaining(iv), omitted
                if has(11):
                    rm(11)
                    if has(9):
                        rm(9)
                        return 'maj13' + remaining(iv), omitted
                    return 'maj9' + remaining(iv), omitted
                return 'add9' + remaining(iv), omitted
            if has(9):
                rm(9)
                return '6' + remaining(iv), omitted
            if has(10):
                rm(10)
                if has(1):
                    rm(1)
                    return '7b9' + remaining(iv), omitted
                if has(3):
                    rm(3)
                    return '7#9' + remaining(iv), omitted
                return '7' + remaining(iv), omitted
            if has(11):
                rm(11)
                return 'maj7' + remaining(iv), omitted
            return '' + remaining(iv), omitted
        if has(3) and has(7):
            rm(3, 7)
            if has(9):
                rm(9)
                return 'm6' + remaining(iv), omitted
            if has(10):
                rm(10)
                if has(2):
                    rm(2)
                    return 'm9' + remaining(iv), omitted
                return 'm7' + remaining(iv), omitted
            if has(11):
                rm(11)
                return 'mM7' + remaining(iv), omitted
            return 'm' + remaining(iv), omitted
        if has(2) and has(7) and not (has(5) and has(10)):
            seventh = has(10)
            rm(2, 7)
            if seventh:
                rm(10)
                return '7sus2' + remaining(iv), omitted
            return 'sus2' + remaining(iv), omitted
        if has(5) and has(7):
            seventh, ninth = has(10), has(2)
            rm(5, 7)
            if seventh:
                rm(10)
                if ninth:
                    rm(2)
                    return '9sus4' + remaining(iv), omitted
                return '7sus4' + remaining(iv), omitted
            return 'sus4' + remaining(iv), omitted
        if has(3) and has(6):
            rm(3, 6)
            if has(9):
                rm(9)
                return 'dim7' + remaining(iv), omitted
            if has(10):
                rm(10)
                return 'm7b5' + remaining(iv), omitted
            return 'dim' + remaining(iv), omitted
        if has(4) and has(8):
            rm(4, 8)
            return 'aug' + remaining(iv), omitted
        if has(7) and len(iv) == 1 and omitted == 0:
            return '5', omitted
        iv.append(7)
        omitted += 1
    return 'N/A', omitted


def normalise(v):
    lo, hi = min(v), max(v)
    if hi - lo > 1e-6:
        return [(x - lo) / (hi - lo) for x in v]
    return v


def centred(v, sign=1):
    avg = sum(v) / len(v)
    return [sign * (x - avg) for x in v]


def choose_template(hist, bass, previous, s):
    """MatchTemplates: (root, quality) of the best candidate, or None when the histogram is empty."""
    if sum(hist) <= 0:
        return None
    cost = s['NOTE_COST']
    bass_max = max(bass)
    best = None
    for root in range(12):
        for q, intervals in TEMPLATES:
            score = ROOT_TIE_BREAK * hist[root]
            for iv in intervals:
                score += hist[(root + iv) % 12] - cost
            if bass_max > 0:
                score += s['BASS_PRIOR'] * cost * bass[root] / bass_max
            if previous == (root, q):
                score += s['CHORD_HOLD'] * cost
            if best is None or score > best[0]:
                best = (score, root, q)
    return best[1], best[2]


def predict(frames, weight=None, algorithm='Templates', a4=440.0, **settings):
    s = {**CONSTANT_Q, **settings}
    window, threshold = s['ROLLING_WINDOW'], s['SCORE_THRESHOLD']
    out = []
    win = collections.deque()
    previous_root = ''
    previous = None
    for i, f in enumerate(frames):
        t = f['t']
        notes = []
        for ni, n in enumerate(f['notes']):
            w = weight(i, ni, n) if weight else 1.0
            if w > 0:
                freq = a4 * 2 ** ((n[0] - 69) / 12 + n[3] / 1200)
                notes.append((n[0], n[1], n[2], freq, w))
        win.append((t, HOP_SECONDS, notes))
        while win and abs(t - win[0][0]) > window:
            win.popleft()

        hist = [0.0] * 12
        bass = [0.0] * 12
        presence = [0.0] * 12
        classes = collections.defaultdict(list)
        for (_, dt, ns) in win:
            sounded = [False] * 12
            for (m, score, mag, freq, w) in ns:
                pc = m % 12
                hist[pc] += score * dt * w
                if freq < s['BASS_BELOW']:
                    bass[pc] += score * dt * w
                classes[pc].append((score, mag, freq))
                sounded[pc] = True
            for k in range(12):
                if sounded[k]:
                    presence[k] += dt
        if not classes:
            out.append(None)        # the stage returns early: no chords, and the previous chord stands
            continue
        total = sum(hist)
        if total > 0:
            hist = [h / total for h in hist]

        if algorithm == 'Templates':
            previous = choose_template(hist, bass, previous, s)
            out.append(NOTE_NAMES[previous[0]] + previous[1] if previous else None)
            continue

        chord_notes = [k for k in range(12) if hist[k] >= threshold]
        prominent = {k: max(v, key=lambda x: x[0]) for k, v in classes.items()}

        chords = []
        order = list(chord_notes)
        for _ in range(len(order)):
            root = order[0]
            intervals = [(order[j] - root) % 12 for j in range(1, len(order))]
            q, omitted = quality(intervals)
            if q != 'N/A':
                p = prominent[root]
                ext = len(intervals) - 2 if omitted == 1 else max(len(intervals) - 3, 0)
                chords.append(dict(root=NOTE_NAMES[root], name=NOTE_NAMES[root] + q, mag=p[1], freq=p[2],
                                   presence=presence[root], ext=ext, sus='sus' in q, omitted=omitted))
            order = order[1:] + order[:1]
        if not chords:
            out.append(None)
            previous_root = ''
            continue
        mags = normalise(centred([c['mag'] for c in chords]))
        occ = normalise(centred([c['presence'] for c in chords]))
        fr = normalise(centred([c['freq'] for c in chords], -1))
        ex = normalise(centred([c['ext'] for c in chords], -1))
        ns = [-1.0 if c['sus'] else 1.0 for c in chords]
        fo = normalise([-c['omitted'] for c in chords])
        pb = [1.0 if previous_root == c['root'] else 0.0 for c in chords]
        prob = normalise([1.1 * mags[k] + 1.0 * occ[k] + 2.3 * ex[k] + 1.8 * fr[k] + 1.0 * ns[k] + 1.0 * fo[k] + 0.7 * pb[k]
                          for k in range(len(chords))])
        best = max(range(len(chords)), key=lambda k: prob[k])
        out.append(chords[best]['name'])
        previous_root = chords[best]['root']
    return out


def with_chords(frames, names):
    out = []
    for f, n in zip(frames, names):
        g = dict(f)
        g['chords'] = [(n, 1.0)] if n else []
        out.append(g)
    return out


def run_a4(cfg, frames_arg):
    """The A4 the run was made with, from its entry in runs/log.jsonl (runs/NNN.json is iteration NNN)."""
    stem = os.path.splitext(os.path.basename(frames_arg))[0]
    log = workspace.path(cfg, 'runs/log.jsonl')
    if not stem.isdigit() or not os.path.exists(log):
        return None
    for line in open(log, encoding='utf-8'):
        entry = json.loads(line)
        if entry.get('iteration') == int(stem):
            return entry.get('a4')
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('frames')
    ap.add_argument('--work', default='.')
    ap.add_argument('--a4', type=float, default=None)
    a = ap.parse_args()
    cfg = workspace.load(a.work)
    ref = Reference(cfg['grid'], cfg['truth'])
    frames = json.load(open(workspace.path(cfg, a.frames)))
    a4 = a.a4 or run_a4(cfg, a.frames) or 440.0
    engine = [f['chords'][0][0] if f['chords'] else None for f in frames]
    run = score_frames(frames, ref)
    print(f'as run: chord {run["chord"]:.4f}, total {run["total"]:.4f} (A4 {a4:g})')
    for algorithm in ('Rotations', 'Templates'):
        names = predict(frames, algorithm=algorithm, a4=a4)
        same = sum(x == y for x, y in zip(names, engine))
        sim = score_frames(with_chords(frames, names), ref)
        print(f'{algorithm:9s}: top chord agrees on {same}/{len(frames)} frames ({same / len(frames):.1%}); '
              f'chord {sim["chord"]:.4f}, total {sim["total"]:.4f}')
        diffs = collections.Counter((y, x) for x, y in zip(names, engine) if x != y)
        for (e, s), n in diffs.most_common(4 if same / len(frames) > 0.9 else 0):
            print(f'  {n:5d} frames: engine {e}, replica {s}')


if __name__ == '__main__':
    main()
