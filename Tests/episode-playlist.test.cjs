const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const vm = require('node:vm')
const paths = ['/one', '/two', '/three']
const inventory = paths.map(path => ({ path }))
const { rotateForOpener, restoreOrChoose, receiptOwners } = vm.runInNewContext(
    fs.readFileSync(require.resolve('../Services/EpisodePlaylist.js'), 'utf8')
    + '\n({ rotateForOpener, restoreOrChoose, receiptOwners })')

function noDraw() { assert.fail('must not draw again') }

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
