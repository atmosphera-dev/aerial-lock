const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const logic = vm.runInNewContext(fs.readFileSync(
    path.join(__dirname, '../Modules/Lock/MonitorSleepLogic.js'), 'utf8') + '\nthis');

test('timer readiness depends only on outside facts, not scan state', () => {
    const keys = ['secure', 'sleepEnabled', 'timerIdle', 'allowed', 'asleep', 'pending', 'arming', 'checking', 'timerAttempted'];
    for (let mask = 0; mask < 1 << keys.length; ++mask) {
        const state = Object.fromEntries(keys.map((key, bit) => [key, Boolean(mask & (1 << bit))]));
        assert.equal(logic.timerReady(state), state.secure && state.sleepEnabled && state.timerIdle
            && state.allowed && !state.asleep && !state.pending && !state.arming);
    }
});

test('scan results belong to the same idle period and a still-due lock', () => {
    const due = {secure: true, sleepEnabled: true, timerIdle: true, allowed: true,
        asleep: false, pending: false, arming: false, checking: true, timerAttempted: true,
        idleGeneration: 2, scanGeneration: 2, onBattery: false, scanOnBattery: false};
    assert.equal(logic.acceptTimerScan(due), true);
    for (const change of [{secure: false}, {sleepEnabled: false}, {timerIdle: false}, {allowed: false},
        {asleep: true}, {pending: true}, {arming: true}, {idleGeneration: 3}, {onBattery: true}])
        assert.equal(logic.acceptTimerScan({...due, ...change}), false, JSON.stringify(change));
});

function timerHarness() {
    const source = fs.readFileSync(path.join(__dirname, '../Modules/Lock/MonitorSleep.qml'), 'utf8');
    const names = ['startTimerCheck', 'handleTimerIdleChange', 'finishTimerCheck'];
    const functions = names.map(name => {
        const [, args, body] = source.match(new RegExp(`\\n    function ${name}\\((.*?)\\)[^{]*\\{([\\s\\S]*?)\\n    \\}`));
        return `function ${name}(${args.replace(/: \w+/g, '')}) {${body}\n}\n`;
    }).join('');
    const calls = [];
    const state = vm.createContext({MonitorSleepLogic: logic, secure: true, sleepEnabled: true,
        timerIdle: true, allowed: true, asleep: false, pending: false, arming: false, checking: false,
        timerAttempted: false, idleGeneration: 0, scanGeneration: -1, onBattery: false,
        systemSleep: {checking: false, check(battery) { calls.push(['check', battery]); this.checking = true; }},
        logger: {i(domain, message) { calls.push(['log', domain, message]); }},
        requestSleep() { calls.push(['sleep']); }});
    state.root = state;
    Object.defineProperty(state, 'ready', {get: () => logic.timerReady(state)});
    vm.runInContext(functions, state);
    function complete(tool = '') {
        state.systemSleep.checking = false;
        state.finishTimerCheck(tool);
    }
    function change(values) {
        const before = state.ready;
        Object.assign(state, values);
        if ('timerIdle' in values) state.handleTimerIdleChange();
        if (state.ready && !before) state.startTimerCheck();
    }
    const count = kind => calls.filter(x => x[0] === kind).length;
    return {state, complete, change, count};
}

test('cancel after the deadline starts one scan and at most one sleep', () => {
    const h = timerHarness();
    h.change({allowed: false});
    h.state.startTimerCheck();
    assert.equal(h.count('check'), 0);
    h.change({allowed: true});
    h.state.startTimerCheck();
    assert.equal(h.count('check'), 1);
    h.complete();
    h.state.startTimerCheck();
    assert.equal(h.count('check'), 1);
    assert.equal(h.count('sleep'), 1);
});

test('input and a new idle period during a scan replace the stale scan once', () => {
    const h = timerHarness();
    h.state.startTimerCheck();
    h.change({timerIdle: false});
    h.change({timerIdle: true});
    assert.equal(h.count('check'), 1);
    h.complete();
    assert.equal(h.count('check'), 2);
    assert.equal(h.count('sleep'), 0);
    h.complete();
    assert.equal(h.count('sleep'), 1);
});

test('a changed power source drops the old answer and checks the new source once', () => {
    for (const initiallyOnBattery of [false, true]) {
        const h = timerHarness();
        h.change({onBattery: initiallyOnBattery});
        h.state.startTimerCheck();
        assert.equal(h.state.scanOnBattery, initiallyOnBattery);
        h.change({onBattery: !initiallyOnBattery});
        assert.equal(h.count('check'), 1);
        h.complete(initiallyOnBattery ? 'DankMaterialShell' : '');
        assert.equal(h.count('sleep'), 0);
        assert.equal(h.count('check'), 2);
        assert.equal(h.state.scanOnBattery, !initiallyOnBattery);
        h.complete(initiallyOnBattery ? '' : 'DankMaterialShell');
        assert.equal(h.count('sleep'), initiallyOnBattery ? 1 : 0);
        h.state.startTimerCheck();
        assert.equal(h.count('check'), 2);
    }
});

test('a block during a scan drops its answer and resumes after the block ends', () => {
    const h = timerHarness();
    h.state.startTimerCheck();
    h.change({allowed: false});
    h.complete();
    assert.equal(h.count('sleep'), 0);
    assert.equal(h.count('check'), 1);
    h.change({allowed: true});
    h.complete();
    assert.equal(h.count('check'), 2);
    assert.equal(h.count('sleep'), 1);
});

test('failed sleep and stepping aside wait for another idle generation', () => {
    for (const tool of ['', 'swayidle']) {
        const h = timerHarness();
        h.state.startTimerCheck();
        h.complete(tool);
        h.state.startTimerCheck();
        assert.equal(h.count('check'), 1);
        assert.equal(h.count('sleep'), tool ? 0 : 1);
        h.change({timerIdle: false});
        h.change({timerIdle: true});
        h.complete(tool);
        assert.equal(h.count('check'), 2);
        assert.equal(h.count('sleep'), tool ? 0 : 2);
    }
});

test('input without another idle period and secure loss discard active results', () => {
    for (const change of [{timerIdle: false}, {secure: false}]) {
        const h = timerHarness();
        h.state.startTimerCheck();
        h.change(change);
        h.complete();
        assert.equal(h.count('check'), 1);
        assert.equal(h.count('sleep'), 0);
    }
});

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
    assert.equal(state.arming, false);
    assert.equal(calls.length, 3);
    state.wakeMonitor.isIdle = true;
    state.idleChanged();
    state.sendSleep(true);
    assert.equal(state.pending, false);
    assert.equal(calls.length, 3); // Neither idle nor fallback can send after input.
    state.requestSleep(); // A fresh Esc is still allowed.
    assert.equal(state.arming, false);
    assert.equal(state.pending, true);
    assert.deepEqual(calls.slice(3), ['sleep']);
    state.idleChanged(); // Observe idle for the new request, not the cancelled one.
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
