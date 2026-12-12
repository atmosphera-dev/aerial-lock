// Execute the production selection owner; only local file/recency I/O is faked.
const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const source = fs.readFileSync(path.join(__dirname, '../Services/SourceCache.qml'), 'utf8')
const methods = source.match(/^    function .*?^    }/gms).join('\n')
const episodeSource = fs.readFileSync(require.resolve('../Services/EpisodePlaylist.js'), 'utf8')
const themeSource = fs.readFileSync(require.resolve('../Services/ThemeSelection.js'), 'utf8')

function owner(lastPlayed, available = ['/last', '/other']) {
    const state = { playlist: [], resolved: true }
    const context = vm.createContext({
        internal: state, _failedPaths: [], _appearanceScheme: -1, _lastPlayedPath: lastPlayed,
        _inventory: [{ path: '/last', cached: true }, { path: '/other', cached: true }],
        managed: { available: p => available.includes(p), reportPlayback() {}, savePlaybackReceipt() {} },
    })
    context.root = context
    context.EpisodePlaylist = vm.runInContext(episodeSource
        + '\n({ restoreOrChoose, receiptOwners, parseReceipt, storedAppearance, waitsForAppearance, episodeAppearance, filterByAppearance })', context)
    context.ThemeSelection = vm.runInContext(themeSource + '\n({ selectPlaylist })', context)
    vm.runInContext(methods, context)
    return context
}
function startEpisode(content, ring) {
    content._episode = content.EpisodePlaylist.restoreOrChoose('', content._inventory, ring, () => 0)
    content._failedPaths = content._episode.failed
}
const paths = value => Array.from(value, item => item.path)

test('firstStill takes the first ready receipt in playlist order', () => {
    const content = owner('')
    const receipt = {path: '/still.jpg', clip: '/other', time: 0.3}
    const queried = []
    content.managed.stillFor = path => { queried.push(path); return path === '/other' ? receipt : {} }
    assert.equal(content.firstStill([{path: '/last'}, {path: '/other'}, {path: '/unused'}]), receipt)
    assert.deepEqual(queried, ['/last', '/other'])
    assert.equal(content.firstStill([{path: '/last'}]).path, undefined)
})

function publication({ enabled = true, scheme = 1, ready = true, receipt = '', pending = false, draws = 0 } = {}) {
    const context = owner('')
    const bySource = {
        valid: [
            { path: '/day-mountain', daylight: 'day', matchText: 'Mountain' },
            { path: '/night-sea', daylight: 'night', matchText: 'Sea' },
            { path: '/mixed-mountain', daylight: 'mixed', matchText: 'Mountain' },
            { path: '/gone', daylight: 'night', matchText: 'Mountain' },
        ],
        disabled: [{ path: '/disabled', daylight: 'night', matchText: 'Mountain' }],
    }
    Object.assign(context, {
        _begun: false, cacheBase: '', stateBase: '', topics: ['mountain'],
        config: { data: { lockScreen: { matchDesktopAppearance: enabled } } },
        sources: context.enabledSources([{ id: 'valid' }, { id: 'local' }, { id: 'disabled', enabled: false }]),
        deadline: { start() {}, stop() {} },
        appearance: { scheme, ready, starts: 0, start() { this.starts++ } },
        Logger: { d() {}, w() {} },
    })
    context.internal.resolved = false
    Object.assign(context.managed, {
        freeze() {}, scanVideos() {}, lastPlayedPath: '/local', inventoryReady: !pending,
        sourceReady: () => !pending,
        videosFor: id => id === 'local' ? [{ path: '/local', matchText: 'Lake' }]
            : (bySource[id] || []).map(clip => ({ ...clip, cached: true })),
        forSource: id => !pending && bySource[id] ? bySource[id] : [],
        available: p => p !== '/gone', playbackReceipt: () => receipt,
        playbackStartIndex: count => {
            assert.ok(draws-- > 0, 'must not draw again on retry')
            return count - 1
        },
        savePlaybackReceipt(ring, failed, owners, appearanceScheme, chosen) {
            const kept = appearanceScheme >= 0 ? { appearanceScheme } : {}
            context.saved = JSON.stringify(chosen ? { ...kept, ring, failed, owners } : kept)
        },
    })
    return context
}

test('empty/exhausted playlist uses last played before another cached clip', () => {
    const content = owner('/last')
    content._inventory = [{ path: '/other', cached: true }, { path: '/last', cached: true }]
    assert.deepEqual(paths(content.fallbackPlaylist()), ['/last'])
})

test('gone last played uses another available cached clip', () => {
    const content = owner('/last', ['/other'])
    assert.deepEqual(paths(content.fallbackPlaylist()), ['/other'])
})

test('no available cached clip leaves the existing solid surface', () => {
    const content = owner('/last', [])
    assert.deepEqual(paths(content.fallbackPlaylist()), [])
})

test('content failure exhausts preferred paths, then last played and other cache', () => {
    const content = owner('/last', ['/preferred', '/last', '/other'])
    content._inventory.unshift({ path: '/preferred' })
    startEpisode(content, ['/preferred'])
    content.playbackFailed('/preferred')
    assert.deepEqual(paths(content.internal.playlist), ['/last'])
    content.playbackFailed('/last')
    assert.deepEqual(paths(content.internal.playlist), ['/other'])
    content.playbackFailed('/other')
    assert.deepEqual(paths(content.internal.playlist), [])
    content.playbackFailed('/other')
    assert.deepEqual(paths(content.internal.playlist), [], 'failed paths never retry in this episode')
})

