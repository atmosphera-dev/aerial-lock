const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')

const schema = require('../Config/settings-schema.json')
const defaults = require('../Config/defaults.json')
const script = fs.readFileSync(path.join(__dirname, '../Modules/Lock/DetailsPlacement.js'), 'utf8')
const { detailsBlocks, detailsZone, placeDetails, anchoredDetails, fitsAnchoredDetails } = vm.runInNewContext(
    script.replace(/^\.pragma library\s*/, '') + '\nthis')

const placements = ['top-left', 'top-right', 'bottom-left', 'bottom-right', 'center']
const surface = { width: 800, height: 600, inset: 20, gap: 8 }
const block = { width: 240, minWidth: 120, height: 50 }

function bounds(rect) { return [rect.x, rect.y, rect.width, rect.height] }

function intersects(a, b) {
    return a.x < b.x + b.width && a.x + a.width > b.x
        && a.y < b.y + b.height && a.y + a.height > b.y
}

test('details placement is a validated five-way setting; legacy source remains', () => {
    const properties = schema.properties.lockScreen.properties.details.properties
    for (const key of ['name', 'caption']) {
        assert.deepEqual(properties[key].properties.position.enum, placements)
        assert.equal(properties[key].properties.show.type, 'boolean')
        assert.deepEqual(defaults.lockScreen.details[key], {show: true, position: key === 'name' ? 'bottom-left' : 'bottom-right'})
    }
    assert.equal(properties.placement, undefined)
    assert.equal(properties.captions, undefined)
    assert.equal(properties.source.type, 'boolean')
    assert.equal(defaults.lockScreen.details.source, false)
})

test('groups visible elements by position with name in the first block', () => {
    const enabled = {show: true, position: 'bottom-left'}
    function groups(name, caption, master = true) {
        return Array.from(detailsBlocks({enabled: master, name, caption}),
            block => [block.position, block.name, block.caption])
    }
    assert.deepEqual(groups(enabled, enabled), [['bottom-left', true, true]])
    assert.deepEqual(groups(enabled, {show: true, position: 'center'}),
        [['bottom-left', true, false], ['center', false, true]])
    assert.deepEqual(groups({show: false}, enabled), [['bottom-left', false, true]])
    assert.deepEqual(groups(enabled, {show: false}), [['bottom-left', true, false]])
    assert.deepEqual(groups({show: false}, {show: false}), [])
    assert.deepEqual(groups(enabled, enabled, false), [])
})

test('all placements meet the inset or literal center on a free surface', () => {
    const expected = [[20, 20], [540, 20], [20, 530], [540, 530], [280, 275]]
    for (const [i, placement] of placements.entries()) {
        const zone = detailsZone(surface, [], placement, block)
        assert.deepEqual(bounds(placeDetails(surface, zone, placement, block.height)),
            [...expected[i], 240, 50])
    }
    assert.deepEqual(bounds(detailsZone(surface, [], 'invalid', block)),
        bounds(detailsZone(surface, [], 'bottom-left', block)))
})

test('a full-width taskbar moves both bottom corners above its band', () => {
    const taskbar = { x: 0, y: 532, width: 800, height: 68 }
    for (const placement of ['bottom-left', 'bottom-right']) {
        const zone = detailsZone(surface, [taskbar], placement, block)
        const placed = placeDetails(surface, zone, placement, block.height)
        assert.equal(placed.y + placed.height, taskbar.y - surface.gap)
        assert.equal(placed.x, placement === 'bottom-left' ? 20 : 540)
    }
})

test('center uses the nearest clear center lane', () => {
    const clock = { x: 240, y: 230, width: 320, height: 110 }
    const zone = detailsZone(surface, [clock], 'center', block)
    const placed = placeDetails(surface, zone, 'center', block.height)
    assert.deepEqual(bounds(placed), [280, 348, 240, 50])
    assert.ok(!intersects(placed, clock))
})

test('corner reflows when the remaining width is narrower than preferred', () => {
    const auth = { x: 210, y: 120, width: 590, height: 480 }
    const zone = detailsZone(surface, [auth], 'bottom-left', block)
    assert.equal(zone.width, 182)
    const laidOut = placeDetails(surface, zone, 'bottom-left', 130)
    assert.deepEqual(bounds(laidOut), [20, 450, 182, 130])
    assert.ok(!intersects(laidOut, auth))
})

