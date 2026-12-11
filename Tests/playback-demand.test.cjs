const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const {playbackDemand} = vm.runInNewContext(fs.readFileSync(
    path.join(__dirname, '../Modules/Lock/PlaybackDemand.js'), 'utf8') + '\n({playbackDemand})');

test('playbackDemand: all power and terminal states', () => {
    for (const [power, live] of [['on', 'play'], ['off', 'pause'], ['unknown', 'play']]) {
        assert.equal(playbackDemand({released: false, terminalFailure: false, power}), live);
        for (const [released, terminalFailure] of [[true, false], [false, true], [true, true]])
            assert.equal(playbackDemand({released, terminalFailure, power}), 'stop');
    }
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
