const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const vm = require('node:vm')

const source = fs.readFileSync(require.resolve('../Modules/Lock/MinimalPolicy.js'), 'utf8')
    .replace(/^\.pragma library/, '')
const fieldVisible = vm.runInNewContext(source + '\nfieldVisible')

test('Minimal follows the draft through typing and clearing', () => {
    const facts = { textLength: 0, composing: false }
    assert.equal(fieldVisible(facts), false)
    facts.textLength = 1
    assert.equal(fieldVisible(facts), true)
    facts.textLength = 0
    assert.equal(fieldVisible(facts), false)
})

test('Minimal shows an empty draft during active composition', () => {
    assert.equal(fieldVisible({ textLength: 0, composing: true }), true)
})

test('Minimal hides the field when no input state is supplied', () => {
    assert.equal(fieldVisible(null), false)
    assert.equal(fieldVisible(undefined), false)
})