test('overlapping and offscreen reservations leave a deterministic bounded overflow area', () => {
    const occupied = [{ x: -50, y: -20, width: 350, height: 490 },
        { x: 190, y: 330, width: 260, height: 120 },
        { x: 0, y: 565, width: 800, height: 50 }]
    for (const placement of placements) {
        const zone = detailsZone(surface, occupied, placement, block)
        const reverse = detailsZone(surface, [...occupied].reverse(), placement, block)
        assert.deepEqual(bounds(zone), bounds(reverse))
        const placed = placeDetails(surface, zone, placement, 5000)
        assert.equal(placed.height, zone.height)
        assert.ok(placed.width > 0 && placed.height > 0)
        assert.ok(placed.x >= 20 && placed.x + placed.width <= 780)
        assert.ok(placed.y >= 20 && placed.y + placed.height <= 580)
        for (const obstacle of occupied)
            assert.ok(!intersects(placed, obstacle))
    }
})

test('falls back to the largest usable viewport, not a nearer thin gap', () => {
    const occupied = [{ x: 80, y: 20, width: 720, height: 500 }]
    const zone = detailsZone(surface, occupied, 'top-left', { ...block, height: 100 })
    assert.deepEqual(bounds(zone), [20, 528, 240, 52])
    assert.deepEqual(bounds(detailsZone(surface, [{ x: 0, y: 0, width: 800, height: 600 }],
        'center', block)), [0, 0, 0, 0])
})

test('an exact-height caption lane wins in the 500x400 review case', () => {
    const compact = {width: 500, height: 400, inset: 14, gap: 7}
    const reserved = [{x: 71, y: 0, width: 429, height: 364}]
    const caption = {...block, minLineHeight: 15}
    const zone = detailsZone(compact, reserved, 'bottom-left', caption)
    assert.deepEqual(bounds(zone), [14, 371, 240, 15])
    assert.deepEqual(bounds(placeDetails(compact, zone, 'bottom-left', 15)), [14, 371, 240, 15])
    assert.deepEqual(bounds(detailsZone(compact, reserved, 'bottom-left', {...caption, minLineHeight: 16})),
        [14, 14, 50, 372])
})

test('a narrow readable lane outranks a wide clipped lane at the requested corner', () => {
    const compact = {width: 500, height: 100, inset: 10, gap: 0}
    const reserved = [{x: 130, y: 30, width: 370, height: 70}]
    const caption = {...block, height: 12, minLineHeight: 32}
    assert.deepEqual(bounds(detailsZone(compact, reserved, 'top-right', caption)), [10, 10, 120, 80])
})

test('anchored viewport keeps its width item and fixed edge as lines grow', () => {
    const anchor = {x: 360, y: 250, height: 60, widthX: 300, width: 160}
    assert.deepEqual(bounds(anchoredDetails(anchor, 'above', 'center', 20, surface)), [300, 222, 160, 20])
    assert.deepEqual(bounds(anchoredDetails(anchor, 'above', 'center', 60, surface)), [300, 182, 160, 60])
    assert.deepEqual(bounds(anchoredDetails(anchor, 'below', 'left', 20, surface)), [360, 318, 160, 20])
    assert.deepEqual(bounds(anchoredDetails(anchor, 'below', 'left', 60, surface)), [360, 318, 160, 60])
    assert.deepEqual(bounds(anchoredDetails(anchor, 'above', 'center', 999, surface)), [300, 20, 160, 222])
    assert.deepEqual(bounds(anchoredDetails(anchor, 'below', 'left', 999, surface)), [360, 318, 160, 262])
})

test('anchor clips on the growth side and must have room for one padded line', () => {
    const anchor = {x: 300, y: 250, height: 60, widthX: 300, width: 160}
    const clock = {x: 220, y: 10, width: 100, height: 200}
    const card = {x: 420, y: 390, width: 150, height: 110}
    const above = anchoredDetails(anchor, 'above', 'center', 999, surface, [clock, card])
    const below = anchoredDetails(anchor, 'below', 'left', 999, surface, [clock, card])
    assert.deepEqual(bounds(above), [300, 218, 160, 24])
    assert.deepEqual(bounds(below), [300, 318, 160, 64])
    assert.equal(fitsAnchoredDetails(above, 24, 8), true)
    assert.equal(fitsAnchoredDetails(above, 25, 8), false)
    assert.equal(fitsAnchoredDetails({...above, width: 16}, 24, 8), false)
    const wheel = {x: 0, y: 0, width: 350, height: 600}
    assert.equal(fitsAnchoredDetails(anchoredDetails(anchor, 'below', 'left', 999, surface, [wheel]), 24, 8), false)
})
