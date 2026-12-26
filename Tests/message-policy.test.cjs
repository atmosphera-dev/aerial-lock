const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const vm = require('node:vm')

const source = fs.readFileSync(require.resolve('../Modules/Lock/MessagePolicy.js'), 'utf8')
    .replace(/^\.pragma library/, '')
const policy = vm.runInNewContext(source + '\n({displayText, reserved, shown})')

test('display text preserves leading spaces, markup and internal line breaks', () => {
    assert.equal(policy.displayText('  <b>Contact</b>\nOwner  \n\n'), '  <b>Contact</b>\nOwner')
    for (const text of [null, undefined, '', '  \t\r\n'])
        assert.equal(policy.displayText(text), '')
})

for (const show of ['off', 'always', 'with-field', 'typing', 'after-failure']) {
    test(`${show}: every combination of visibility facts, with and without text`, () => {
        for (const text of ['', ' \n\t', 'Contact\nOwner\n ']) {
            for (const fieldVisible of [false, true]) {
                for (const textLength of [0, 1, 6]) {
                    for (const composing of [false, true]) {
                        for (const passwordRejected of [false, true]) {
                            const facts = {text, show, fieldVisible, textLength, composing, passwordRejected}
                            const reserved = text.trim().length > 0 && show !== 'off'
                            const shown = reserved && (show === 'always'
                                || (show === 'with-field' && fieldVisible)
                                || (show === 'typing' && (textLength > 0 || composing))
                                || (show === 'after-failure' && passwordRejected))
                            assert.equal(policy.reserved(facts), reserved)
                            assert.equal(policy.shown(facts), shown)
                        }
                    }
                }
            }
        }
    })
}
