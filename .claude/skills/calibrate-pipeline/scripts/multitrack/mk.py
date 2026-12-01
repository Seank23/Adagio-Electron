"""Write a campaign batch that varies a base config. No A4: pair.py adds each track's.

usage: python mk.py PIPE BASE --vary Stage.KEY=v1,v2 [--vary ...] [--grid] [--set Stage.KEY=v ...] [--repeat] -o NAME.json
       [--root ROOT]

BASE is "best" (the best mean so far), an iteration number on the first track ("12" or "H12"), or "defaults".
--set applies to every config in the batch and shows in the names. Names read "<first-track letter><iteration> + KEY
value", so the logs say what each run changed from what. Values are read as JSON where they parse; engine.frameLength=4096
changes the engine.
"""
import argparse
import copy
import itertools
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import campaign
import workspace


def parse_value(s):
    try:
        return json.loads(s)
    except ValueError:
        return s


def base_config(root, pipe, spec):
    if spec == 'defaults':
        return {'settings': {}}, 'D'
    pairs = campaign.paired(root, pipe)
    first = next(iter(campaign.tracks(root)))
    if spec == 'best':
        p = max(pairs, key=lambda p: p['mean'])
    else:
        n = int(spec.lstrip('ABCDEFGHIJKLMNOPQRSTUVWXYZ'))
        p = next(p for p in pairs if p['rows'][first]['iteration'] == n)
    r = p['rows'][first]
    cfg = {'settings': copy.deepcopy(r['settings'])}
    if r['engine'] != workspace.DEFAULT_ENGINE:
        cfg['engine'] = r['engine']
    return cfg, f"{first[0].upper()}{r['iteration']}"


def with_change(c, key, value):
    c = copy.deepcopy(c)
    if key.startswith('engine.'):
        c.setdefault('engine', {})[key.split('.', 1)[1]] = value
    elif key == 'a4':
        c['a4'] = value
    else:
        stage, k = key.split('.', 1)
        c.setdefault('settings', {}).setdefault(stage, {})[k] = value
    return c


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('pipe')
    ap.add_argument('base')
    ap.add_argument('--root', default='.')
    ap.add_argument('--vary', action='append', default=[])
    ap.add_argument('--set', action='append', default=[])
    ap.add_argument('--grid', action='store_true')
    ap.add_argument('--repeat', action='store_true', help='include the base itself')
    ap.add_argument('-o', '--out', required=True)
    a = ap.parse_args()
    base, label = base_config(a.root, a.pipe, a.base)
    for s in a.set:
        key, v = s.split('=', 1)
        base = with_change(base, key, parse_value(v))
        label += f' + {key.split(".")[-1]} {v}'
    axes = []
    for v in a.vary:
        key, values = v.split('=', 1)
        axes.append([(key, parse_value(x)) for x in values.split(',')])
    batch = []
    if a.repeat or not axes:
        b = copy.deepcopy(base)
        b['name'] = label if a.set else f'{label} (repeat)'
        batch.append(b)
    if a.grid:
        for combo in itertools.product(*axes):
            c = base
            for key, value in combo:
                c = with_change(c, key, value)
            c['name'] = f'{label} + ' + ', '.join(f'{k.split(".")[-1]} {v}' for k, v in combo)
            batch.append(c)
    else:
        for axis in axes:
            for key, value in axis:
                c = with_change(base, key, value)
                c['name'] = f'{label} + {key.split(".")[-1]} {value}'
                batch.append(c)
    out = Path(a.root) / a.pipe / 'batches' / a.out
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(batch, indent=1), encoding='utf-8')
    for c in batch:
        print(c['name'])
    print(f'{len(batch)} configs -> {out}')


if __name__ == '__main__':
    main()
