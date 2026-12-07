"""Compare a machine draft with a human truth.json, note by note (TRANSCRIPTION-PLAN.md, Phase 1).

    calibration/.venv/Scripts/python compare.py --work examples/take-on-me [--label default] [--json]

A draft note matches a truth note of the same part when its onset is within an eighth (0.5 beat) and its pitch is
exact; "folded" also accepts another octave. Matching is one to one, nearest onset first. Reports per part the
precision, recall and F1 (exact and folded); of the truth notes, the share matched, an octave off, wrong in pitch (an
unmatched draft note starts within the eighth) and missing; the bars with most errors; and the draft's run scored by
metric.py (melody, harmony and precision columns: the draft has no chords or key).
"""

import argparse
import json
import pathlib
import sys
from collections import Counter

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import workspace  # noqa: E402
from metric import Reference, score_frames  # noqa: E402
from truth import Truth  # noqa: E402

ROOT = HERE.parents[4]
DRAFTS = ROOT / 'calibration' / 'drafts'
TOLERANCE = 0.5  # beats


def truth_notes(truth, n_bars):
    """{part: [(absolute beat, midi, recorded bar)]} through the form."""
    out = {'melody': [], 'bass': []}
    for a in range(1, min(n_bars, len(truth.form)) + 1):
        bar = truth.bars[truth.form[a - 1] - 1]
        for part in out:
            for b, _, m in bar[part]:
                out[part].append(((a - 1) * truth.beats_per_bar + b, m, a))
    return out


def draft_notes(draft):
    out = {'melody': [], 'bass': []}
    bpb = draft['beatsPerBar']
    for bar in draft['bars']:
        for part in out:
            for b, _, m, *_ in bar[part]:
                out[part].append(((bar['bar'] - 1) * bpb + b, m, bar['bar']))
    return out


def match(draft, truth, same):
    """Greedy one-to-one matching by onset distance; returns matched (draft index, truth index) pairs."""
    pairs = sorted((abs(d[0] - t[0]), i, j) for i, d in enumerate(draft) for j, t in enumerate(truth)
                   if abs(d[0] - t[0]) <= TOLERANCE and same(d[1], t[1]))
    used_d, used_t, out = set(), set(), []
    for _, i, j in pairs:
        if i not in used_d and j not in used_t:
            used_d.add(i)
            used_t.add(j)
            out.append((i, j))
    return out


def prf(n_match, n_draft, n_truth):
    p = n_match / n_draft if n_draft else 0.0
    r = n_match / n_truth if n_truth else 0.0
    return p, r, (2 * p * r / (p + r) if p + r else 0.0)


def compare_part(d, t):
    exact = match(d, t, lambda a, b: a == b)
    folded = match(d, t, lambda a, b: a % 12 == b % 12)
    fd = {i for i, _ in folded}
    ft = {j for _, j in folded}
    exact_t = {j for _, j in exact}
    octave = len(ft - exact_t)
    rest_d = [d[i] for i in range(len(d)) if i not in fd]
    wrong = 0
    errors = Counter()
    for j, tn in enumerate(t):
        if j in ft:
            continue
        if any(abs(dn[0] - tn[0]) <= TOLERANCE for dn in rest_d):
            wrong += 1
        errors[tn[2]] += 1
    for i, dn in enumerate(d):
        if i not in fd:
            errors[dn[2]] += 1
    n = len(t)
    return {
        'truth': n, 'draft': len(d),
        'exact': dict(zip(('p', 'r', 'f1'), prf(len(exact), len(d), n))),
        'folded': dict(zip(('p', 'r', 'f1'), prf(len(folded), len(d), n))),
        'share': {'matched': len(exact) / n if n else 0, 'octave': octave / n if n else 0,
                  'wrongPitch': wrong / n if n else 0,
                  'missing': (n - len(ft) - wrong) / n if n else 0},
        'worstBars': errors.most_common(6),
    }


def compare(work, label):
    cfg = workspace.load(work)
    track = pathlib.Path(cfg['wav']).stem.replace('_Analysis', '').replace(' ', '')
    out = DRAFTS / track / label
    draft = json.load(open(out / 'draft.json'))
    truth = Truth(cfg['truth'])
    tn = truth_notes(truth, len(draft['bars']))
    dn = draft_notes(draft)
    res = {'track': track, 'label': label}
    for part in ('melody', 'bass'):
        res[part] = compare_part(dn[part], tn[part])
    r = score_frames(json.load(open(out / 'run.json')), Reference(cfg['grid'], truth))
    res['metric'] = {k: round(r[k], 4) for k in ('melody', 'harmony', 'precision', 'notesPerFrame')}
    return res


def show(res):
    print(f"{res['track']} [{res['label']}]  metric: melody {res['metric']['melody']:.3f}  harmony "
          f"{res['metric']['harmony']:.3f}  precision {res['metric']['precision']:.3f}  "
          f"notes/frame {res['metric']['notesPerFrame']:.2f}")
    for part in ('melody', 'bass'):
        c = res[part]
        e, f, s = c['exact'], c['folded'], c['share']
        print(f"  {part:6s} truth {c['truth']:3d} draft {c['draft']:3d} | exact P {e['p']:.2f} R {e['r']:.2f} "
              f"F1 {e['f1']:.3f} | folded P {f['p']:.2f} R {f['r']:.2f} F1 {f['f1']:.3f} | octave {s['octave']:.0%} "
              f"wrong {s['wrongPitch']:.0%} missing {s['missing']:.0%} | worst bars "
              + ' '.join(f'{b}:{n}' for b, n in c['worstBars']))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--work', required=True)
    ap.add_argument('--label', default='default')
    ap.add_argument('--json', action='store_true')
    args = ap.parse_args()
    res = compare(args.work, args.label)
    print(json.dumps(res)) if args.json else show(res)


if __name__ == '__main__':
    main()
