const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const logic = vm.runInNewContext(fs.readFileSync(
    path.join(__dirname, '../Modules/Lock/MonitorSleepLogic.js'), 'utf8') + '\nthis');

test('adoption requires a secure lock and every actual surface exactly off', () => {
    for (const secure of [false, true])
        for (const checked of [false, true])
            for (const powers of [[], ['on'], ['unknown'], ['off'], ['off', 'off'], ['off', 'on'], ['off', 'unknown']])
                assert.equal(logic.shouldAdoptSleep({secure, checked, powers}),
                    secure && !checked && powers.length > 0 && powers.every(power => power === 'off'),
                    JSON.stringify({secure, checked, powers}));
});

test('every input while pending or asleep requests a wake, never while only arming', () => {
    for (const asleep of [false, true])
        for (const pending of [false, true])
            assert.equal(logic.wakeForInput({asleep, pending}), asleep || pending);
});

test('observation covers arming, commands and sleep without a gap', () => {
    for (const arming of [false, true])
        for (const pending of [false, true])
            for (const asleep of [false, true])
                assert.equal(logic.observationEnabled({arming, pending, asleep}), arming || pending || asleep);
});

test('sleep waits for idle observation or fallback, and never sends after cancellation', () => {
    for (const secure of [false, true])
        for (const arming of [false, true])
            for (const isIdle of [false, true])
                for (const fallback of [false, true])
                    assert.equal(logic.shouldSendSleep({secure, arming, isIdle, fallback}),
                        secure && arming && (isIdle || fallback));
});

test('repeated sleep requests do not rearm a pending sequence', () => {
    for (const secure of [false, true])
        for (const arming of [false, true])
            for (const pending of [false, true])
                assert.equal(logic.shouldArmSleep({secure, arming, pending}), secure && !arming && !pending);
});

test('adoption waits for known power and never adopts a deliberately off subset', () => {
    for (const secure of [false, true])
        for (const powers of [[], ['unknown'], ['off', 'unknown'], ['off'], ['on'], ['off', 'on']])
            assert.equal(logic.canCheckAdoption(secure, powers),
                secure && powers.length > 0 && powers.every(power => ['on', 'off'].includes(power)));
});

test('an idle transition wakes only after the monitor had actually become idle', () => {
    for (const asleep of [false, true])
        for (const pending of [false, true])
            for (const wasIdle of [false, true])
                for (const isIdle of [false, true])
                    assert.equal(logic.wakeForResume({asleep, pending, wasIdle, isIdle}),
                        (asleep || pending) && wasIdle && !isIdle);
});

test('the production component owns adoption and both wake paths', () => {
    const source = fs.readFileSync(path.join(__dirname, '../Modules/Lock/MonitorSleep.qml'), 'utf8');
    const functions = ['requestSleep', 'sendSleep', 'handleSecureChange', 'checkAdoption', 'inputObserved', 'idleChanged'].map(name => {
        const [, args, body] = source.match(new RegExp(`\\n    function ${name}\\((.*?)\\)[^{]*\\{([\\s\\S]*?)\\n    \\}`));
        return `function ${name}(${args.replace(/: \w+/g, '')}) {${body}\n}\n`;
    }).join('');
    const calls = [];
    const state = vm.createContext({
        MonitorSleepLogic: logic,
        secure: false, adoptionChecked: false, powers: [], asleep: false, pending: false,
        arming: false, wasIdle: false,
        displaySleep: {
            adoptSleep() { calls.push('adopt'); },
            requestWake() { calls.push('wake'); },
            releaseSleep() { calls.push('release'); state.asleep = false; state.pending = false; },
            requestSleep() { calls.push('sleep'); state.pending = true; return true; }
        },
        wakeMonitor: {isIdle: false}
    });
    state.root = state;
    vm.runInContext(functions, state);
    state.checkAdoption();
    assert.equal(state.adoptionChecked, false);
    state.secure = true;
    state.checkAdoption();
    assert.equal(state.adoptionChecked, false);
    state.powers = ['unknown'];
    state.checkAdoption();
    assert.equal(state.adoptionChecked, false);
    state.powers = ['off', 'off'];
    state.checkAdoption();
    assert.deepEqual(calls, ['adopt']);
    state.checkAdoption();
    assert.deepEqual(calls, ['adopt']);
    state.asleep = true;
    state.inputObserved();
    assert.deepEqual(calls, ['adopt', 'wake']);
    state.idleChanged();
    assert.equal(state.wasIdle, false);
    state.wakeMonitor.isIdle = true;
    state.idleChanged();
    assert.equal(state.wasIdle, true);
    state.wakeMonitor.isIdle = false;
    state.idleChanged();
    assert.deepEqual(calls, ['adopt', 'wake', 'wake']);
    state.asleep = false;
    state.inputObserved();
    assert.equal(calls.length, 3);

    state.requestSleep();
    assert.equal(state.arming, true);
    assert.equal(calls.length, 3); // No compositor command before observation.
    state.requestSleep();
    state.inputObserved();
    assert.equal(calls.length, 3);
    state.wakeMonitor.isIdle = true;
    state.idleChanged();
    assert.equal(state.arming, false);
    assert.equal(state.pending, true);
    assert.deepEqual(calls.slice(3), ['sleep']);
    state.inputObserved(); // DRM can already be off, command reply not yet received.
    state.wakeMonitor.isIdle = false;
    state.idleChanged();
    assert.deepEqual(calls.slice(3), ['sleep', 'wake', 'wake']);

    // Suppress the idle report as on ext-idle-notify v1 with an inhibitor:
    // the fallback sends sleep and every surface event alone queues a wake.
    state.pending = false;
    state.requestSleep();
    state.sendSleep(false);
    assert.equal(state.arming, true);
    state.sendSleep(true);
    state.inputObserved();
    assert.deepEqual(calls.slice(6), ['sleep', 'wake']);

    state.pending = false;
    state.requestSleep();
    state.secure = false;
    state.handleSecureChange();
    state.sendSleep(true);
    assert.equal(state.arming, false);
    assert.deepEqual(calls.slice(8), ['release']);

    // Secure loss owns release for pending/asleep too, not just arming.
    for (const phase of ['asleep', 'pending', 'at-rest']) {
        state.secure = true;
        state.asleep = phase === 'asleep';
        state.pending = phase === 'pending';
        state.handleSecureChange();
        const before = calls.length;
        state.secure = false;
        state.handleSecureChange();
        assert.equal(calls[before], 'release');
        assert.equal(state.asleep, false);
        assert.equal(state.pending, false);
        assert.equal(state.arming, false);
    }

    // A refused command releases arming; observation returns to rest.
    state.secure = true;
    state.displaySleep.requestSleep = () => { calls.push('refused'); return false; };
    state.requestSleep();
    state.sendSleep(true);
    assert.equal(state.arming, false);
    assert.equal(state.pending, false);
    assert.equal(logic.observationEnabled(state), false);

    assert.match(source, /enabled: MonitorSleepLogic\.observationEnabled/);
    assert.match(source, /running: root\.arming/);
    assert.match(source, /interval: 250/);
    assert.match(source, /onTriggered: root\.sendSleep\(true\)/);
});
