// The overhaul guide's §7 validation, automated where the outcome is visible in the DOM
// or a canvas. What stays manual is listed in e2e/README.md.
const { test, expect } = require('@playwright/test');
const fs = require('fs');
const path = require('path');
const {
    DRUM_BPM, HOP_MS, button, close, engineIndicator, inkOf, launch, makeFixtures, makeUserData, openFile, pitchClassRows, readout,
    removeUserData, resize, snapshot, startEngine, stepFrames, tap,
} = require('./harness');

let fixtures;
test.beforeAll(() => {
    fixtures = makeFixtures();
});
test.afterAll(() => {
    fs.rmSync(fixtures.dir, { recursive: true, force: true });
    removeUserData();
});

let session;
test.afterEach(async () => {
    await close(session?.app);
    session = null;
});

const position = page => readout(page, 'Position');
// The sidebar's key name: '—' until a key is detected. The tuning error reads '—' too, so a bare dash is ambiguous.
const sidebarKey = page => page.getByRole('tabpanel').locator('section').first().locator('span').nth(1);

test('cold start without the engine: Connecting, then Disconnected, then connected with no reload', async () => {
    session = await launch({ engine: false });
    const { page } = session;
    await expect(engineIndicator(page)).toHaveText(/Connecting|Disconnected/);
    await expect(engineIndicator(page)).toHaveText('Disconnected');

    const engine = startEngine();
    try {
        await engine.ready;
        await expect(engineIndicator(page)).toHaveText('Engine connected', { timeout: 20000 });
        await expect(page.getByText('Ready. Open or drop a file to begin')).toBeVisible();
    } finally {
        await close(session.app);
        session = null;
        await engine.stop();
    }
});

test('open, play, pause, stop and skip back change only once the engine answers', async () => {
    session = await launch();
    const { app, page } = session;
    await expect(engineIndicator(page)).toHaveText('Engine connected');
    await openFile(app, page, fixtures.chord);
    await expect(page.getByText('WAV · 48 kHz · mono · 0:40')).toBeVisible();
    await expect(readout(page, 'Length')).toHaveText('00:40.000');

    await button(page, 'Play').click();
    await expect(button(page, 'Pause')).toBeVisible();
    await expect(position(page)).not.toHaveText('00:00.000');

    await button(page, 'Pause').click();
    await expect(button(page, 'Play')).toBeVisible();
    // A last position update can land just after the transport event; let it settle, then
    // it must stay put.
    let paused = '';
    await expect.poll(async () => {
        const before = await position(page).textContent();
        await page.waitForTimeout(150);
        paused = await position(page).textContent();
        return before === paused;
    }).toBe(true);
    await page.waitForTimeout(500);
    await expect(position(page)).toHaveText(paused);

    await button(page, 'Back to start').click();
    await expect(position(page)).toHaveText('00:00.000');

    await button(page, 'Play').click();
    await expect(position(page)).not.toHaveText('00:00.000');
    await button(page, 'Stop').click();
    await expect(position(page)).toHaveText('00:00.000');
    await expect(button(page, 'Play')).toBeVisible();
    // Stop leaves the transport at Ready, where Step is allowed.
    await expect(button(page, 'Step one analysis frame (.)')).toBeEnabled();
});

test('a reload mid-play brings back the track, the Pause icon, speed and volume', async () => {
    session = await launch();
    const { app, page } = session;
    await openFile(app, page, fixtures.chord);
    await button(page, '75').click();
    await expect(button(page, '75')).toHaveAttribute('aria-pressed', 'true');
    const volume = page.getByRole('slider', { name: 'Volume' });
    await volume.focus();
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('ArrowRight');
    await expect(volume).toHaveAttribute('aria-valuenow', '22');
    await button(page, 'Play').click();
    await expect(button(page, 'Pause')).toBeVisible();

    await page.reload();
    await expect(page.getByText(path.basename(fixtures.chord), { exact: true })).toBeVisible();
    await expect(page.getByText('WAV · 48 kHz · mono · 0:40')).toBeVisible();
    await expect(button(page, 'Pause')).toBeVisible();
    await expect(button(page, '75')).toHaveAttribute('aria-pressed', 'true');
    await expect(page.getByRole('slider', { name: 'Volume' })).toHaveAttribute('aria-valuenow', '22');
    // The waveform was sent with the load; the reload has to ask for it again.
    await expect.poll(() => inkOf(page, 'Track overview')).toBeGreaterThan(0.01);
});

test('the engine starts quiet: 20% volume on a fresh launch', async () => {
    session = await launch();
    const { page } = session;
    await expect(engineIndicator(page)).toHaveText('Engine connected');
    await expect(page.getByRole('slider', { name: 'Volume' })).toHaveAttribute('aria-valuenow', '20');
});