test('failed opener advances in the rotated ring and records the failure', () => {
    const content = owner('', ['/last', '/other', '/third'])
    content._inventory.push({ path: '/third' })
    startEpisode(content, ['/other', '/third', '/last'])
    let receipts = 0
    content.managed.savePlaybackReceipt = (ring, failed) => {
        receipts++
        assert.deepEqual(Array.from(ring), ['/other', '/third', '/last'])
        assert.deepEqual(Array.from(failed), ['/other'])
    }
    content.playbackFailed('/other')
    content.playbackFailed('/other')
    assert.equal(receipts, 1)
    assert.deepEqual(paths(content.internal.playlist), ['/third', '/last'])
})

test('an unresolved first selection does not write an episode receipt', () => {
    const content = owner('')
    content._episode = content.EpisodePlaylist.restoreOrChoose('', [], [], () => assert.fail('unexpected draw'), ['folder'])
    content.managed.savePlaybackReceipt = () => assert.fail('unexpected receipt')
    content.saveEpisode()
})

test('last played cannot escape the frozen configured-source inventory', () => {
    const content = owner('/removed')
    assert.deepEqual(paths(content.fallbackPlaylist()), ['/last'])
    content._inventory = []
    assert.deepEqual(paths(content.fallbackPlaylist()), [])
})

test('last frame updates in-episode recency without changing the frozen pool', () => {
    const content = owner('/last')
    content.reportPlayback('/other')
    assert.deepEqual(paths(content.fallbackPlaylist()), ['/other'])
})

test('source selection excludes all disabled types before inventory and metadata indexing', () => {
    const content = owner('/disabled')
    const input = ['apple', 'community', 'folder', 'file'].flatMap(type => [
        { type, id: type + '-off', enabled: false }, { type, id: type + '-on', enabled: true }, { type, id: type + '-old' },
    ])
    const selected = content.enabledSources(input)
    assert.deepEqual(Array.from(selected, item => item.id), input.filter(item => item.enabled !== false).map(item => item.id))
    assert.equal(input.length, 12, 'selection never removes configured ownership')
    content._inventory = [] // all-off is not missing/empty configuration inheritance
    assert.deepEqual(paths(content.fallbackPlaylist()), [])
})

test('appearance precedes theme topics; ready unknowns join recovery after all matches fail', () => {
    const content = publication()
    content.begin()
    assert.deepEqual(paths(content.internal.playlist), ['/mixed-mountain'])
    content.playbackFailed('/mixed-mountain')
    assert.deepEqual(paths(content.internal.playlist), ['/night-sea'])
    content.playbackFailed('/night-sea')
    assert.deepEqual(paths(content.internal.playlist), ['/day-mountain', '/local'])
    const retry = publication({ scheme: 2, receipt: content.saved })
    retry.begin()
    assert.equal(retry.appearance.starts, 0)
    assert.deepEqual(paths(retry.internal.playlist), ['/day-mountain', '/local'])
    assert.deepEqual(JSON.parse(retry.saved).ring, ['/mixed-mountain'])
    assert.deepEqual(JSON.parse(retry.saved).failed, ['/mixed-mountain', '/night-sea'])
    assert.equal(JSON.parse(retry.saved).appearanceScheme, 1)
})

test('a dark scheme with only day and local clips ready keeps the normal topic choice', () => {
    const content = publication()
    content.managed.available = p => p === '/day-mountain' || p === '/local'
    content.begin()
    assert.deepEqual(paths(content.internal.playlist), ['/day-mountain'])
    content.playbackFailed('/day-mountain')
    assert.deepEqual(paths(content.internal.playlist), ['/local'])
})

test('inventory can wait for a portal sample, but not beyond the existing publication deadline', () => {
    const content = publication({ ready: false, draws: 1 })
    content.begin()
    assert.equal(content.appearance.starts, 1)
    assert.equal(content.internal.resolved, false)
    content.publish(true)
    const order = ['/mixed-mountain', '/day-mountain']
    assert.deepEqual(paths(content.internal.playlist), order)
    assert.equal(JSON.parse(content.saved).appearanceScheme, 0)
    content.appearance.ready = true
    content.checkAllDone()
    assert.deepEqual(paths(content.internal.playlist), order)
    const retry = publication({ scheme: 2, receipt: content.saved })
    retry.begin()
    assert.equal(retry.appearance.starts, 0)
    assert.deepEqual(paths(retry.internal.playlist), order)
    assert.equal(JSON.parse(retry.saved).appearanceScheme, 0)
    const next = publication({ ready: false })
    next.begin()
    next.appearance.ready = true
    next.checkAllDone()
    assert.deepEqual(paths(next.internal.playlist), ['/mixed-mountain'])
})

test('a deadline with no resolved sources latches appearance without freezing an empty ring', () => {
    const content = publication({ pending: true, ready: false })
    content.begin()
    content.publish(true)
    assert.deepEqual(JSON.parse(content.saved), { appearanceScheme: 0 })
    const retry = publication({ receipt: content.saved, draws: 1 })
    retry.begin()
    assert.equal(retry.appearance.starts, 0)
    assert.deepEqual(paths(retry.internal.playlist), ['/mixed-mountain', '/day-mountain'])
})

test('when off, no portal read or widened fallback changes the legacy behavior', () => {
    const content = publication({ enabled: false, ready: false, draws: 1 })
    content.begin()
    assert.equal(content.appearance.starts, 0)
    assert.deepEqual(paths(content.internal.playlist), ['/mixed-mountain', '/day-mountain'])
    content.playbackFailed('/mixed-mountain')
    content.playbackFailed('/day-mountain')
    assert.deepEqual(paths(content.internal.playlist), ['/local'])
    assert.equal(Object.hasOwn(JSON.parse(content.saved), 'appearanceScheme'), false)
})
