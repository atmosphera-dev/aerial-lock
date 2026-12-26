const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const vm = require('node:vm')

const source = fs.readFileSync(require.resolve('../Themes/preview/MessageSample.js'), 'utf8')
    .replace(/^\.pragma library/, '')
const sampleState = vm.runInNewContext(source + '\nsampleState')

test('message previews expose only the state needed by the selected mode', () => {
    for (const text of ['', ' \n', 'Contact\nOwner']) {
        for (const show of ['off', 'always', 'with-field', 'typing', 'after-failure']) {
            const sample = sampleState({text, show})
            assert.equal(sample.draft, text.trim() && ['with-field', 'typing'].includes(show) ? 'sample' : '')
            assert.equal(sample.passwordRejected, Boolean(text.trim() && show === 'after-failure'))
        }
    }
    assert.equal(sampleState(undefined).draft, '')
    assert.equal(sampleState({text: 'Contact'}).passwordRejected, false)
})
