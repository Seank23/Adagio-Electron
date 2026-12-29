// The beats: the slice's bar numbers, the lookups, the router's part, the readouts, the hints and the ruler.
import { afterEach, describe, expect, it, vi } from 'vitest';
import { act, fireEvent, screen } from '@testing-library/react';
import { ConfigProvider } from 'antd';
import EngineEventRouter from '../src/router/EngineEventRouter';
import BeatReadouts from '../src/components/BeatReadouts';
import TimelineRuler from '../src/components/TimelineRuler';
import { PaletteContext } from '../src/theme/PaletteContext';
import { PALETTES } from '../src/theme/tokens';
import beatsReducer, { awaitBeats, setBeats } from '../src/store/beatsSlice';
import { setCurrentTime } from '../src/store/playbackSlice';
import { setRulerUnit } from '../src/store/settingsSlice';
import { barBeatAt, beatIndexAt, localTempoAt, tempoRangeAround, widenTempoRange } from '../src/utils/beats';
import { LIMITS } from '../src/utils/protocol';
import { FakeEngine, TRACK, flush, openTrack, renderWithEngine } from './helpers';

// Two pickup beats, then three bars of 4/4 at 120 BPM, as BeatAnalysis::ToJsonLocked sends them.
const BEATS = {
    path: TRACK.path,
    state: 'ready',
    beatsPerBar: 4,
    tempo: 120,
    times: [0, 0.5, 1, 1.5, 2, 2.5, 3, 3.5, 4, 4.5, 5, 5.5, 6, 6.5],
    beatNumbers: [3, 4, 1, 2, 3, 4, 1, 2, 3, 4, 1, 2, 3, 4],
    hints: { beatsPerBar: 0, minBpm: 55, maxBpm: 215 },
};
const FAILED = { path: TRACK.path, state: 'failed', error: 'no model', hints: BEATS.hints };

describe('beatsSlice', () => {
    it('numbers the bars from the first downbeat, with the pickup in bar 0', () => {
        expect(beatsReducer(undefined, setBeats(BEATS)).bars).toEqual([0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3]);
    });

    it('goes back to no beats for a null reply', () => {
        const state = beatsReducer(beatsReducer(undefined, setBeats(BEATS)), setBeats(null));
        expect(state.state).toBe('none');
        expect(state.times).toEqual([]);
    });
});

describe('beat lookups', () => {
    const beats = beatsReducer(undefined, setBeats(BEATS));

    it('finds the last beat at or before a time', () => {
        expect(beatIndexAt([], 1)).toBe(-1);
        expect(beatIndexAt(BEATS.times, -1)).toBe(-1);
        expect(beatIndexAt(BEATS.times, 0)).toBe(0);
        expect(beatIndexAt(BEATS.times, 1.24)).toBe(2);
        expect(beatIndexAt(BEATS.times, 99)).toBe(BEATS.times.length - 1);
    });

    it('gives bar and beat, and the first beat\'s before it', () => {
        expect(barBeatAt(beats, -0.2)).toEqual({ bar: 0, beat: 3 });
        expect(barBeatAt(beats, 1.2)).toEqual({ bar: 1, beat: 1 });
        expect(barBeatAt(beats, 3.6)).toEqual({ bar: 2, beat: 2 });
    });

    it('gives the local tempo from the beats around the time', () => {
        expect(localTempoAt(BEATS.times, 3)).toBeCloseTo(120);
        const slowing = [0, 0.5, 1, 1.5, 2, 2.5, 3, 3.5, 4, 4.6, 5.2, 5.8, 6.4, 7, 7.6, 8.2, 8.8, 9.4, 10];
        expect(localTempoAt(slowing, 1)).toBeCloseTo(120);
        expect(localTempoAt(slowing, 9)).toBeCloseTo(100);
        expect(localTempoAt([1], 1)).toBeNull();
    });

    it('makes only tempo ranges the engine accepts', () => {
        const accepted = ({ minBpm, maxBpm }) =>
            minBpm >= LIMITS.tempoMin && maxBpm <= LIMITS.tempoMax && maxBpm >= minBpm * 1.25;
        expect(tempoRangeAround(60, LIMITS)).toEqual({ minBpm: 46, maxBpm: 78 });
        expect(widenTempoRange(90, 140, LIMITS)).toEqual({ minBpm: 90, maxBpm: 140 });
        for (let bpm = LIMITS.tempoMin; bpm <= LIMITS.tempoMax; bpm++) {
            expect(accepted(tempoRangeAround(bpm, LIMITS))).toBe(true);
            expect(accepted(widenTempoRange(bpm, bpm, LIMITS))).toBe(true);
        }
    });
});

describe('EngineEventRouter and the beats', () => {
    it('waits for a new file\'s beats, stores them, and clears them when it closes', async () => {
        const engine = new FakeEngine({ status: () => ({ ok: true, value: { state: 'empty', track: null } }) });
        const { store } = renderWithEngine(<EngineEventRouter />, { engine });
        await flush();
        expect(engine.sent('getBeats')).toEqual([]);

        act(() => engine.emit({ type: 'fileLoaded', value: { duration: 10 } }));
        await flush();
        expect(store.getState().beats.state).toBe('building');
        act(() => engine.emit({ type: 'beats', value: BEATS }));
        expect(store.getState().beats.state).toBe('ready');
        expect(store.getState().beats.bars.at(-1)).toBe(3);

        act(() => engine.emit({ type: 'fileLoaded', value: { duration: 10 } }));
        await flush();
        expect(store.getState().beats.times).toEqual([]);

        act(() => engine.emit({ type: 'fileClosed' }));
        expect(store.getState().beats.state).toBe('none');
    });

    it('asks for the beats on connect when a track is open', async () => {
        const engine = new FakeEngine({
            status: () => ({ ok: true, value: { state: 'paused', track: TRACK } }),
            getBeats: () => ({ ok: true, value: BEATS }),
        });
        const { store } = renderWithEngine(<EngineEventRouter />, { engine });
        await flush();
        expect(engine.sent('getBeats')).toHaveLength(1);
        expect(store.getState().beats.beatsPerBar).toBe(4);
    });
});

