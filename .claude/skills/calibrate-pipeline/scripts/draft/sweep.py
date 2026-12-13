"""Draft and compare HDIYL and TOM under several drafting settings (TRANSCRIPTION-PLAN.md, Phase 1, step 4).

    calibration/.venv/Scripts/python sweep.py "label: key=value key=value" ["label: ..."] [--part melody|bass]

Prints one line per setting and track: folded F1 per part (the Phase 1 bar is 0.85), exact F1, and the metric's
melody and harmony columns. The settings are tuned here, on the human truths, never on Cariño.
"""

import argparse
import json
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import compare  # noqa: E402
import draft  # noqa: E402
import workspace  # noqa: E402

EXAMPLES = HERE.parents[1] / 'examples'
TRACKS = ['how-deep-is-your-love', 'take-on-me']


def parse(spec):
    label, _, rest = spec.partition(':')
    settings = {}
    for kv in rest.split():
        k, v = kv.split('=', 1)
        if k not in draft.DEFAULTS:
            raise SystemExit(f'unknown setting {k}')
        settings[k] = v if isinstance(draft.DEFAULTS[k], str) else type(draft.DEFAULTS[k])(v)
    return label.strip(), settings


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('specs', nargs='+')
    args = ap.parse_args()
    results = []
    for spec in args.specs:
        label, settings = parse(spec)
        for t in TRACKS:
            work = EXAMPLES / t
            cfg = workspace.load(work)
            track = pathlib.Path(cfg['wav']).stem.replace('_Analysis', '').replace(' ', '')
            d, frames, _ = draft.make_draft(cfg, draft.STEMS / track, settings)
            out = draft.DRAFTS / track / label
            out.mkdir(parents=True, exist_ok=True)
            (out / 'draft.json').write_text(json.dumps(d, indent=1))
            (out / 'run.json').write_text(json.dumps(frames))
            r = compare.compare(work, label)
            results.append(r)
            m, b = r['melody'], r['bass']
            print(f"{label:22s} {track[:8]:8s} melody F1 {m['folded']['f1']:.3f} (exact {m['exact']['f1']:.3f}, "
                  f"P {m['folded']['p']:.2f} R {m['folded']['r']:.2f})  bass F1 {b['folded']['f1']:.3f} "
                  f"(exact {b['exact']['f1']:.3f}, P {b['folded']['p']:.2f} R {b['folded']['r']:.2f})  "
                  f"metric mel {r['metric']['melody']:.3f} harm {r['metric']['harmony']:.3f}", flush=True)
    (draft.DRAFTS / 'sweep-last.json').write_text(json.dumps(results, indent=1))


if __name__ == '__main__':
    main()
