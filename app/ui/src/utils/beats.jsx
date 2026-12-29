// Looking things up in the beats the engine found (store/beatsSlice.jsx). Pure, so the readouts and the ruler share them.

// How many beat intervals the local tempo is the median of: two bars of 4/4, enough to ride over one misplaced beat.
const LOCAL_INTERVALS = 8;

// The engine refuses a tempo range whose top is less than a quarter above its bottom.
const MIN_RANGE_RATIO = 1.25;
// How far either side of a half or double tempo its hint looks.
const HINT_SPREAD = 1.3;

// The last beat at or before `seconds`, or -1 before the first.
export const beatIndexAt = (times, seconds) => {
    let low = 0;
    let high = times.length;
    while (low < high) {
        const middle = (low + high) >> 1;
        if (times[middle] <= seconds)
            low = middle + 1;
        else
            high = middle;
    }
    return low - 1;
};

// { bar, beat } at a time, or null with no beats. Before the first beat it is the first beat's.
export const barBeatAt = ({ times, bars, beatNumbers }, seconds) => {
    if (times.length === 0)
        return null;
    const index = Math.max(0, beatIndexAt(times, seconds));
    return { bar: bars[index], beat: beatNumbers[index] };
};

const median = values => {
    const sorted = [...values].sort((a, b) => a - b);
    const middle = sorted.length >> 1;
    return sorted.length % 2 ? sorted[middle] : (sorted[middle - 1] + sorted[middle]) / 2;
};

// The tempo around a time, in BPM, or null with fewer than two beats.
export const localTempoAt = (times, seconds) => {
    if (times.length < 2)
        return null;
    const index = Math.max(0, beatIndexAt(times, seconds));
    const first = Math.max(0, Math.min(index - LOCAL_INTERVALS / 2, times.length - 1 - LOCAL_INTERVALS));
    const last = Math.min(times.length - 1, first + LOCAL_INTERVALS);
    const intervals = [];
    for (let i = first; i < last; i++)
        intervals.push(times[i + 1] - times[i]);
    return 60 / median(intervals);
};

// A dragged range, widened where it is too narrow for the engine: the top moves up, then the bottom down.
export const widenTempoRange = (low, high, { tempoMax }) => {
    const maxBpm = Math.min(tempoMax, Math.max(high, Math.ceil(low * MIN_RANGE_RATIO)));
    return { minBpm: Math.min(low, Math.floor(maxBpm / MIN_RANGE_RATIO)), maxBpm };
};

// The range for a half or double tempo hint, around the tempo wanted and inside the engine's limits.
export const tempoRangeAround = (bpm, limits) => widenTempoRange(
    Math.max(limits.tempoMin, Math.round(bpm / HINT_SPREAD)),
    Math.min(limits.tempoMax, Math.round(bpm * HINT_SPREAD)),
    limits,
);

// The tracker counts beats, not note values, so 6/8 comes out as 2 (or 6) beats a bar.
export const formatMeter = beatsPerBar => beatsPerBar > 0 ? `${beatsPerBar}/4` : '–';
