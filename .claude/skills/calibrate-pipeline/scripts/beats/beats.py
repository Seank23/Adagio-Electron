"""Step 8's gate: the engine's beats on the four calibration tracks, scored exactly as reference.py scored Beat This!
small with dbn.py, and checked against its table (calibration/beats/reference.json, from step 1).

    python beats.py              (the repo's Release engine; close Adagio first, the engine needs port 9001)

The engine resamples with kfr and PyTorch with soxr, so the network's input differs in the last bits, and a beat can move
by a frame. Within the tolerances below the two are the same tracker; outside them, something in the port is wrong.
"""
import json
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import workspace                                            # noqa: E402
from adagio import Engine                                   # noqa: E402
from reference import REFERENCE_JSON, SKILL, TRACKS, score, track_config   # noqa: E402

TOLERANCE = {'f': 0.01, 'cmlt': 0.02, 'amlt': 0.02, 'downbeat_f': 0.02}


def engine_beats(engine, wav, timeout=120):
    """Load the track and wait for its beats: (the beats event's value, seconds from the load's reply)."""
    engine.load(wav)
    started = time.perf_counter()
    while time.perf_counter() - started < timeout:
        value = engine.check('getBeats')
        if value and value['state'] != 'building':
            return value, time.perf_counter() - started
        time.sleep(0.05)
    raise TimeoutError(f'no beats for {wav} within {timeout} s')


def main():
    if not REFERENCE_JSON.exists():
        sys.exit(f'{REFERENCE_JSON} is missing: run reference.py first (step 1)')
    reference = json.loads(REFERENCE_JSON.read_text(encoding='utf-8'))
    cfg = workspace.load(SKILL / 'examples' / TRACKS[0])
    engine = Engine(cfg['exe'], cfg['runs'] / 'pipelines.json', cfg['engine'])
    failures = []
    try:
        print(f'{"track":22} {"":9} {"F":>6} {"CMLt":>6} {"AMLt":>6} {"downF":>6} {"off ms":>7} {"bpm":>6}  meter  seconds')
        for track in TRACKS:
            wav, ref_beats, ref_downs = track_config(track)
            value, seconds = engine_beats(engine, wav)
            if value['state'] != 'ready':
                failures.append(f'{track}: {value.get("error")}')
                continue
            times = np.array(value['times'])
            downs = times[np.array(value['beatNumbers']) == 1]
            ours = dict(zip(['f', 'cmlt', 'amlt', 'downbeat_f', 'offset_ms', 'bpm'], score(ref_beats, ref_downs, times, downs)))
            expected = reference[track]['small0']['dbn']
            for label, row, meter, extra in (('reference', expected, expected['meter'], ''), ('engine', ours, value['beatsPerBar'], f'  {seconds:5.1f}')):
                print(f'{track:22} {label:9} {row["f"]:6.3f} {row["cmlt"]:6.3f} {row["amlt"]:6.3f} {row["downbeat_f"]:6.3f} '
                      f'{row["offset_ms"]:7.1f} {row["bpm"]:6.1f}  {meter:5}{extra}')
            for key, tolerance in TOLERANCE.items():
                if abs(ours[key] - expected[key]) > tolerance:
                    failures.append(f'{track}: {key} {ours[key]:.3f}, reference {expected[key]:.3f}')
            if value['beatsPerBar'] != expected['meter']:
                failures.append(f'{track}: meter {value["beatsPerBar"]}, reference {expected["meter"]}')
    finally:
        engine.close()
    print('\n' + ('PASS: the engine matches the reference' if not failures else 'FAIL:\n  ' + '\n  '.join(failures)))
    sys.exit(1 if failures else 0)


if __name__ == '__main__':
    main()