const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')

const root = path.join(__dirname, '..')
const catalogue = require('../Themes/fonts/catalog.json')
const schema = require('../Config/settings-schema.json')
const script = fs.readFileSync(path.join(root, 'Modules/Lock/ClockFonts.js'), 'utf8')
const fonts = vm.createContext({})
vm.runInContext(script.replace(/^\.pragma library\s*/, ''), fonts)

test('the clock font schema and catalogue agree and all faces are bundled', () => {
    assert.equal(new Set(catalogue.map(entry => entry.family)).size, 16)
    assert.deepEqual(schema.properties.lockScreen.properties.clockFonts.additionalProperties.enum,
        ['', ...catalogue.map(entry => entry.family), 'Outfit', 'System font'])
    for (const entry of catalogue) {
        assert.ok(entry.weights.includes(entry.clockWeight))
        for (const weight of entry.weights)
            assert.ok(fs.existsSync(path.join(root, 'Themes/fonts', fonts.face(catalogue, entry.family, weight).file)))
    }
})

test('theme defaults and overrides are independent', () => {
    const overrides = { Macintosh: 'Inter', Enfield: 'unavailable' }
    assert.equal(fonts.resolve(overrides, 'Macintosh.qml', catalogue), 'Inter')
    assert.equal(fonts.resolve(overrides, 'Enfield.qml', catalogue), 'Orbitron')
    assert.equal(fonts.resolve(overrides, 'Clockwork.qml', catalogue), 'Outfit')
    assert.equal(fonts.resolve(overrides, 'MaterialYou.qml', catalogue), 'Google Sans')
    assert.equal(fonts.resolve(overrides, 'Windows7.qml', catalogue), '')
    assert.equal(fonts.resolve(overrides, '__proto__', catalogue), '')
})

test('the stable picker adds the theme-only defaults once, after the catalogue', () => {
    const expected = [...catalogue.map(entry => entry.family), 'Outfit', 'System font']
    assert.deepEqual(Array.from(fonts.fontTiles(catalogue)), expected)
    assert.equal(expected.filter(family => family === 'Bebas Neue').length, 1)
    assert.deepEqual(Array.from(fonts.fontTiles(catalogue, {Other: {family: 'Inter'}})), expected.slice(0, 16))
    assert.equal(fonts.fontTileSpecimen('Outfit', catalogue).theme, 'Clockwork')
    assert.equal(fonts.fontTileSpecimen('System font', catalogue).theme, 'Windows7')
    assert.equal(fonts.fontTileSpecimen('Inter', catalogue).weight, 600)
})

test('the selected tile follows the active theme choice or its default', () => {
    const choices = { Macintosh: 'Outfit', 'Clockwork.qml': 'System font', Enfield: 'unavailable' }
    for (const [id, family] of [['Macintosh', 'Bebas Neue'], ['Clockwork', 'Outfit'],
        ['Enfield', 'Orbitron'], ['MaterialYou', 'Google Sans'], ['Windows7', 'System font']]) {
        assert.equal(fonts.selectedFontTile(id + '.qml', {}, catalogue), family)
        assert.equal(fonts.savedFontTile(id + '.qml', family, catalogue), '')
    }
    assert.equal(fonts.selectedFontTile('Macintosh.qml', choices, catalogue), 'Outfit')
    assert.equal(fonts.selectedFontTile('Clockwork.qml', choices, catalogue), 'System font')
    assert.equal(fonts.selectedFontTile('Enfield.qml', choices, catalogue), 'Orbitron')
    assert.equal(fonts.savedFontTile('Macintosh.qml', 'Outfit', catalogue), 'Outfit')
    assert.equal(fonts.savedFontTile('Clockwork.qml', 'System font', catalogue), 'System font')
    assert.ok(fonts.themeClockFace('Macintosh.qml', 'Outfit', catalogue).file.endsWith('Outfit-Black.ttf'))
    assert.equal(fonts.themeClockFace('Clockwork.qml', 'System font', catalogue).fallback, '')
})

test('the effective face preserves each bundled default, including non-catalogue faces', () => {
    for (const [id, family, weight] of [
        ['Macintosh', 'Bebas Neue', 400], ['Enfield', 'Orbitron', 400],
        ['MaterialYou', 'Google Sans', 700], ['Clockwork', 'Outfit', 900],
    ]) {
        const face = fonts.themeClockFace(id + '.qml', '', catalogue)
        assert.equal(face.family, family)
        assert.equal(face.weight, weight)
        assert.ok(fs.existsSync(path.join(root, 'Themes/fonts', face.file)))
        assert.deepEqual(face, fonts.themeClockFace(id, '', []), 'same default without the catalogue')
    }
    const windows = fonts.themeClockFace('Windows7.qml', 'unavailable', catalogue)
    assert.equal(windows.family, 'Segoe UI, Ubuntu, sans-serif')
    assert.equal(windows.weight, 600)
    assert.equal(windows.file, '')
    assert.equal(fonts.installedFamily(windows.fallback, ['Ubuntu', 'Segoe UI']), 'Segoe UI')
    assert.equal(fonts.installedFamily(windows.fallback, ['Ubuntu']), 'Ubuntu')
    assert.equal(fonts.installedFamily(windows.fallback, ['Barlow Condensed']), 'sans-serif')
    assert.equal(fonts.themeClockFace('__proto__', '', catalogue).family, 'sans-serif')
})

test('picker options use the same per-theme face, weight and axes as the lock', () => {
    const overrides = { Macintosh: 'Barlow Condensed', 'Enfield.qml': 'Inter', Clockwork: '' }
    assert.equal(fonts.choiceForTheme(overrides, 'Enfield.qml'), 'Inter')
    assert.equal(fonts.choiceForTheme(overrides, 'Clockwork.qml'), '')
    assert.equal(fonts.choiceForTheme(overrides, '__proto__'), '')
    const mac = fonts.themeClockFace('Macintosh.qml', fonts.choiceForTheme(overrides, 'Macintosh.qml'), catalogue)
    assert.equal(mac.family, 'Barlow Condensed')
    assert.equal(mac.style, 'Regular')
    assert.equal(fonts.themeClockFace('Enfield.qml', 'Inter', catalogue).axes.wght, 300)
    assert.equal(fonts.themeClockFace('Windows7.qml', 'Inter', catalogue).axes.wght, 600)
})

test('static faces use the snapped style and variable faces use wght', () => {
    assert.equal(fonts.snapWeight(550, [400, 700]), 400)
    assert.equal(fonts.face(catalogue, 'Barlow Condensed', 700).style, 'Bold')
    assert.equal(fonts.face(catalogue, 'Barlow Condensed', 700).file, 'barlowcondensed/BarlowCondensed-Bold.ttf')
    assert.equal(fonts.face(catalogue, 'Orbitron', 300).axes.wght, 400)
})
