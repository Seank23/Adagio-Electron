"""A calibration campaign over several tracks: one directory per pipeline, one workspace per track inside it.

    ROOT/campaign.json      {"tracks": {"hdiyl": {"a4": 441}, "tom": {"a4": 437}}}   (in order; names are yours)
    ROOT/<pipeline>/<track>/   an ordinary workspace (calibration.json naming that pipeline, truth.json, grid.json, runs/)
    ROOT/<pipeline>/batches/   batch files written by mk.py and run on every track by pair.py

Every config runs on each track at that track's A4, and both.py ranks configs by the mean of their totals. Every script
takes --root ROOT (default: the current directory).
"""
import json
import sys
from pathlib import Path

if hasattr(sys.stdout, 'reconfigure'):
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')

SCRIPTS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SCRIPTS))


def tracks(root):
    """{track: a4} in campaign order."""
    c = json.loads((Path(root) / 'campaign.json').read_text(encoding='utf-8'))
    return {name: t['a4'] for name, t in c['tracks'].items()}


def logs(root, pipe):
    """{track: {config name: log row}}; a name run twice keeps its last row."""
    out = {}
    for t in tracks(root):
        f = Path(root) / pipe / t / 'runs' / 'log.jsonl'
        rows = [json.loads(l) for l in open(f, encoding='utf-8')] if f.exists() else []
        out[t] = {r['name']: r for r in rows}
    return out


def paired(root, pipe):
    """Configs every track has run, in the first track's order: [{'name', 'rows': {track: row}, 'mean'}]."""
    lg = logs(root, pipe)
    names = list(tracks(root))
    first = lg[names[0]]
    out = []
    for n, row in sorted(first.items(), key=lambda kv: kv[1]['iteration']):
        if all(n in lg[t] for t in names):
            rows = {t: lg[t][n] for t in names}
            out.append({'name': n, 'rows': rows, 'mean': sum(r['total'] for r in rows.values()) / len(rows)})
    return out