test('the window has no menu bar, and in dev Ctrl+R still reloads the page', async () => {
    session = await launch();
    const { app, page } = session;
    expect(await app.evaluate(({ Menu }) => Menu.getApplicationMenu())).toBeNull();
    // The window's content is all of its inside: no bar takes rows above the page.
    const [contentHeight, innerHeight] = await Promise.all([
        app.evaluate(({ BrowserWindow }) => BrowserWindow.getAllWindows()[0].getContentSize()[1]),
        page.evaluate(() => window.innerHeight),
    ]);
    expect(Math.abs(contentHeight - innerHeight)).toBeLessThanOrEqual(1);

    // Playwright's keys never reach main's before-input-event, so the press goes through Electron,
    // which delivers input only to a focused window.
    await expect(engineIndicator(page)).toHaveText('Engine connected');
    await page.evaluate(() => { window.beforeReload = true; });
    const reloaded = page.waitForEvent('load');
    await app.evaluate(({ BrowserWindow }) => {
        const window = BrowserWindow.getAllWindows()[0];
        window.focus();
        window.webContents.sendInputEvent({ type: 'keyDown', keyCode: 'R', modifiers: ['control'] });
        window.webContents.sendInputEvent({ type: 'keyUp', keyCode: 'R', modifiers: ['control'] });
    });
    await reloaded;
    expect(await page.evaluate(() => window.beforeReload)).toBeUndefined();
    await expect(engineIndicator(page)).toHaveText('Engine connected');
});

test('speed presets follow the engine, and the slider stops at 20%', async () => {
    session = await launch();
    const { app, page } = session;
    await openFile(app, page, fixtures.chord);
    await button(page, '50').click();
    await expect(page.getByText('50%', { exact: true })).toBeVisible();
    await expect(button(page, '50')).toHaveAttribute('aria-pressed', 'true');

    const speed = page.getByRole('slider', { name: 'Speed' });
    await speed.focus();
    await page.keyboard.press('Home');
    await expect(speed).toHaveAttribute('aria-valuenow', '20');
    await page.keyboard.press('ArrowLeft');
    await expect(speed).toHaveAttribute('aria-valuenow', '20');
    for (const preset of ['50', '75', '100'])
        await expect(button(page, preset)).toHaveAttribute('aria-pressed', 'false');
});

test('repeat restarts the track at its end; without it the transport returns to Ready', async () => {
    session = await launch();
    const { app, page } = session;
    await openFile(app, page, fixtures.short);

    // Pause first: right after the click the label is still Play, since nothing is optimistic.
    await button(page, 'Play').click();
    await expect(button(page, 'Pause')).toBeVisible();
    await expect(button(page, 'Play')).toBeVisible({ timeout: 5000 });
    await expect(position(page)).toHaveText('00:00.000');

    await tap(page, 'Repeat');
    await expect(button(page, 'Repeat')).toHaveAttribute('aria-pressed', 'true');
    await tap(page, 'Play');
    // Past the end of a 1.5 s track and still playing: it went round again.
    await page.waitForTimeout(2500);
    await expect(button(page, 'Pause')).toBeVisible();
    await tap(page, 'Repeat');
    await expect(button(page, 'Repeat')).toHaveAttribute('aria-pressed', 'false');
    await expect(button(page, 'Play')).toBeVisible({ timeout: 5000 });
    await expect(position(page)).toHaveText('00:00.000');
});

// The transport's readout of a time in ms: 2016 → '00:02.016'.
const clock = ms => `00:${String(Math.floor(ms / 1000)).padStart(2, '0')}.${String(Math.round(ms % 1000)).padStart(3, '0')}`;

test('step: each step is one hop, and 125 build the key up; reset empties the sidebar', async () => {
    session = await launch();
    const { app, page } = session;
    await openFile(app, page, fixtures.chord);
    await expect(sidebarKey(page)).toHaveText('—');

    await page.locator('body').click({ position: { x: 5, y: 300 } });
    for (let i = 0; i < 125; i++) {
        const expected = clock((i + 1) * HOP_MS);
        // The step gate sends at most one step every 33 ms and drops a press sooner than that.
        await page.waitForTimeout(35);
        await page.keyboard.press('.');
        await expect(position(page)).toHaveText(expected);
    }
    await expect(position(page)).toHaveText(clock(125 * HOP_MS));
    await expect(page.getByText('—', { exact: true })).toHaveCount(0);
    await expect(button(page, 'Play')).toBeVisible();

    await button(page, 'Reset analysis: clears the spectrum, key and chords').click();
    await expect(sidebarKey(page)).toHaveText('—');
    await expect.poll(() => inkOf(page, 'Spectrum')).toBeGreaterThan(0);

    await page.waitForTimeout(35);
    await page.keyboard.press('.');
    await expect(position(page)).toHaveText(clock(126 * HOP_MS));

    // While playing at 75%, a reset empties the sidebar and it fills again.
    await button(page, '75').click();
    await button(page, 'Play').click();
    await expect(page.getByText('—', { exact: true })).toHaveCount(0);
    await expect(button(page, 'Step one analysis frame (.)')).toBeDisabled();
    await button(page, 'Reset analysis: clears the spectrum, key and chords').click();
    await expect(page.getByText('—', { exact: true })).toHaveCount(0, { timeout: 5000 });
});

