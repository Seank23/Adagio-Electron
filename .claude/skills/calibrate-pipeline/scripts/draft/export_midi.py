"""Export a machine draft as MIDI aligned to the recording, for checking by ear (TRANSCRIPTION-PLAN.md, Phase 3).

    calibration/.venv/Scripts/python export_midi.py --work examples/take-on-me [--label default] [--no-truth]

Writes calibration/drafts/<track>/<label>/<track>-draft.mid, a type 1 file with:
    Draft melody, Draft bass     the draft's notes, velocity from the tracker's confidence
    Truth melody, Truth bass     the human truth.json through its form, if the workspace has one (--no-truth to skip)
    markers                      each recorded bar's number and where its melody and bass came from

The tempo map follows grid.json beat by beat, so the MIDI lines up with the audio from time 0. The time before the
first beat is one short 4/4 bar, so MIDI bar n + 1 is recorded bar n: import both at the start of a DAW project.
"""

import argparse
import json
import pathlib
import sys

import mido

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import workspace  # noqa: E402
from truth import Truth  # noqa: E402

DRAFTS = HERE.parents[4] / 'calibration' / 'drafts'
TPB = 480
PARTS = {  # name: (channel, General MIDI program)
    'Draft melody': (0, 80),   # square lead: cuts through the mix
    'Draft bass': (1, 38),     # synth bass
    'Truth melody': (2, 73),   # flute
    'Truth bass': (3, 32),     # acoustic bass
}


def tempo_track(grid, bpb):
    """Track 0: time signature, a tempo per beat, and the lead-in bar."""
    tr = mido.MidiTrack()
    tr.append(mido.MetaMessage('time_signature', numerator=bpb, denominator=4, time=0))
    lead_in = grid[0]['time']
    tr.append(mido.MetaMessage('set_tempo', tempo=max(1, round(lead_in / bpb * 1e6)), time=0))
    tick = TPB * bpb
    for i, e in enumerate(grid):
        tr.append(mido.MetaMessage('set_tempo', tempo=round((e['next'] - e['time']) * 1e6),
                                   time=tick if i == 0 else TPB))
    tr.append(mido.MetaMessage('end_of_track', time=TPB))
    return tr


def to_tick(abs_beat, bpb):
    """Absolute beat (0 = the grid's first) -> tick, after the lead-in bar."""
    return round((abs_beat + bpb) * TPB)


def note_track(name, notes, bpb):
    """notes: [(absolute beat, length, midi, velocity)]."""
    ch, program = PARTS[name]
    events = []
    for on, ln, m, vel in notes:
        events.append((to_tick(on, bpb), 1, mido.Message('note_on', channel=ch, note=int(m), velocity=vel)))
        events.append((to_tick(on + ln, bpb) - 1, 0, mido.Message('note_off', channel=ch, note=int(m), velocity=0)))
    events.sort(key=lambda e: (e[0], e[1]))
    tr = mido.MidiTrack()
    tr.append(mido.MetaMessage('track_name', name=name, time=0))
    tr.append(mido.Message('program_change', channel=ch, program=program, time=0))
    last = 0
    for tick, _, msg in events:
        tr.append(msg.copy(time=tick - last))
        last = tick
    tr.append(mido.MetaMessage('end_of_track', time=0))
    return tr


def marker_track(draft):
    bpb = draft['beatsPerBar']
    tr = mido.MidiTrack()
    tr.append(mido.MetaMessage('track_name', name='Bars', time=0))
    last = 0
    for bar in draft['bars']:
        tick = to_tick((bar['bar'] - 1) * bpb, bpb)
        text = f"bar {bar['bar']}: melody {bar['melodySource']}, bass {bar.get('bassSource', 'stem')}"
        tr.append(mido.MetaMessage('marker', text=text, time=tick - last))
        last = tick
    tr.append(mido.MetaMessage('end_of_track', time=0))
    return tr


def velocity(conf):
    return max(40, min(127, round(40 + 87 * conf)))


def export(work, label, with_truth=True):
    cfg = workspace.load(work)
    track = pathlib.Path(cfg['wav']).stem.replace('_Analysis', '').replace(' ', '')
    out = DRAFTS / track / label
    draft = json.load(open(out / 'draft.json'))
    grid = json.load(open(cfg['grid']))
    bpb = draft['beatsPerBar']

    mid = mido.MidiFile(type=1, ticks_per_beat=TPB)
    mid.tracks.append(tempo_track(grid, bpb))
    mid.tracks.append(marker_track(draft))
    for part, name in (('melody', 'Draft melody'), ('bass', 'Draft bass')):
        notes = [((b['bar'] - 1) * bpb + n[0], n[1], n[2], velocity(n[3])) for b in draft['bars'] for n in b[part]]
        mid.tracks.append(note_track(name, notes, bpb))
    counts = {}
    if with_truth and pathlib.Path(cfg['truth']).exists():
        truth = Truth(cfg['truth'])
        if not truth.weights:  # a chords-only truth has no notes worth exporting
            for part, name in (('melody', 'Truth melody'), ('bass', 'Truth bass')):
                notes = []
                for a in range(1, min(len(draft['bars']), len(truth.form)) + 1):
                    for b, ln, m in truth.bars[truth.form[a - 1] - 1][part]:
                        notes.append(((a - 1) * bpb + b, ln, m, 90))
                counts[name] = len(notes)
                mid.tracks.append(note_track(name, notes, bpb))
    path = out / f'{track}-draft.mid'
    mid.save(str(path))
    return path, counts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--work', required=True)
    ap.add_argument('--label', default='default')
    ap.add_argument('--no-truth', action='store_true')
    args = ap.parse_args()
    path, counts = export(args.work, args.label, not args.no_truth)
    print(path, counts)


if __name__ == '__main__':
    main()
