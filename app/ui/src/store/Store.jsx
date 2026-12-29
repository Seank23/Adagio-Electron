import { configureStore } from '@reduxjs/toolkit';
import appReducer from './appSlice';
import playbackReducer from './playbackSlice';
import analysisReducer from './analysisSlice';
import settingsReducer from './settingsSlice';
import pipelineReducer from './pipelineSlice';
import beatsReducer from './beatsSlice';

export const store = configureStore({
    reducer: {
        app: appReducer,
        playback: playbackReducer,
        analysis: analysisReducer,
        settings: settingsReducer,
        pipeline: pipelineReducer,
        beats: beatsReducer,
    },
});