test('a seek keeps the analysis', async () => {
    session = await launch();
    const { app, page } = session;
    await openFile(app, page, fixtures.chord);
    await button(page, 'Play').click();
    await expect(page.getByText('—', { exact: true })).toHaveCount(0);
    const keyName = await page.getByRole('tabpanel').locator('section').first().locator('span').nth(1).textContent();
    await page.getByRole('group', { name: 'Waveform' }).click({ position: { x: 600, y: 10 } });
    await expect(page.getByText(keyName, { exact: true })).toBeVisible();
    await expect(page.getByText('—', { exact: true })).toHaveCount(0);
});

test('opening another track starts its analysis afresh: spectrum, key, chords, tuning error and A4', async () => {
    session = await launch();
    const { app, page } = session;
    const tuning = page.getByRole('slider', { name: 'A440 reference' });
    const tuningError = page.getByTitle(/^Tuning error/);
    const chordRows = page.getByRole('tabpanel').locator('section').nth(1).locator(':scope > div');

    await openFile(app, page, fixtures.chord);
    await expect.poll(() => inkOf(page, 'Spectrum')).toBeGreaterThan(0);
    const gridOnly = await inkOf(page, 'Spectrum');

    await page.locator('body').click({ position: { x: 5, y: 300 } });
    await stepFrames(page, 60);
    await expect(sidebarKey(page)).not.toHaveText('—');
    await expect(tuningError).not.toHaveText('—');
    await expect(chordRows.first()).toBeVisible();
    await expect.poll(() => inkOf(page, 'Spectrum')).toBeGreaterThan(gridOnly);
    await tuning.focus();
    await page.keyboard.press('ArrowUp');
    await expect(tuning).toHaveAttribute('aria-valuenow', '440.5');

    await openFile(app, page, fixtures.sharp);
    await expect(tuning).toHaveAttribute('aria-valuenow', '440');
    await expect(sidebarKey(page)).toHaveText('—');
    await expect(tuningError).toHaveText('—');
    await expect(chordRows).toHaveCount(0);
    await expect(page.getByText('Chord', { exact: true })).toHaveCount(1);
    await expect.poll(() => inkOf(page, 'Spectrum')).toBe(gridOnly);
});

test('timeline: the overview zooms and pans, the waveform seeks on a click and ignores a drag', async () => {
    session = await launch();
    const { app, page } = session;
    await openFile(app, page, fixtures.chord);
    const range = page.getByText(/^\d+:\d\d – \d+:\d\d$/);
    await expect(range).toHaveText('0:00 – 0:40');

    const overview = page.getByRole('img', { name: 'Track overview' });
    const box = await overview.boundingBox();
    const cx = box.x + box.width / 2;
    const cy = box.y + box.height / 2;

    // Down zooms in, around the pressed time.
    await page.mouse.move(cx, cy);
    await page.mouse.down();
    await page.mouse.move(cx, cy + 300, { steps: 10 });
    await page.mouse.up();
    await expect(range).not.toHaveText('0:00 – 0:40');
    const zoomed = await range.textContent();

    // Sideways pans.
    await page.mouse.move(cx, cy);
    await page.mouse.down();
    await page.mouse.move(cx + 150, cy, { steps: 10 });
    await page.mouse.up();
    await expect(range).not.toHaveText(zoomed);

    // Up zooms back out to the whole track.
    await page.mouse.move(cx, cy);
    await page.mouse.down();
    await page.mouse.move(cx, cy - 2000, { steps: 20 });
    await page.mouse.up();
    await expect(range).toHaveText('0:00 – 0:40');

    const waveform = page.getByRole('group', { name: 'Waveform' });
    const wave = await waveform.boundingBox();
    const ruler = await page.getByRole('img', { name: 'Time ruler' }).boundingBox();
    expect(ruler.y + ruler.height).toBeLessThanOrEqual(wave.y + 0.5);

    await page.mouse.move(wave.x + wave.width * 0.25, wave.y + wave.height / 2);
    await page.mouse.down();
    await page.mouse.move(wave.x + wave.width * 0.6, wave.y + wave.height / 2, { steps: 10 });
    await page.mouse.up();
    await page.waitForTimeout(300);
    await expect(position(page)).toHaveText('00:00.000');

    await waveform.click({ position: { x: wave.width / 2, y: wave.height / 2 } });
    await expect(position(page)).toHaveText(/^00:(19|20|21)\.\d{3}$/);
});

