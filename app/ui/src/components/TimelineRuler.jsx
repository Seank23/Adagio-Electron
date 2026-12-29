import { useEffect, useRef } from 'react';
import Styled from '@emotion/styled';
import { useStore } from 'react-redux';
import { usePalette } from '../hooks/usePalette';
import { useStoreListener } from '../hooks/useStoreListener';
import { fitToElement } from '../utils/canvas';
import { formatDuration } from '../utils/format';
import { FONTS } from '../theme/tokens';
import { beatIndexAt } from '../utils/beats';
import { selectBeats, selectBeatsReady } from '../store/beatsSlice';

const HEIGHT = 20;
const MIN_LABEL_GAP = 56;
const MIN_TICK_GAP = 4;
// [seconds between labels, ticks per label]
const STEPS = [
    [0.1, 10], [0.2, 4], [0.5, 5], [1, 10], [2, 4], [5, 5], [10, 10], [15, 3],
    [30, 6], [60, 6], [120, 4], [300, 5], [600, 10],
];

const selectCurrentTime = state => state.playback.currentTime;
const selectRulerUnit = state => state.settings.rulerUnit;

// 70 → '1:10'; 70.5 → '1:10.5', for the sub-second labels when zoomed in.
const formatRulerTime = seconds => {
    const tenths = Math.round(seconds * 10) % 10;
    return tenths === 0 ? formatDuration(seconds) : `${formatDuration(Math.floor(seconds))}.${tenths}`;
};

const LABEL_TOP = 8;
const MIDDLE_TOP = 13;
const TICK_TOP = 16;

const drawTime = (drawMark, start, end, pxPerSec) => {
    const [labelStep, ticksPerLabel] = STEPS.find(([step]) => step * pxPerSec >= MIN_LABEL_GAP) ?? STEPS[STEPS.length - 1];
    const showTicks = (labelStep / ticksPerLabel) * pxPerSec >= MIN_TICK_GAP;
    const tickStep = showTicks ? labelStep / ticksPerLabel : labelStep;
    const perLabel = showTicks ? ticksPerLabel : 1;

    for (let i = Math.floor(start / tickStep); i * tickStep <= end; i++) {
        const position = ((i % perLabel) + perLabel) % perLabel;
        if (position === 0)
            drawMark(i * tickStep, LABEL_TOP, formatRulerTime(i * tickStep));
        else
            drawMark(i * tickStep, perLabel % 2 === 0 && position === perLabel / 2 ? MIDDLE_TOP : TICK_TOP);
    }
};

// A line at each downbeat, numbered every 1, 2, 4, … bars, and a tick at the other beats when there is room. The marks
// follow the beats as found, so their spacing changes with the tempo.
const drawBars = (drawMark, start, end, pxPerSec, { times, beatNumbers, bars, beatsPerBar, tempo }) => {
    const beatPx = tempo > 0 ? 60 / tempo * pxPerSec : MIN_LABEL_GAP;
    const barPx = beatPx * Math.max(1, beatsPerBar);
    let labelEvery = 1;
    while (labelEvery * barPx < MIN_LABEL_GAP)
        labelEvery *= 2;

    // From the beat before the view, so a label that starts left of it still shows.
    for (let i = Math.max(0, beatIndexAt(times, start)); i < times.length && times[i] <= end; i++) {
        const downbeat = beatNumbers[i] === 1;
        if (downbeat && (bars[i] - 1) % labelEvery === 0)
            drawMark(times[i], LABEL_TOP, String(bars[i]));
        else if (downbeat ? barPx >= MIN_TICK_GAP : beatPx >= 2 * MIN_TICK_GAP)
            drawMark(times[i], downbeat ? MIDDLE_TOP : TICK_TOP);
    }
};

const TimelineRuler = ({ viewRef, drawRef }) => {
    const store = useStore();
    const palette = usePalette();
    const canvasRef = useRef(null);

    useEffect(() => {
        const canvas = canvasRef.current;
        if (!canvas)
            return;
        const context = canvas.getContext('2d');

        const draw = () => {
            const ratio = fitToElement(canvas);
            const width = canvas.clientWidth;
            context.setTransform(ratio, 0, 0, ratio, 0, 0);
            context.clearRect(0, 0, width, HEIGHT);
            const view = viewRef.current;
            if (!view || view.pxPerSec <= 0)
                return;

            const { start, pxPerSec } = view;
            const state = store.getState();
            context.font = `400 9px ${FONTS.mono}`;
            context.textBaseline = 'top';
            const drawMark = (seconds, top, label) => {
                const x = Math.round((seconds - start) * pxPerSec);
                context.fillStyle = palette.border.strong;
                context.fillRect(x, top, 1, HEIGHT - top);
                if (label !== undefined) {
                    context.fillStyle = palette.text.muted;
                    context.fillText(label, x + 3, 1);
                }
            };
            const end = start + width / pxPerSec;
            if (state.settings.rulerUnit === 'bars' && selectBeatsReady(state))
                drawBars(drawMark, start, end, pxPerSec, state.beats);
            else
                drawTime(drawMark, start, end, pxPerSec);

            // The playhead: a marker here, continued by the waveform's own cursor below.
            const playX = Math.round((state.playback.currentTime - start) * pxPerSec);
            if (playX >= 0 && playX <= width) {
                context.fillStyle = palette.text.primary;
                context.fillRect(playX, 4, 1, HEIGHT - 4);
                context.beginPath();
                context.moveTo(playX - 4.5, 4);
                context.lineTo(playX + 5.5, 4);
                context.lineTo(playX + 0.5, 11);
                context.closePath();
                context.fill();
            }
        };

        drawRef.current = draw;
        draw();
        const resizeObserver = new ResizeObserver(draw);
        resizeObserver.observe(canvas);
        return () => {
            resizeObserver.disconnect();
            drawRef.current = null;
        };
    }, [palette, store, viewRef, drawRef]);

    useStoreListener(selectCurrentTime, () => drawRef.current?.());
    useStoreListener(selectBeats, () => drawRef.current?.());
    useStoreListener(selectRulerUnit, () => drawRef.current?.());

    return <Canvas ref={canvasRef} role="img" aria-label="Time ruler" />;
};
export default TimelineRuler;

const Canvas = Styled.canvas`
    display: block;
    flex-shrink: 0;
    width: 100%;
    height: ${HEIGHT}px;
`;
