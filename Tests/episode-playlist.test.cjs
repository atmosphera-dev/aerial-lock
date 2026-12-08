const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const vm = require('node:vm')
const paths = ['/one', '/two', '/three']
const inventory = paths.map(path => ({ path }))
const { rotateForOpener, restoreOrChoose, receiptOwners, filterByAppearance, storedAppearance, episodeAppearance, waitsForAppearance } = vm.runInNewContext(
    fs.readFileSync(require.resolve('../Services/EpisodePlaylist.js'), 'utf8')
    + '\n({ rotateForOpener, restoreOrChoose, receiptOwners, filterByAppearance, storedAppearance, episodeAppearance, waitsForAppearance })')

function noDraw() { assert.fail('must not draw again') }

test('appearance admits the corresponding class and mixed, otherwise preserves the full ready pool', () => {
    const day = { daylight: 'day' }, night = { daylight: 'night' }, mixed = { daylight: 'mixed' }
    const pool = [night, { daylight: 'unknown' }, mixed, {}, day]
    assert.deepEqual(filterByAppearance(pool, 1), [night, mixed])
    assert.deepEqual(filterByAppearance(pool, 2), [mixed, day])
    for (const scheme of [0, -1, undefined]) assert.equal(filterByAppearance(pool, scheme), pool)
    const noMatch = [day, { daylight: 'unknown' }, {}]
    assert.equal(filterByAppearance(noMatch, 1), noMatch)
    assert.deepEqual(filterByAppearance([], 2), [])
})

test('only a first unsettled sample can delay publication; a retry uses the latched result', () => {
    assert.equal(storedAppearance(null), null)
    assert.equal(storedAppearance({ appearanceScheme: '1' }), null)
    assert.equal(storedAppearance({ appearanceScheme: 3 }), null)
    const oldRing = storedAppearance({ ring: [], failed: [] })
    assert.equal(oldRing, -1)
    assert.equal(waitsForAppearance(true, oldRing, false), false)
    assert.equal(episodeAppearance(true, oldRing, 1, true), -1)
    assert.equal(waitsForAppearance(false, null, false), false)
    assert.equal(waitsForAppearance(true, null, false), true)
    assert.equal(waitsForAppearance(true, null, true), false)
    assert.equal(episodeAppearance(false, null, 1, true), -1)
    assert.equal(episodeAppearance(true, null, 2, true), 2)
    assert.equal(episodeAppearance(true, null, 1, false), 0)
    for (const scheme of [0, 1, 2]) {
        const stored = storedAppearance({ appearanceScheme: scheme })
        assert.equal(waitsForAppearance(true, stored, false), false)
        assert.equal(episodeAppearance(true, stored, 2, true), scheme)
    }
})

test('every eligible index opens the unchanged ring', () => {
    for (const [index, expected] of [paths, ['/two', '/three', '/one'], ['/three', '/one', '/two']].entries()) {
        const ring = rotateForOpener(paths, count => {
            assert.equal(count, 3)
            return index
        })
        assert.deepEqual(ring, expected)
    }
    assert.deepEqual(rotateForOpener([], noDraw), [])
    assert.deepEqual(rotateForOpener(['/only'], noDraw), ['/only'])
})

test('respawn retains rotated order and failures while rejecting paths outside frozen enabled inventory', () => {
    const original = restoreOrChoose('', inventory, paths, () => 1)
    const restored = restoreOrChoose(JSON.stringify({ ring: original.ring, failed: ['/three', '/disabled'] }),
        [{ path: '/one' }, { path: '/three' }, { path: '/new' }], ['/one', '/three', '/new'], noDraw)
    assert.deepEqual(Array.from(restored.ring), ['/three', '/one'])
    assert.deepEqual(Array.from(restored.failed), ['/three'])
    assert.deepEqual(Array.from(restoreOrChoose('{"ring":[],"failed":[]}', inventory, paths, noDraw).ring), [])
    assert.deepEqual(restoreOrChoose('bad json', inventory, paths, () => 2).ring, ['/three', '/one', '/two'])
})

test('first empty deadline does not create a receipt that freezes an unresolved source out', () => {
    const incomplete = restoreOrChoose('', [], [], noDraw, ['folder'])
    assert.equal(incomplete.chosen, false)
    const resumed = restoreOrChoose('', inventory, paths, () => 1)
    assert.equal(resumed.chosen, true)
    assert.deepEqual(Array.from(resumed.playable), ['/two', '/three', '/one'])
    assert.equal(restoreOrChoose('', [], [], noDraw).chosen, true)
    assert.equal(restoreOrChoose('{"ring":[],"failed":[]}', [], [], noDraw, ['folder']).chosen, true)
})

test('a deadline preserves unresolved receipt paths without making them playable', () => {
    const pending = ['/slow/opener', '/slow/failed']
    const all = [{ path: pending[0], sourceKey: 'slow' }, { path: '/ready', sourceKey: 'ready' },
        { path: pending[1], sourceKey: 'slow' }, { path: '/removed', sourceKey: 'disabled' }]
    const original = restoreOrChoose('', all, all.map(clip => clip.path), () => 0, [])
    original.failed = [pending[1], '/removed']
    const current = [all[1], { path: '/new', sourceKey: 'ready' }]
    const partial = restoreOrChoose(JSON.stringify(original), current, ['/ready', '/new'], noDraw, ['slow'])
    assert.deepEqual(Array.from(partial.ring), [pending[0], '/ready', pending[1]])
    assert.deepEqual(Array.from(partial.failed), [pending[1]])
    assert.deepEqual(Array.from(partial.playable), ['/ready'])
    partial.owners = receiptOwners(partial.ring, partial.failed, partial.owners)
    assert.deepEqual({ ...partial.owners }, { [pending[0]]: 'slow', '/ready': 'ready', [pending[1]]: 'slow' })

    const recovered = restoreOrChoose(JSON.stringify(partial), all.slice(0, 3),
        [pending[0], '/ready', pending[1]], noDraw, [])
    assert.deepEqual(Array.from(recovered.playable), [pending[0], '/ready'])

    const gone = restoreOrChoose(JSON.stringify(partial), current, ['/ready', '/new'], noDraw, [])
    assert.deepEqual(Array.from(gone.ring), ['/ready'])
    assert.deepEqual(Array.from(gone.failed), [])
})