test('the piano and the spectrum grid draw as soon as a track is open, before any analysis', async () => {
    session = await launch();
    const { app, page } = session;
    await openFile(app, page, fixtures.chord);
    await expect(sidebarKey(page)).toHaveText('—');
    await expect.poll(() => inkOf(page, 'Piano heatmap')).toBeGreaterThan(0.9);
    await expect.poll(() => inkOf(page, 'Spectrum')).toBeGreaterThan(0);
    await expect(page.getByText('50 Hz – 4 kHz')).toBeVisible();
});

test('the spectrum opens in dB, and switching to linear redraws it and leaves the keyboard as it was', async () => {
    session = await launch();
    const { app, page } = session;
    await openFile(app, page, fixtures.chord);
    await expect(button(page, 'dB')).toHaveAttribute('aria-pressed', 'true');
    await stepFrames(page, 60);
    await expect(page.getByText('—', { exact: true })).toHaveCount(0);
    await page.waitForTimeout(200);

    const keyboard = await snapshot(page, 'Piano heatmap');
    const spectrum = await snapshot(page, 'Spectrum');
    await button(page, 'Linear').click();
    await expect(button(page, 'Linear')).toHaveAttribute('aria-pressed', 'true');
    await expect.poll(() => snapshot(page, 'Spectrum')).not.toBe(spectrum);
    expect(await snapshot(page, 'Piano heatmap')).toBe(keyboard);
});

test('sidebar: the chord badge matches the top chord, the tonic is marked, and the top bar fills 90%', async () => {
    session = await launch();
    const { app, page } = session;
    await openFile(app, page, fixtures.chord);
    await button(page, 'Play').click();
    await expect(page.getByText('—', { exact: true })).toHaveCount(0);
    await button(page, 'Pause').click();
    await page.waitForTimeout(200);

    const panel = page.getByRole('tabpanel');
    const keyName = await panel.locator('section').first().locator('span').nth(1).textContent();
    const rows = await pitchClassRows(page);
    const tonics = Object.entries(rows).filter(([, row]) => row.colour === 'var(--accent-secondary-text)');
    expect(tonics).toHaveLength(1);
    expect(keyName.split(' ')[0]).toBe(tonics[0][0]);
    const widths = Object.values(rows).map(row => parseFloat(row.width) || 0);
    expect(Math.max(...widths)).toBeCloseTo(90);

    const chordSection = panel.locator('section').nth(1);
    const topChord = await chordSection.locator(':scope > div').first().locator('span').first().textContent();
    await expect(page.getByText('Chord', { exact: true }).first().locator('xpath=following-sibling::*[1]')).toHaveText(topChord);

    // The arrows reach the Settings tab, which shows the pipeline in force.
    await page.getByRole('tab', { name: 'Analysis' }).focus();
    await page.keyboard.press('ArrowRight');
    await expect(page.getByRole('tab', { name: 'Settings' })).toBeFocused();
    await expect(page.getByRole('combobox', { name: 'Analysis pipeline' })).toBeVisible();
});

