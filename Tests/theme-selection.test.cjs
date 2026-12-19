// Pure-unit tests for Services/ThemeSelection.js (d40 plan §6 row 10).
// Runs with plain node: node --test Tests/theme-selection.test.cjs
const test = require('node:test')
const assert = require('node:assert')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')

const src = fs.readFileSync(path.join(__dirname, '../Services/ThemeSelection.js'), 'utf8')
globalThis.eval(src)
const { chooseEpisodeTheme, normalizeWords, selectPlaylist } = globalThis

const themes = ['Additional.qml', 'Clockwork.qml', 'Custom.qml', 'Enfield.qml', 'Macintosh.qml', 'MaterialYou.qml',
    'Minimal.qml', 'Windows7.qml']
const fonts = fs.readFileSync(require.resolve('../Modules/Lock/ClockFonts.js'), 'utf8').replace(/^\.pragma library/, '')

test('Minimal has no clock font picker, with or without a filename suffix', () => {
    const themeHasClock = vm.runInNewContext(fonts + '\nthemeHasClock')
    assert.equal(themeHasClock('Minimal'), false)
    assert.equal(themeHasClock('Minimal.qml'), false)
    for (const theme of themes.filter(name => name !== 'Minimal.qml'))
        assert.equal(themeHasClock(theme), true)
})

test('episode theme gives the seeded draw all bundled and user candidates', () => {
    let calls = 0
    for (const [i, theme] of themes.entries()) {
        assert.equal(chooseEpisodeTheme(themes, '', count => {
            assert.equal(count, themes.length)
            calls++
            return i
        }), theme)
    }
    assert.equal(calls, themes.length)
})

test('episode theme reuses a valid receipt; new episodes and invalid receipts draw', () => {
    const failDraw = () => assert.fail('must not draw')
    assert.equal(chooseEpisodeTheme(themes, 'Custom.qml', failDraw), 'Custom.qml')
    assert.equal(chooseEpisodeTheme([], 'Enfield.qml', failDraw), '')
    assert.equal(chooseEpisodeTheme(themes, 'Removed.qml', count => count - 1), 'Windows7.qml')
    assert.equal(chooseEpisodeTheme(['Windows7.qml'], 'Enfield.qml', () => 0), 'Windows7.qml')
    assert.equal(chooseEpisodeTheme(themes, '', () => 0), 'Additional.qml')
})

test('the lock latches the episode theme and projects its clock face and loaded topics', () => {
    const lock = fs.readFileSync(require.resolve('../Modules/Lock/Lock.qml'), 'utf8')
    const overrides = { Macintosh: 'Rubik', Enfield: 'Inter' }
    const clockFontCatalogue = JSON.parse(fs.readFileSync(require.resolve('../Themes/fonts/catalog.json'), 'utf8'))
    let draws = 0, writes = 0, begins = 0
    const state = vm.createContext({
        locked: true, themeTopicsSet: false, sessionLock: { secure: true },
        config: { configDir: '/profile', data: { randomTheme: true, theme: 'Macintosh.qml', lockScreen: { clockFonts: overrides } } },
        clockFontCatalogue, episodeTheme: { chosen: false },
        get effectiveTheme() { return this.episodeTheme.name },
        Math: Object.assign(Object.create(Math), { random: () => { draws++; return 0.5 } }),
        ThemeSelection: { chooseEpisodeTheme },
        Quickshell: { shellDir: '/bundle', screens: [{ height: 1440 }, { height: 1080 }] },
        episodeContent: {
            storedEpisodeTheme: () => '',
            playbackStartIndex: count => { assert.equal(count, themes.length); return 3 },
            episodeThemeCandidates: (bundle, config) => {
                assert.equal(bundle, '/bundle')
                assert.equal(config, '/profile')
                return themes
            },
            saveEpisodeTheme: theme => { writes++; assert.equal(theme, 'Enfield.qml') },
        },
        sourceCache: { begin() { begins++ } },
        companion: { ensureContent(_bundle, _profile, height, topics) {
            assert.equal(height, 1440)
            assert.deepEqual(topics, ['mountain', 'mountains'])
        } },
    })
    state.root = state
    state.ClockFontLogic = vm.runInNewContext(fonts + '\n({ resolve })')
    vm.runInContext(['chooseTheme', 'clockFontFamily', 'publishThemeTopics'].map(name =>
        lock.match(new RegExp(`^    function ${name}\\(\\)(?:: \\w+)? \\{.*?^    }`, 'ms'))[0]
            .replace(/\(\): \w+/, '()')).join('\n'), state)
    state.chooseTheme()
    assert.equal(state.effectiveTheme, 'Enfield.qml')
    assert.equal(state.clockFontFamily(), 'Inter')
    // Simulate the one ThemeHost loading that theme before inventory starts.
    const source = fs.readFileSync(require.resolve('../Themes/Enfield.qml'), 'utf8')
    state.themeHost = { settled: true, preferredTopics: JSON.parse(source.match(/preferredTopics: (\[.*\])/)[1]) }
    state.publishThemeTopics()
    state.chooseTheme()
    state.publishThemeTopics()
    assert.deepEqual(state.sourceCache.topics, ['mountain', 'mountains'])
    assert.deepEqual([draws, writes, begins], [0, 1, 1])

    state.episodeTheme = { chosen: false }
    state.Math.random = () => 0
    state.chooseTheme()
    assert.equal(state.effectiveTheme, 'Enfield.qml', 'replacement has the same episode seed but no receipt')

    state.episodeTheme = { chosen: false }
    state.config.data.randomTheme = false
    state.episodeContent.storedEpisodeTheme = () => assert.fail('fixed mode never reads the theme receipt')
    state.chooseTheme()
    assert.equal(state.effectiveTheme, 'Macintosh.qml')
    assert.equal(state.clockFontFamily(), 'Rubik')
    assert.deepEqual([draws, writes], [0, 2])
})

