const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')

const script = fs.readFileSync(path.join(__dirname, '../Services/ClipSegments.js'), 'utf8')
const {buildClipSegments, fallbackDuration, segmentIndexForPosition} = vm.runInNewContext(
    script.replace(/^\.pragma library\s*/, '') + '\nthis')

test('an unsegmented clip holds one still for the entire duration', () => {
    const [saved] = buildClipSegments({}, 7.125, 4)
    assert.deepEqual({...saved}, {start: 0, end: 7.125, durationMs: 7125, sampleAt: 4,
        captionAt: 0, text: '', useMainStill: true})
    const [extracted] = buildClipSegments({}, 0.8, 0.8)
    assert.equal(extracted.sampleAt, 0.2)
    assert.equal(extracted.useMainStill, false)
    for (const duration of [Infinity, NaN, 0, -1])
        assert.equal(buildClipSegments({}, duration).length, 0)
})

test('caption bounds are sorted, deduplicated and kept at their exact lengths', () => {
    const segments = buildClipSegments({'-1': 'invalid', 120: 'late', 2: 'superseded',
        '02': 'opening caption', 2.5: 'brief', 240: 'at end', Infinity: 'invalid'}, 240, 2.5)
    assert.deepEqual(Array.from(segments, s => [s.start, s.end, s.durationMs, s.captionAt, s.text, s.useMainStill]), [
        [0, 2.5, 2500, 2, 'opening caption', false],
        [2.5, 120, 117500, 2.5, 'brief', true],
        [120, 240, 120000, 120, 'late', false]
    ])
    assert.equal(segments[1].sampleAt, 2.8)
    const short = buildClipSegments({0: 'flash', 0.1: 'next'}, 0.3)
    assert.equal(short[0].durationMs, 100)
    assert.equal(short[0].sampleAt, 0.025)
})

test('a late first caption leaves an uncaptioned opening and the still cannot cross its boundary', () => {
    const [opening, caption] = buildClipSegments({3: 'first'}, 8, 1)
    assert.deepEqual({...opening}, {start: 0, end: 3, durationMs: 3000, sampleAt: 1,
        captionAt: 0, text: '', useMainStill: true})
    assert.equal(caption.useMainStill, false)
    const [otherOpening, otherCaption] = buildClipSegments({3: 'first'}, 8, 3)
    assert.equal(otherOpening.sampleAt, 0.3)
    assert.equal(otherOpening.useMainStill, false)
    assert.equal(otherCaption.useMainStill, true)
})

test('duration fallback covers the last valid caption and lookup clamps at clip edges', () => {
    assert.equal(fallbackDuration({}), 60)
    assert.equal(fallbackDuration({5: 'early', '-1': 'invalid'}), 60)
    assert.equal(fallbackDuration({120: 'late', Infinity: 'invalid'}), 123)
    const segments = buildClipSegments({4: 'first', 9: 'second'}, 12)
    assert.deepEqual([-1, 0, 3.99, 4, 8.99, 9, 12, 20].map(p => segmentIndexForPosition(segments, p)),
        [0, 0, 0, 1, 1, 2, 2, 2])
    assert.equal(segmentIndexForPosition([], 0), -1)
})
