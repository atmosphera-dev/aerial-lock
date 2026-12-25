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

// Lock.qml's own code for the switch between video and battery stills. Only
// the player, the slideshow and the power reading are stand-ins.
const lockSource = fs.readFileSync(path.join(__dirname, '../Modules/Lock/Lock.qml'), 'utf8');
function lockFunction(name) {
    const [, parameters, body] = lockSource.match(
        new RegExp(`\\n    function ${name}\\((.*?)\\)[^{]*\\{([\\s\\S]*?)\\n    \\}`));
    return `function ${name}(${parameters.replace(/: \w+/g, '')}) {${body}\n}\n`;
}
function lockHandler(name, signal) {
    const [, indent, body] = lockSource.match(new RegExp(`\\n( +)${signal}: \\{([\\s\\S]*?)\\n\\1\\}`));
    assert.ok(indent);
    return `function ${name}() {${body}\n}\n`;
}

function powerSwitch() {
    const context = vm.createContext({
        videoState: 'plays', locked: true, lastPresentedMedia: null, videoResume: {},
        bgItems: ['/a.mp4', '/b.mp4', '/c.mp4'].map(clip => ({kind: 'file', path: clip})),
        stillClip: {clip: '/a.mp4', time: 0.3}, selectedBackground: null, currentFrame: null,
        PlaybackDemand: playback, sourceCache: {resolved: true}, logger: {i() {}, d() {}},
        Qt: {callLater() {}, binding: read => read},
        bgLoader: {reportPowerSource() {}}, outputPower: {power: 'on'},
        lockSurface: {pictureKind: 'still', register() {}}
    });
    context.root = context;
    vm.runInContext([...lockSource.matchAll(/\n    function (\w*(?:VideoResume|Presented(?:Media|Video)))\(/g)]
        .map(match => lockFunction(match[1])).join('')
        + lockHandler('videoStateChanged', 'onVideoStateChanged')
        + lockHandler('stillCommitted', 'onCurrentFrameChanged')
        + lockHandler('playerLoaded', 'onLoaded'), context);
    return {
        power(state) {
            context.videoState = state;
            context.videoStateChanged();
        },
        showVideo(clip, position) {
            context.selectedBackground = {presented: true, currentFilename: clip, position};
            context.rememberPresentedVideo();
        },
        showStill(clip, position, actualAt) {
            context.currentFrame = {path: clip, position, actualAt};
            context.stillCommitted();
        },
        loadPlayer() {
            const signal = {connect() {}};
            context.background = {playbackFailed: signal, loadFailed: signal, decoderObserved: signal, frameObserved: signal};
            context.playerLoaded();
            return context.background;
        }
    };
}
function assertStartsAt(player, clip, time) {
    assert.deepEqual({...player.initialStill}, {clip, time});
    assert.equal(player.items()[0].path, clip);
    assert.equal(handoffOffset(player.items(), player.initialStill), time);
}

test('power returning before the first still resumes the video that was on screen', () => {
    const lock = powerSwitch();
    lock.showVideo('/b.mp4', 33);
    lock.power('battery-stills');
    lock.power('plays');
    assertStartsAt(lock.loadPlayer(), '/b.mp4', 33);

    // A still from an earlier time on battery must not win over later video.
    lock.power('battery-stills');
    lock.showStill('/c.mp4', 5, 4.8);
    lock.power('plays');
    lock.showVideo('/a.mp4', 12);
    lock.power('battery-stills');
    lock.power('plays');
    assertStartsAt(lock.loadPlayer(), '/a.mp4', 12);
});

test('a committed still hands its own frame time to the video, and a playing video keeps its list', () => {
    const lock = powerSwitch();
    lock.showVideo('/b.mp4', 16);
    lock.power('battery-stills');
    lock.showStill('/b.mp4', 16, 17);
    lock.power('plays');
    assertStartsAt(lock.loadPlayer(), '/b.mp4', 17);
    // Back to battery before that video presents: the still is still on screen.
    lock.power('battery-stills');
    lock.power('plays');
    const player = lock.loadPlayer();
    assertStartsAt(player, '/b.mp4', 17);
    lock.showVideo('/c.mp4', 8);
    lock.power('battery-stills');
    assertStartsAt(player, '/b.mp4', 17);
});

test('nothing presented yet leaves the lock\'s own opener', () => {
    const lock = powerSwitch();
    lock.power('battery-stills');
    lock.power('plays');
    const player = lock.loadPlayer();
    assert.deepEqual({...player.initialStill}, {clip: '/a.mp4', time: 0.3});
    assert.equal(player.items()[0].path, '/a.mp4');
});

test('accent and captions follow the selected output while a sleeping one keeps its still', () => {
    const binding = pattern => lockSource.match(pattern)[1];
    const published = name => binding(new RegExp(
        `target: lockContext\\.video; property: "${name}"; value: ([\\s\\S]*?) \\}\\n`));
    const still = {path: '/b.mp4', captionAt: 10, duration: 40};
    let retired = 0;
    const context = vm.createContext({
        videoState: 'plays', videoHandoffReady: false, logger: {d() {}},
        stillSlideshow: {currentFrame: still, accentColor: 'still accent', active: false, videoPresented() { retired++; }}
    });
    context.root = context;
    vm.runInContext(lockFunction('retireStillHandoff'), context);
    const evaluate = expression => vm.runInContext(`(${expression})`, context);
    const shown = selectedBackground => {
        context.selectedBackground = selectedBackground;
        context.stillDetails = evaluate(binding(/property var stillDetails: (.+)\n/));
        context.videoDetailsPath = evaluate(binding(/property string videoDetailsPath: ([\s\S]*?)\n    readonly/));
        context.retireStillHandoff();
        return {accent: evaluate(published('accent')), path: evaluate(published('path')),
            position: evaluate(published('position')), captionPath: context.videoDetailsPath,
            captionAt: evaluate(binding(/property real videoDetailsPosition: ([\s\S]*?)\n    on/))};
    };
    const awake = {presented: true, hasVideo: true, currentFilename: '/c.mp4', position: 2, duration: 9, accentColor: 'video accent'};
    const asleep = {...awake, presented: false};
    assert.deepEqual(shown(asleep),
        {accent: 'still accent', path: '/b.mp4', position: 10, captionPath: '/b.mp4', captionAt: 10});
    assert.deepEqual(shown(awake),
        {accent: 'video accent', path: '/c.mp4', position: 2, captionPath: '/c.mp4', captionAt: 2});
    assert.equal(retired, 0); // The sleeping output still needs the slideshow's frame.
    context.videoHandoffReady = true;
    context.retireStillHandoff();
    assert.equal(retired, 1);
});