test('tuning: a tone at 452.9 Hz is dropped at 440 and named A, in tune, at 452.9; the value is clamped and kept', async () => {
    session = await launch();
    const { app, page } = session;
    await openFile(app, page, fixtures.sharp);
    const tuning = page.getByRole('slider', { name: 'A440 reference' });
    const tuningError = page.getByTitle(/^Tuning error/);
    await expect(tuning).toHaveAttribute('aria-valuenow', '440');

    // The tone is alone in digital silence. The constant-Q pipelines gate each peak against its local floor, with no
    // level gate, so there they name the transform's leakage as notes too: the test runs on hps. Every built-in accepts a
    // note up to 50 cents off, so every pitch is near enough to one: narrow it to 25 first.
    await page.getByRole('tab', { name: 'Settings' }).click();
    await shownPipeline(page).click();
    await page.getByText('Harmonic Product Spectrum', { exact: true }).click();
    await expect(shownPipeline(page)).toHaveText('Harmonic Product Spectrum');
    await stageHeader(page, 'Note Detector').click();
    const threshold = page.getByRole('region', { name: 'Note Detector' }).getByRole('spinbutton', { name: 'Error Threshold' });
    await threshold.fill('25');
    await threshold.press('Enter');
    await expect(threshold).toHaveValue('25.0');
    await page.getByRole('tab', { name: 'Analysis' }).click();

    // About 50 cents sharp of A4 at 440 is past the error threshold: no key, and no error to show.
    await stepFrames(page, 20);
    await page.waitForTimeout(200);
    await expect(sidebarKey(page)).toHaveText('—');
    await expect(tuningError).toHaveText('—');

    // 440 → 452.9: 25 steps of 0.5 and 4 of 0.1.
    await tuning.focus();
    for (let i = 0; i < 25; i++)
        await page.keyboard.press('ArrowUp');
    for (let i = 0; i < 4; i++)
        await page.keyboard.press('Shift+ArrowUp');
    await expect(tuning).toHaveAttribute('aria-valuenow', '452.9');

    await page.locator('body').click({ position: { x: 5, y: 300 } });
    await stepFrames(page, 20);
    await expect.poll(async () => (await pitchClassRows(page)).A.width).toBe('90%');
    await expect(tuningError).toHaveAttribute('data-band', 'in');
    await expect(tuningError).toHaveText(/^[+−]?\d\.\d¢$/);

    // Clamped at the top of the range, and back to 440 on a double-click.
    await tuning.focus();
    for (let i = 0; i < 30; i++)
        await page.keyboard.press('ArrowUp');
    await expect(tuning).toHaveAttribute('aria-valuenow', '466');
    await expect(button(page, 'Raise the A4 reference')).toBeDisabled();
    await tuning.dblclick();
    await expect(tuning).toHaveAttribute('aria-valuenow', '440');

    await tuning.focus();
    await page.keyboard.press('ArrowDown');
    await expect(tuning).toHaveAttribute('aria-valuenow', '439.5');
    await page.reload();
    await expect(page.getByRole('slider', { name: 'A440 reference' })).toHaveAttribute('aria-valuenow', '439.5');
});

test('empty state: Close brings the drop card back, and an unsupported drop is refused', async () => {
    session = await launch();
    const { app, page } = session;
    await openFile(app, page, fixtures.chord);
    await button(page, 'Close file').click();
    await expect(page.getByText('Drop an audio file to analyse')).toBeVisible();
    await expect(page.getByText('No file open')).toBeVisible();

    await page.evaluate(() => {
        const transfer = new DataTransfer();
        transfer.items.add(new File(['x'], 'notes.txt', { type: 'text/plain' }));
        window.dispatchEvent(new DragEvent('drop', { dataTransfer: transfer, bubbles: true, cancelable: true }));
    });
    await expect(page.getByText('Adagio opens WAV, MP3 and FLAC files.')).toBeVisible();
    await expect(page).toHaveURL('http://localhost:5173/');
});

test('window size: nothing scrolls or overlaps at 1100×700, and a taller window grows every panel', async () => {
    session = await launch({ size: [1100, 700] });
    const { app, page } = session;
    await openFile(app, page, fixtures.chord);

    const overflow = await page.evaluate(() => [
        document.documentElement.scrollWidth - innerWidth,
        document.documentElement.scrollHeight - innerHeight,
    ]);
    expect(overflow).toEqual([0, 0]);

    // The play controls stay centred on the window, whatever the file name's length.
    const play = await button(page, 'Play').boundingBox();
    expect(Math.abs(play.x + play.width / 2 - 550)).toBeLessThan(40);
    const name = await page.getByText(path.basename(fixtures.chord), { exact: true }).boundingBox();
    const back = await button(page, 'Back to start').boundingBox();
    expect(name.x + name.width).toBeLessThanOrEqual(back.x);

    // The spectrum header and the sidebar's tabs end on one line.
    const bottomOf = async locator => {
        const box = await locator.boundingBox();
        return box.y + box.height;
    };
    const spectrumHeader = page.getByRole('group', { name: 'Magnitude scale' }).locator('xpath=..');
    expect(await bottomOf(page.getByRole('tablist', { name: 'Sidebar' }))).toBe(await bottomOf(spectrumHeader));

    const timeline = page.getByText('Timeline', { exact: true }).locator('xpath=ancestor::*[3]');
    const heights = async () => ({
        timeline: (await timeline.boundingBox()).height,
        spectrum: (await page.getByRole('img', { name: 'Spectrum' }).boundingBox()).height,
        keyboard: (await page.getByRole('img', { name: 'Piano heatmap' }).boundingBox()).height,
    });
    const small = await heights();
    expect(small.timeline).toBeGreaterThanOrEqual(120);

    await resize(app, page, [1100, 1000]);
    await expect.poll(async () => {
        const tall = await heights();
        return tall.timeline > small.timeline && tall.spectrum > small.spectrum && tall.keyboard > small.keyboard;
    }).toBe(true);
});

const preferencesDialog = page => page.getByRole('dialog', { name: 'Preferences' });
const smoothing = page => preferencesDialog(page).getByRole('spinbutton', { name: 'Spectrum smoothing' });
const preferenceChip = (page, group, name) =>
    preferencesDialog(page).getByRole('group', { name: group }).getByRole('button', { name, exact: true });
