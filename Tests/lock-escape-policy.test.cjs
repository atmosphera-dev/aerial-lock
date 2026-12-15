const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const {escapePressAction, escapeReleaseAction} = vm.runInNewContext(fs.readFileSync(
    path.join(__dirname, '../Modules/Lock/LockEscapePolicy.js'), 'utf8')
    + '\n({escapePressAction, escapeReleaseAction})');

test('Esc press clears a draft or arms sleep, unless owned by another interaction', () => {
    const facts = {composing: false, confirming: false, busy: false, isAutoRepeat: false, modifiers: 0};
    for (const [hasText, expected] of [[false, 'arm-sleep'], [true, 'clear']]) {
        assert.equal(escapePressAction({...facts, hasText}), expected);
        for (const blocker of ['composing', 'confirming', 'busy', 'isAutoRepeat', 'modifiers'])
            assert.equal(escapePressAction({...facts, hasText, [blocker]: 1}), 'ignore', blocker);
    }
});

test('Esc release requires an armed, still-empty and unblocked editor', () => {
    const facts = {armed: true, composing: false, confirming: false, busy: false, hasText: false};
    assert.equal(escapeReleaseAction(facts), 'sleep');
    assert.equal(escapeReleaseAction({...facts, armed: false}), 'none');
    for (const blocker of ['composing', 'confirming', 'busy', 'hasText'])
        assert.equal(escapeReleaseAction({...facts, [blocker]: true}), 'none', blocker);
});
