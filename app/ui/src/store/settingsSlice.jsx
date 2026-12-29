import { createSlice } from '@reduxjs/toolkit';

const settingsSlice = createSlice({
    name: 'settings',
    initialState: {
        showDecibels: true,
        // 'system' follows the OS; 'dark' and 'light' force one.
        themeMode: 'system',
        repeat: false,
        follow: true,
        sidebarTab: 'analysis',
        openStages: [],
        // What the timeline ruler counts: 'time', or 'bars' once the track's beats are in.
        rulerUnit: 'time',
    },
    reducers: {
        setShowDecibels: (state, action) => {
            state.showDecibels = action.payload;
        },
        setThemeMode: (state, action) => {
            state.themeMode = action.payload;
        },
        toggleRepeat: state => {
            state.repeat = !state.repeat;
        },
        toggleFollow: state => {
            state.follow = !state.follow;
        },
        setSidebarTab: (state, action) => {
            state.sidebarTab = action.payload;
        },
        setRulerUnit: (state, action) => {
            state.rulerUnit = action.payload;
        },
        toggleStage: (state, action) => {
            const name = action.payload;
            state.openStages = state.openStages.includes(name)
                ? state.openStages.filter(open => open !== name)
                : [...state.openStages, name];
        },
    },
});

export const {
    setShowDecibels, setThemeMode, toggleRepeat, toggleFollow, setSidebarTab, setRulerUnit, toggleStage,
} = settingsSlice.actions;
export default settingsSlice.reducer;
