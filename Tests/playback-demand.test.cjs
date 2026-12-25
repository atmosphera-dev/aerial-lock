const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const playback = vm.runInNewContext(fs.readFileSync(
    path.join(__dirname, '../Modules/Lock/PlaybackDemand.js'), 'utf8') + '\nthis');
const {playbackDemand, panelPresented, handoffOffset} = playback;

test('playbackDemand: all power and terminal states', () => {
    for (const [power, live] of [['on', 'play'], ['off', 'pause'], ['unknown', 'play']]) {
        assert.equal(playbackDemand({released: false, terminalFailure: false, power}), live);
        for (const [released, terminalFailure] of [[true, false], [false, true], [true, true]])
            assert.equal(playbackDemand({released, terminalFailure, power}), 'stop');
    }
});

test('panelPresented: hidden only for an exact off with nothing in progress', () => {
    for (const power of ['on', 'off', 'unknown'])
        for (const inputSinceOff of [false, true])
            for (const settled of [false, true])
                for (const composing of [false, true])
                    assert.equal(panelPresented({power, inputSinceOff, settled, composing}),
                        !(power === 'off' && !inputSinceOff && settled && !composing),
                        JSON.stringify({power, inputSinceOff, settled, composing}));
});

test('playbackDemand: startup off, changing facts and late wake after release', () => {
    const facts = {released: false, terminalFailure: false, power: 'off'};
    assert.equal(playbackDemand(facts), 'pause');
    facts.power = 'unknown';
    assert.equal(playbackDemand(facts), 'play');
    facts.power = 'off';
    assert.equal(playbackDemand(facts), 'pause');
    facts.released = true;
    assert.equal(playbackDemand(facts), 'stop');
    facts.power = 'on';
    assert.equal(playbackDemand(facts), 'stop');
});

test('video policy deactivates even a DPMS-paused player and composes with AC return', () => {
    const f = {power: 'off', videoState: 'battery'};
    assert.equal(playbackDemand(f), 'stop');
    f.videoState = 'plays';
    assert.equal(playbackDemand(f), 'pause');
    f.power = 'on';
    assert.equal(playbackDemand(f), 'play');
    for (const state of ['off', 'battery', 'battery-stills', 'no-clips']) {
        f.videoState = state;
        assert.equal(playbackDemand(f), 'stop');
    }
});

test('only the opener displayed as a still gets a presentation offset', () => {
    const a = {kind: 'file', path: '/a.mp4'}, b = {kind: 'file', path: '/b.mp4'};
    const still = {clip: a.path, time: 0.3};
    assert.equal(handoffOffset([a, b], still), 0.3);
    assert.equal(handoffOffset([b, a], still), 0);
    assert.equal(handoffOffset([], still), 0);
    assert.equal(handoffOffset([a], {}), 0);
    assert.equal(handoffOffset([a], {...still, time: -1}), 0);
    assert.equal(handoffOffset([a], {...still, time: Infinity}), 0);
});

test('the lock updates the clock and sink before it moves the panel, and parks without scenery', () => {
    const lock = fs.readFileSync(path.join(__dirname, '../Modules/Lock/Lock.qml'), 'utf8');
    const source = name => lock.match(new RegExp(`\\n    function ${name}\\(\\) \\{[\\s\\S]*?\\n    \\}`))[0];
    const calls = [];
    const root = {
        tearingDown: false, panelWanted: true, selectedSurface: {attachment: 'surface'}, selectedBackground: 'video',
        _presented: true,
        get panelPresented() { return this._presented; },
        set panelPresented(value) { this._presented = value; calls.push(['presented', value]); },
        publishThemeTopics() {}
    };
    const themeHost = {attachTo: (...target) => calls.push(['attach', ...target]), focusInput: () => calls.push(['focus'])};
    const context = vm.createContext({root, themeHost});
    vm.runInContext(source('attachPanel') + source('reconcilePresentation'), context);
    root.attachPanel = context.attachPanel;
    const reconcile = wanted => {
        calls.length = 0;
        root.panelWanted = wanted;
        context.reconcilePresentation();
        return calls;
    };
    assert.deepEqual(reconcile(true), []);
    assert.deepEqual(reconcile(false), [['presented', false], ['attach', null, null], ['focus']]);
    // An output change while parked must not bring the panel back.
    calls.length = 0;
    context.attachPanel();
    assert.deepEqual(calls, [['attach', null, null]]);
    assert.deepEqual(reconcile(true), [['presented', true], ['attach', 'surface', 'video'], ['focus']]);
    root.tearingDown = true;
    assert.deepEqual(reconcile(false), []);
});

test('the lock defers creating a player but keeps an existing player during a still refresh', () => {
    const lock = fs.readFileSync(path.join(__dirname, '../Modules/Lock/Lock.qml'), 'utf8');
    const binding = lock.match(/id: bgLoader[\s\S]*?^\s*active: (.+)$/m)[1];
    assert.equal(binding, 'bgLoader.admitted');
    const reconcile = lock.match(/function reconcileAdmission\(\): void \{([\s\S]*?)\n\s*\}/)[1];
    const reconcileAdmission = new vm.Script(reconcile);
    const surface = vm.createContext({demand: 'play', waitingForStill: true, admitted: false, PlaybackDemand: playback});
    function admission() {
        reconcileAdmission.runInContext(surface);
        return surface.admitted;
    }
    assert.equal(admission(), false);
    surface.waitingForStill = false;
    assert.equal(admission(), true);
    surface.waitingForStill = true;
    for (const demand of ['play', 'pause']) {
        surface.demand = demand;
        assert.equal(admission(), true);
    }
    surface.demand = 'stop';
    assert.equal(admission(), false);
});