const inv = [
    { path: '/cache/alps-mountain-range.mp4', matchText: 'Alps Mountain Range' },
    { path: '/cache/city-night.mp4', matchText: 'City Night' },
    { path: '/local/Snowy-Mountain.mp4', matchText: 'Snowy-Mountain' },  // local: filename stem
    { path: '/local/sunset.mp4', matchText: 'sunset' },
]

test('normalizeWords: lowercase, split non-alnum, drop empties', () => {
    assert.deepStrictEqual(normalizeWords('Alps Mountain Range'), ['alps', 'mountain', 'range'])
    assert.deepStrictEqual(normalizeWords('Snowy-Mountain'), ['snowy', 'mountain'])
    assert.deepStrictEqual(normalizeWords(''), [])
    assert.deepStrictEqual(normalizeWords(null), [])
    assert.deepStrictEqual(normalizeWords(42), [])
})

test('matches whole words only — no substring accidents', () => {
    // "mountain" topic must not match "mountainous"; "sun" must not match "sunset"
    const out = selectPlaylist([
        { path: '/a/mountainous.mp4', matchText: 'mountainous' },
        { path: '/a/sunset.mp4', matchText: 'sunset' },
    ], ['mountain', 'sun'])
    assert.deepStrictEqual(out, ['/a/mountainous.mp4', '/a/sunset.mp4'], 'no match → full pool')
})

test('topic matches case-insensitively in labels and filenames', () => {
    const out = selectPlaylist(inv, ['MOUNTAIN'])
    assert.deepStrictEqual(out, ['/cache/alps-mountain-range.mp4', '/local/Snowy-Mountain.mp4'])
})

test('OR semantics: any declared topic matches', () => {
    const out = selectPlaylist(inv, ['city', 'mountain'])
    assert.deepStrictEqual(out, ['/cache/alps-mountain-range.mp4', '/cache/city-night.mp4', '/local/Snowy-Mountain.mp4'])
})

test('empty topics → full pool, original order', () => {
    const out = selectPlaylist(inv, [])
    assert.deepStrictEqual(out, inv.map(i => i.path))
})

test('no matches → full pool, original order', () => {
    const out = selectPlaylist(inv, ['desert'])
    assert.deepStrictEqual(out, inv.map(i => i.path))
})

test('non-string topics are ignored; wrong types → no preference', () => {
    assert.deepStrictEqual(selectPlaylist(inv, null), inv.map(i => i.path))
    assert.deepStrictEqual(selectPlaylist(inv, [42, {}]), inv.map(i => i.path))
})

test('selection is stable: matching preserves inventory order', () => {
    const inv2 = [
        { path: '/c1.mp4', matchText: 'mountain' },
        { path: '/a1.mp4', matchText: 'city' },
        { path: '/b1.mp4', matchText: 'mountain' },
    ]
    assert.deepStrictEqual(selectPlaylist(inv2, ['mountain']), ['/c1.mp4', '/b1.mp4'])
})