const focusInDialog = page => page.evaluate(() => document.activeElement?.closest('[role="dialog"]') !== null);

test('preferences: Ctrl+, and the cog open them on any screen, Esc returns to the cog, the repo link opens the browser', async () => {
    session = await launch();
    const { app, page } = session;
    await expect(engineIndicator(page)).toHaveText('Engine connected');
    const dialog = preferencesDialog(page);
    const cog = button(page, 'Preferences (Ctrl+,)');

    // The empty screen.
    await page.locator('body').click({ position: { x: 5, y: 300 } });
    await page.keyboard.press('Control+,');
    await expect(dialog).toBeVisible();
    await expect.poll(() => focusInDialog(page)).toBe(true);
    await page.keyboard.press('Escape');
    await expect(dialog).toBeHidden();

    // While playing: the modal owns the keyboard, so Space doesn't pause behind it.
    await openFile(app, page, fixtures.chord);
    await button(page, 'Play').click();
    await expect(button(page, 'Pause')).toBeVisible();
    await cog.click();
    await expect(dialog).toBeVisible();
    await expect.poll(() => focusInDialog(page)).toBe(true);
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('Space');
    await page.waitForTimeout(300);
    await expect(button(page, 'Pause')).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(dialog).toBeHidden();
    await expect(cog).toBeFocused();

    // Main hands github.com to the default browser and opens no window of its own.
    await app.evaluate(({ shell }) => {
        globalThis.openedExternally = [];
        shell.openExternal = async url => {
            globalThis.openedExternally.push(url);
        };
    });
    await cog.click();
    // About reads the version from app/package.json at build time, so the test reads it from there too.
    const version = require('../package.json').version.replace(/\./g, '\\.');
    await expect(dialog.getByText(new RegExp(`^Version ${version} · Updated \\d{1,2} \\w+ \\d{4}$`))).toBeVisible();
    await dialog.getByRole('link', { name: /github\.com\/Seank23\/Adagio-Electron/ }).click();
    await expect.poll(() => app.evaluate(() => globalThis.openedExternally)).toEqual(['https://github.com/Seank23/Adagio-Electron']);
    expect(app.windows()).toHaveLength(1);
    await expect(page).toHaveURL('http://localhost:5173/');
});

test('preferences survive a restart: Light, 16 kHz, frame 4096, hop 256 and smoothing 6 reach the window and the engine', async () => {
    session = await launch();
    let { app, page } = session;
    const { userData } = session;
    await expect(engineIndicator(page)).toHaveText('Engine connected');
    await button(page, 'Preferences (Ctrl+,)').click();

    await preferenceChip(page, 'Theme', 'Light').click();
    await expect(page.locator('html')).toHaveAttribute('data-theme', 'light');
    await expect.poll(() => app.evaluate(({ nativeTheme }) => nativeTheme.themeSource)).toBe('light');
    // Each a change from the defaults (8 kHz, 8192, 128).
    for (const [group, name] of [['Sample rate', '16 kHz'], ['Frame size', '4096'], ['Hop size', '256']]) {
        await preferenceChip(page, group, name).click();
        await expect(preferenceChip(page, group, name)).toHaveAttribute('aria-pressed', 'true');
    }
    // Two steps up from the default of 4, each answered before the next.
    for (const count of ['5', '6']) {
        await preferencesDialog(page).getByRole('button', { name: 'Increase Spectrum smoothing' }).click();
        await expect(smoothing(page)).toHaveAttribute('aria-valuenow', count);
    }
    await expect(preferencesDialog(page).getByText('16 ms · 62.5 frames/s')).toBeVisible();
    await expect(preferencesDialog(page).getByText('last 96 ms')).toBeVisible();
    await expect(preferencesDialog(page).getByText('up to 8 kHz')).toBeVisible();
    await close(app);

    session = await launch({ userData });
    ({ app, page } = session);
    // Main set the theme before the window existed, so the page starts light.
    expect(await page.evaluate(() => matchMedia('(prefers-color-scheme: light)').matches)).toBe(true);
    await expect(page.locator('html')).toHaveAttribute('data-theme', 'light');
    await expect(engineIndicator(page)).toHaveText('Engine connected');

    await button(page, 'Preferences (Ctrl+,)').click();
    for (const [group, name] of [['Theme', 'Light'], ['Sample rate', '16 kHz'], ['Frame size', '4096'], ['Hop size', '256']])
        await expect(preferenceChip(page, group, name)).toHaveAttribute('aria-pressed', 'true');
    await expect(smoothing(page)).toHaveAttribute('aria-valuenow', '6');
    // antd moves focus in, and so starts listening for Esc, once its zoom has ended.
    await expect.poll(() => focusInDialog(page)).toBe(true);
    await page.keyboard.press('Escape');
    await expect(preferencesDialog(page)).toBeHidden();

    // 16000 / 256 is 62.5 frames a second.
    await openFile(app, page, fixtures.chord);
    await button(page, 'Play').click();
    await expect(page.getByText(/^Analysis (5[5-9]|6\d) frames\/s · 16 kHz · 4096 pt$/)).toBeVisible({ timeout: 5000 });
    await expect(page.getByText('50 Hz – 8 kHz')).toBeVisible();
    await expect(page.getByText('6-frame smoothing')).toBeVisible();
});

