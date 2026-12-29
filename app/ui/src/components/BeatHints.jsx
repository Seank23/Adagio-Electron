import Styled from '@emotion/styled';
import { Slider } from 'antd';
import { useDispatch, useSelector } from 'react-redux';
import Segmented from './controls/Segmented';
import Chip from './controls/Chip';
import Caption from './controls/Caption';
import { setBeats } from '../store/beatsSlice';
import { useEngineCommands } from '../hooks/useEngineCommands';
import { useReport } from '../hooks/useReport';
import { LIMITS } from '../utils/protocol';
import { tempoRangeAround, widenTempoRange } from '../utils/beats';

const METERS = [{ value: 0, label: 'Auto' }];
for (let beats = LIMITS.beatsPerBarMin; beats <= LIMITS.beatsPerBarMax; beats++)
    METERS.push({ value: beats, label: String(beats) });

const DEFAULT_HINTS = { beatsPerBar: 0, minBpm: LIMITS.tempoLowDefault, maxBpm: LIMITS.tempoHighDefault };

// The corrections the beat tracker takes for this track: how many beats a bar, and where to look for the tempo.
// The engine tracks again before it replies, and the reply is the new beats.
const BeatHints = () => {
    const dispatch = useDispatch();
    const commands = useEngineCommands();
    const report = useReport();
    const hints = useSelector(state => state.beats.hints);
    const tempo = useSelector(state => state.beats.tempo);

    // The engine takes a hint left out as its default, so every send carries them all.
    const send = async change => {
        const result = report(await commands.setBeatHints({ ...hints, ...change }));
        if (result.ok)
            dispatch(setBeats(result.value));
    };

    if (!hints)
        return null;

    const canHalve = tempo / 2 >= LIMITS.tempoMin;
    const canDouble = tempo > 0 && tempo * 2 <= LIMITS.tempoMax;

    return (
        <Body>
            <Caption>Beats per bar</Caption>
            <Segmented
                label="Beats per bar"
                options={METERS}
                value={hints.beatsPerBar}
                onChange={beatsPerBar => send({ beatsPerBar })}
                font="--font-mono"
            />
            <RangeLabel>
                <Caption>Tempo range</Caption>
                <Range>{hints.minBpm}–{hints.maxBpm} BPM</Range>
            </RangeLabel>
            <Slider
                key={`${hints.minBpm}-${hints.maxBpm}`}
                range
                ariaLabelForHandle={['Lowest tempo', 'Highest tempo']}
                min={LIMITS.tempoMin}
                max={LIMITS.tempoMax}
                defaultValue={[hints.minBpm, hints.maxBpm]}
                onChangeComplete={([low, high]) => send(widenTempoRange(low, high, LIMITS))}
            />
            <Row>
                <Chip type="button" disabled={!canHalve} onClick={() => send(tempoRangeAround(tempo / 2, LIMITS))}>Half tempo</Chip>
                <Chip type="button" disabled={!canDouble} onClick={() => send(tempoRangeAround(tempo * 2, LIMITS))}>Double tempo</Chip>
                <Chip type="button" onClick={() => send(DEFAULT_HINTS)}>Reset</Chip>
            </Row>
            <Note>For this track only, until it is closed.</Note>
        </Body>
    );
};
export default BeatHints;

const Body = Styled.div`
    display: flex;
    flex-direction: column;
    gap: 8px;
    width: 300px;
`;

const RangeLabel = Styled.div`
    display: flex;
    align-items: baseline;
    justify-content: space-between;
    margin-top: 4px;
`;

const Range = Styled.span`
    font: 400 10px/1 var(--font-mono);
    color: var(--text-secondary);
`;

const Row = Styled.div`
    display: flex;
    gap: 4px;
    & > button:disabled { opacity: .5; }
`;

const Note = Styled.p`
    margin: 0;
    font: 400 11px/1.4 var(--font-ui);
    color: var(--text-secondary);
`;