const renderReadouts = engine => {
    const view = renderWithEngine(
        <ConfigProvider theme={{ token: { motion: false } }}><BeatReadouts /></ConfigProvider>,
        { engine },
    );
    openTrack(view.store);
    return view;
};
const bar = () => screen.getByTestId('bar-beat').textContent;
const bpm = () => screen.getByTestId('local-tempo').textContent;
const meter = () => screen.getByRole('button', { name: /^Meter/ });

describe('BeatReadouts', () => {
    it('says it is waiting, then follows the playhead with bar.beat and the local tempo', () => {
        const { store } = renderReadouts();
        expect(bar()).toBe('–');
        act(() => store.dispatch(awaitBeats()));
        expect([bar(), bpm(), meter().disabled]).toEqual(['…', '…', true]);

        act(() => store.dispatch(setBeats(BEATS)));
        act(() => store.dispatch(setCurrentTime(3.6)));
        expect([bar(), bpm(), meter().textContent]).toEqual(['2.2', '120', 'Meter4/4']);
    });

    it('says why there are no beats when the engine could not find them', () => {
        const { store } = renderReadouts();
        act(() => store.dispatch(awaitBeats()));
        act(() => store.dispatch(setBeats(FAILED)));
        expect(bar()).toBe('–');
        expect(meter().disabled).toBe(true);
        expect(screen.getByTitle('Couldn\'t find the beats: no model')).toBeTruthy();
    });
});

describe('BeatHints', () => {
    const openHints = async engine => {
        const view = renderReadouts(engine);
        act(() => view.store.dispatch(setBeats(BEATS)));
        fireEvent.click(meter());
        await screen.findByRole('group', { name: 'Beats per bar' });
        return view;
    };
    const click = async name => {
        fireEvent.click(screen.getByRole('button', { name }));
        await flush();
    };

    it('sends a meter with the range already in force, and stores the answer', async () => {
        const answer = {
            ...BEATS, beatsPerBar: 3, beatNumbers: BEATS.beatNumbers.map((_, i) => i % 3 + 1), hints: { ...BEATS.hints, beatsPerBar: 3 },
        };
        const engine = new FakeEngine({ setBeatHints: () => ({ ok: true, value: answer }) });
        await openHints(engine);
        await click('3');
        expect(engine.sent('setBeatHints')[0].args).toEqual({ beatsPerBar: 3, minBpm: 55, maxBpm: 215 });
        expect(meter().textContent).toBe('Meter3/4');
        expect(screen.getByRole('button', { name: '3' }).getAttribute('aria-pressed')).toBe('true');
    });

    it('halves and doubles the tempo by range, and resets every hint', async () => {
        const engine = new FakeEngine({ setBeatHints: hints => ({ ok: true, value: { ...BEATS, hints } }) });
        await openHints(engine);
        await click('Half tempo');
        await click('Double tempo');
        await click('Reset');
        expect(engine.sent('setBeatHints').map(call => call.args)).toEqual([
            { beatsPerBar: 0, minBpm: 46, maxBpm: 78 },
            { beatsPerBar: 0, minBpm: 185, maxBpm: 300 },
            { beatsPerBar: 0, minBpm: LIMITS.tempoLowDefault, maxBpm: LIMITS.tempoHighDefault },
        ]);
    });

    it('keeps the beats and reports it when the engine refuses a hint', async () => {
        const engine = new FakeEngine({ setBeatHints: () => ({ ok: false, error: 'refused' }) });
        const { store } = await openHints(engine);
        await click('5');
        expect(store.getState().beats.beatsPerBar).toBe(4);
        expect(store.getState().app.statusMessage).toEqual({ type: 'error', message: 'refused' });
    });
});

describe('TimelineRuler in bars', () => {
    afterEach(() => vi.restoreAllMocks());

    // jsdom has no canvas, so a stand-in context records the labels.
    const labelsAt = pxPerSec => {
        const labels = [];
        const context = new Proxy({}, {
            get: (target, key) => key === 'fillText' ? text => labels.push(text) : target[key] ?? (() => {}),
        });
        vi.spyOn(HTMLCanvasElement.prototype, 'getContext').mockReturnValue(context);
        vi.spyOn(HTMLCanvasElement.prototype, 'clientWidth', 'get').mockReturnValue(1000);
        const { store, unmount } = renderWithEngine(
            <PaletteContext.Provider value={PALETTES.dark}>
                <TimelineRuler viewRef={{ current: { start: 0, end: 1000 / pxPerSec, pxPerSec } }} drawRef={{ current: null }} />
            </PaletteContext.Provider>,
        );
        const drawnBy = action => {
            labels.length = 0;
            act(() => store.dispatch(action));
            return [...labels];
        };
        const result = { waiting: drawnBy(setRulerUnit('bars')), bars: drawnBy(setBeats(BEATS)), time: drawnBy(setRulerUnit('time')) };
        unmount();
        return result;
    };

    it('numbers the downbeats once the beats are in, and shows time until then', () => {
        const { waiting, bars, time } = labelsAt(100);
        expect(waiting[0]).toBe('0:00');
        expect(bars).toEqual(['1', '2', '3']);
        expect(time).toEqual(waiting);
    });

    it('skips bar numbers that would crowd', () => {
        expect(labelsAt(20).bars).toEqual(['1', '3']);
    });
});
