import { useRef, useState } from 'react';
import Styled from '@emotion/styled';
import { Popover } from 'antd';
import { useSelector, useStore } from 'react-redux';
import Readout from './controls/Readout';
import Divider from './controls/Divider';
import BeatHints from './BeatHints';
import { useStoreListener } from '../hooks/useStoreListener';
import { selectBeats } from '../store/beatsSlice';
import { barBeatAt, formatMeter, localTempoAt } from '../utils/beats';

const selectCurrentTime = state => state.playback.currentTime;

// What a readout says with no beats to read.
const placeholder = state => state === 'building' ? '…' : '–';

// Bar.beat and the local tempo follow the playhead 30 times a second, so they are written through refs; this
// renders only when the beats' state or meter changes.
const BeatReadouts = () => {
    const store = useStore();
    const state = useSelector(s => s.beats.state);
    const beatsPerBar = useSelector(s => s.beats.beatsPerBar);
    const error = useSelector(s => s.beats.error);
    const [hintsOpen, setHintsOpen] = useState(false);
    const barRef = useRef(null);
    const tempoRef = useRef(null);

    const ready = state === 'ready';

    const paint = () => {
        const { beats, playback } = store.getState();
        const position = barBeatAt(beats, playback.currentTime);
        const tempo = localTempoAt(beats.times, playback.currentTime);
        if (barRef.current)
            barRef.current.textContent = position ? `${position.bar}.${position.beat}` : placeholder(beats.state);
        if (tempoRef.current)
            tempoRef.current.textContent = tempo ? String(Math.round(tempo)) : placeholder(beats.state);
    };
    useStoreListener(selectCurrentTime, paint);
    useStoreListener(selectBeats, paint);

    const title = state === 'building' ? 'Finding the beats…'
        : state === 'failed' ? `Couldn't find the beats: ${error}`
        : undefined;

    return (
        <Display title={title}>
            <Readout caption="Bar"><Live ref={barRef} width={5} data-testid="bar-beat" /></Readout>
            <Divider height={26} />
            <Readout caption="BPM" muted><Live ref={tempoRef} width={3} data-testid="local-tempo" /></Readout>
            <Divider height={26} />
            <Popover
                trigger="click"
                placement="bottom"
                open={hintsOpen && ready}
                onOpenChange={setHintsOpen}
                content={<BeatHints />}
            >
                <MeterButton
                    type="button"
                    disabled={!ready}
                    aria-label={`Meter ${formatMeter(beatsPerBar)}: correct the beats`}
                    title={ready ? 'Correct the meter or the tempo' : undefined}
                >
                    <Readout caption="Meter" muted><Live width={3}>{ready ? formatMeter(beatsPerBar) : placeholder(state)}</Live></Readout>
                </MeterButton>
            </Popover>
        </Display>
    );
};
export default BeatReadouts;

const Display = Styled.div`
    display: flex;
    align-items: center;
    flex-shrink: 0;
    gap: 10px;
    padding: 7px 8px 7px 12px;
    border: 1px solid var(--border-subtle);
    border-radius: 6px;
    background: var(--bg-inset);
`;

// As wide as the longest text it usually holds, so the bar beside it doesn't shift as the number grows.
const Live = Styled('span', { shouldForwardProp: prop => prop !== 'width' })`
    display: inline-block;
    min-width: ${({ width }) => width}ch;
`;

const MeterButton = Styled.button`
    display: flex;
    padding: 0 4px;
    border: none;
    border-radius: 4px;
    background: none;
    text-align: left;
    cursor: pointer;
    &:hover:not(:disabled) { background: var(--bg-surface); }
    &:disabled { cursor: default; }
    &:focus-visible { outline: 2px solid var(--accent-primary); outline-offset: 1px; }
`;
