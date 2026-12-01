"""Run one batch on every track of a campaign, each at its own A4, one track after another (they share port 9001).

usage: python pair.py PIPE BATCH.json [--root ROOT]        (BATCH relative to ROOT/PIPE/batches/)

A config may carry "a4": "+1" or "-1" to run that far from each track's A4 (a robustness check). A config a track has
already run (same name in its log) is skipped on that track, so a batch cut short can simply be run again.
"""
import argparse
import json
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import campaign


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('pipe')
    ap.add_argument('batch')
    ap.add_argument('--root', default='.')
    a = ap.parse_args()
    root = Path(a.root)
    batch = json.loads((root / a.pipe / 'batches' / a.batch).read_text(encoding='utf-8'))
    done = campaign.logs(root, a.pipe)
    for track, a4 in campaign.tracks(root).items():
        runs = []
        for c in batch:
            if c['name'] in done[track]:
                continue
            c = dict(c)
            c.setdefault('a4', a4)
            if isinstance(c['a4'], str):
                c['a4'] = a4 + float(c['a4'])
            runs.append(c)
        if not runs:
            continue
        work = root / a.pipe / track
        out = work / f'batch-{a.batch}'
        out.write_text(json.dumps(runs, indent=1), encoding='utf-8')
        print(f'== {a.pipe} / {track} ({len(runs)} configs)', flush=True)
        subprocess.run([sys.executable, str(campaign.SCRIPTS / 'iterate.py'), str(out), '--work', str(work)])


if __name__ == '__main__':
    main()