test('preferences reach an engine started by hand, as in dev, and one restarted under the running app', async () => {
    const userData = makeUserData();
    fs.writeFileSync(path.join(userData, 'preferences.json'), JSON.stringify({
        theme: 'system',
        engine: { sampleRate: 16000, frameLength: 4096, hopSize: 256, frameSmoothing: 6 },
    }));
    const analysisReadout = page => page.getByText(/^Analysis (5[5-9]|6\d) frames\/s · 16 kHz · 4096 pt$/);

    let engine = startEngine();
    try {
        await engine.ready;
        session = await launch({ engine: false, userData });
        const { app, page } = session;
        await expect(engineIndicator(page)).toHaveText('Engine connected');

        // The store starts empty, so these are the engine's answers: defaults, then the restored values.
        await button(page, 'Preferences (Ctrl+,)').click();
        for (const [group, name] of [['Sample rate', '16 kHz'], ['Frame size', '4096'], ['Hop size', '256']])
            await expect(preferenceChip(page, group, name)).toHaveAttribute('aria-pressed', 'true');
        await expect(smoothing(page)).toHaveAttribute('aria-valuenow', '6');
        await expect.poll(() => focusInDialog(page)).toBe(true);
        await page.keyboard.press('Escape');
        await expect(preferencesDialog(page)).toBeHidden();

        await openFile(app, page, fixtures.chord);
        await button(page, 'Play').click();
        await expect(analysisReadout(page)).toBeVisible({ timeout: 5000 });

        // A new engine starts on its defaults. The drop card returns once the app has its
        // status, and the restore goes out right behind it, ahead of the next load.
        await engine.stop();
        engine = startEngine();
        await engine.ready;
        await expect(page.getByText('Drop an audio file to analyse')).toBeVisible({ timeout: 20000 });
        await openFile(app, page, fixtures.chord);
        await button(page, 'Play').click();
        await expect(analysisReadout(page)).toBeVisible({ timeout: 5000 });
        await expect(page.getByText(/Couldn't restore/)).toHaveCount(0);
    } finally {
        await close(session?.app);
        session = null;
        await engine.stop();
    }
});

// Stage 11: the Settings tab. The engine owns pipelines.json in userData; main only tells it where.
const settingsTab = page => page.getByRole('tab', { name: 'Settings' });
const stageHeader = (page, name) => page.getByRole('button', { name, exact: true });
const keyWindow = page => page.getByRole('region', { name: 'Key Detector' }).getByRole('spinbutton', { name: 'Rolling Window' });
// What the closed pipeline select shows.
const shownPipeline = page => page.locator('.ant-select').filter({ has: page.getByRole('combobox', { name: 'Analysis pipeline' }) })
    .locator('[title]').first();
const readPipelines = userData => {
    try {
        return JSON.parse(fs.readFileSync(path.join(userData, 'pipelines.json'), 'utf8'));
    } catch {
        return null;
    }
};
const storedSettings = (file, pipeline, stage) =>
    file?.pipelines.find(entry => entry.id === pipeline)?.stages.find(entry => entry.stage === stage)?.settings;
const storedValue = (file, pipeline, stage, key) => storedSettings(file, pipeline, stage)?.[key];

test('settings: a switch while playing refills the analysis, and the pipeline and its values survive a restart until Reset all', async () => {
    session = await launch();
    let { app, page } = session;
    const { userData } = session;
    await expect(engineIndicator(page)).toHaveText('Engine connected');
    // The engine writes the file half a second after it starts, with the default pipeline in force.
    await expect.poll(() => readPipelines(userData)?.active).toBe('constantQLearned');

    await openFile(app, page, fixtures.chord);
    await button(page, 'Play').click();
    await expect(sidebarKey(page)).not.toHaveText('—');

    await settingsTab(page).click();
    await expect(shownPipeline(page)).toHaveText('Neural Constant-Q');
    await expect(page.getByText('8 stages · changes apply immediately')).toBeVisible();
    // The chosen name covers antd's input, so the click lands on what shows.
    await shownPipeline(page).click();
    await page.getByText('Harmonic Product Spectrum', { exact: true }).click();
    await expect(page.getByText('9 stages · changes apply immediately')).toBeVisible();
    await expect(shownPipeline(page)).toHaveText('Harmonic Product Spectrum');
    await expect(stageHeader(page, 'HPS Downsampler')).toBeVisible();
    // Still playing, and the new pipeline names the key again.
    await expect(button(page, 'Pause')).toBeVisible();
    await page.getByRole('tab', { name: 'Analysis' }).click();
    await expect(sidebarKey(page)).not.toHaveText('—');
    await button(page, 'Pause').click();

    await settingsTab(page).click();
    await stageHeader(page, 'Key Detector').click();
    await keyWindow(page).fill('30');
    await keyWindow(page).press('Enter');
    await expect(keyWindow(page)).toHaveValue('30.0');
    await expect(page.getByRole('button', { name: 'Reset Rolling Window' })).toBeVisible();
    await expect.poll(() => storedValue(readPipelines(userData), 'hps', 'KeyDetector', 'ROLLING_WINDOW')).toBe(30);
    await close(app);

    // The sidebar shows only with a track open: the drop card stands in for it.
    session = await launch({ userData });
    ({ app, page } = session);
    await expect(engineIndicator(page)).toHaveText('Engine connected');
    await openFile(app, page, fixtures.short);
    await settingsTab(page).click();
    await expect(shownPipeline(page)).toHaveText('Harmonic Product Spectrum');
    await stageHeader(page, 'Key Detector').click();
    await expect(keyWindow(page)).toHaveValue('30.0');

    await page.getByRole('button', { name: 'Reset all' }).click();
    await expect(keyWindow(page)).toHaveValue('50.0');
    await expect(page.getByRole('button', { name: 'Reset all' })).toBeDisabled();
    // pipelines.json keeps only changes, so the stage's entry is left empty rather than holding the default.
    await expect.poll(() => storedSettings(readPipelines(userData), 'hps', 'KeyDetector')).toEqual({});
    await close(app);

    // The sidebar shows only with a track open: the drop card stands in for it.
    session = await launch({ userData });
    ({ app, page } = session);
    await expect(engineIndicator(page)).toHaveText('Engine connected');
    await openFile(app, page, fixtures.short);
    await settingsTab(page).click();
    await expect(shownPipeline(page)).toHaveText('Harmonic Product Spectrum');
    await stageHeader(page, 'Key Detector').click();
    await expect(keyWindow(page)).toHaveValue('50.0');
});

test('beats: a 4/4 beat at 120 BPM is found, a hint corrects it, the ruler counts bars, and a reload keeps them', async () => {
    session = await launch({ size: [1100, 700] });
    const { app, page } = session;
    const bar = page.getByTestId('bar-beat');
    const bpm = page.getByTestId('local-tempo');
    const meter = page.getByRole('button', { name: /^Meter/ });
    const ruler = page.getByRole('group', { name: 'Ruler' });

    await openFile(app, page, fixtures.drums);
    await expect(meter).toHaveText('Meter4/4', { timeout: 20000 });
    expect(Math.abs(Number(await bpm.textContent()) - DRUM_BPM)).toBeLessThanOrEqual(1);

    // At the smallest window the row still holds every control.
    const row = await meter.locator('xpath=ancestor::*[3]').boundingBox();
    const follow = await page.getByRole('button', { name: 'Follow the playhead' }).boundingBox();
    expect(follow.x + follow.width).toBeLessThanOrEqual(row.x + row.width);

    // Two seconds a bar, so 5 s in is halfway through bar 3.
    await page.getByRole('button', { name: 'Follow the playhead' }).focus();
    await page.keyboard.press('ArrowRight');
    await expect(bar).toHaveText(/^3\.[23]$/);

    const inTime = await snapshot(page, 'Time ruler');
    await ruler.getByRole('button', { name: 'Bars' }).click();
    await expect.poll(() => snapshot(page, 'Time ruler')).not.toBe(inTime);

    await meter.click();
    const meters = page.getByRole('group', { name: 'Beats per bar' });
    await meters.getByRole('button', { name: '3' }).click();
    await expect(meter).toHaveText('Meter3/4');
    await page.getByRole('button', { name: 'Half tempo' }).click();
    await expect(bpm).toHaveText(/^(59|60|61)$/);

    // The event went out once, so a reload has to ask, and gets the hinted beats.
    await page.reload();
    await expect(meter).toHaveText('Meter3/4');
    await expect(bpm).toHaveText(/^(59|60|61)$/);
    await meter.click();
    await page.getByRole('button', { name: 'Reset', exact: true }).click();
    await expect(meter).toHaveText('Meter4/4');

    // A new track starts from its own beats, with no hints.
    await openFile(app, page, fixtures.chord);
    await expect(meter).toBeEnabled({ timeout: 20000 });
});
