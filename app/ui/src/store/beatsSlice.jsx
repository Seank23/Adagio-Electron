import { createSlice } from '@reduxjs/toolkit';

// The open track's beats, from the engine's beats event and the replies of getBeats and setBeatHints. The bars are
// numbered here, once, so the readouts and the ruler only look them up: bar 1 starts at the first downbeat, and the
// beats before it (a pickup) are bar 0.
const initialState = {
    // 'none' with no track, then 'building' until the engine has them, then 'ready' or 'failed'.
    state: 'none',
    error: null,
    beatsPerBar: 0,
    // The whole track's, in BPM; 0 with fewer than two beats.
    tempo: 0,
    times: [],
    // Each beat's place in its bar, from 1.
    beatNumbers: [],
    bars: [],
    // { beatsPerBar (0 for automatic), minBpm, maxBpm }
    hints: null,
};

const numberBars = beatNumbers => {
    let bar = 0;
    return beatNumbers.map(number => {
        if (number === 1)
            bar++;
        return bar;
    });
};

const beatsSlice = createSlice({
    name: 'beats',
    initialState,
    reducers: {
        setBeats: (_, action) => {
            const value = action.payload;
            if (!value)
                return initialState;
            const beatNumbers = value.beatNumbers ?? [];
            return {
                state: value.state ?? 'none',
                error: value.error ?? null,
                beatsPerBar: value.beatsPerBar ?? 0,
                tempo: value.tempo ?? 0,
                times: value.times ?? [],
                beatNumbers,
                bars: numberBars(beatNumbers),
                hints: value.hints ?? null,
            };
        },
        // A track has just opened. The engine sends nothing until its beats are found, or can't be.
        awaitBeats: () => ({ ...initialState, state: 'building' }),
        clearBeats: () => initialState,
    },
});

export const { setBeats, awaitBeats, clearBeats } = beatsSlice.actions;

export const selectBeats = state => state.beats;
export const selectBeatsReady = state => state.beats.state === 'ready' && state.beats.times.length > 0;

export default beatsSlice.reducer;
