.pragma library

function clamp(value, low, high) {
    return Math.min(Math.max(value, low), high)
}

function distanceSquared(dx, dy) {
    return dx * dx + dy * dy
}

function detailsBlocks(details) {
    if (!details.enabled) return []
    const name = details.name.show
    const caption = details.caption.show
    const namePosition = details.name.position
    const captionPosition = details.caption.position
    if (name && caption && namePosition === captionPosition)
        return [{position: namePosition, name: true, caption: true}]
    const blocks = []
    if (name) blocks.push({position: namePosition, name: true, caption: false})
    if (caption) blocks.push({position: captionPosition, name: false, caption: true})
    return blocks
}

// All coordinates are in logical surface pixels. Reserve an inset around
// the surface and a gap around each occupied rectangle. The only candidates
// needed have Y edges at the inset or at a reservation edge; between each
// pair, the union of their blocked X intervals yields the free lanes.
function detailsZone(surface, occupied, placement, blockSize) {
    const empty = {x: 0, y: 0, width: 0, height: 0}
    const inset = Math.max(0, surface.inset ?? 0)
    const gap = Math.max(0, surface.gap ?? 0)
    const left = inset, right = surface.width - inset
    const top = inset, bottom = surface.height - inset
    if (right <= left || bottom <= top || !(blockSize.width > 0))
        return empty

    const edges = [top, bottom]
    const blocked = []
    for (const rect of occupied) {
        if (!(rect.width > 0 && rect.height > 0))
            continue
        const x1 = Math.max(left, rect.x - gap)
        const x2 = Math.min(right, rect.x + rect.width + gap)
        const y1 = Math.max(top, rect.y - gap)
        const y2 = Math.min(bottom, rect.y + rect.height + gap)
        if (x2 > x1 && y2 > y1) {
            blocked.push({x1, x2, y1, y2})
            edges.push(y1, y2)
        }
    }
    const yEdges = Array.from(new Set(edges)).sort((a, b) => a - b)
    blocked.sort((a, b) => a.x1 - b.x1 || a.x2 - b.x2)

    const minWidth = Math.min(blockSize.width, Math.max(1, blockSize.minWidth ?? blockSize.width))
    const minHeight = Math.max(1, blockSize.height)
    const minLineHeight = blockSize.minLineHeight ?? 0
    const centered = placement === "center"
    const fromRight = placement === "top-right" || placement === "bottom-right"
    const fromTop = placement === "top-left" || placement === "top-right"

    let best = empty, bestFit = -1, bestDistance = Infinity
    let bestReadable = false
    function consider(x1, x2, y, height) {
        const width = Math.min(blockSize.width, x2 - x1)
        if (width <= 0)
            return
        const x = centered ? clamp((surface.width - width) / 2, x1, x2 - width)
            : fromRight ? x2 - width : x1
        const candidate = {x, y, width, height}
        const block = placeDetails(surface, candidate, placement, minHeight)
        const distance = centered
            ? distanceSquared(block.x + width / 2 - surface.width / 2,
                block.y + block.height / 2 - surface.height / 2)
            : distanceSquared(fromRight ? right - x - width : x - left,
                fromTop ? y - top : bottom - y - height)
        // A full line wins before comparing preferred block fit, distance, and area.
        const readable = minLineHeight > 0 && height >= minLineHeight && width >= minWidth
        if (bestReadable && !readable)
            return
        const fit = Math.min(1, width / minWidth, height / minHeight)
        if (readable !== bestReadable || fit > bestFit || (fit === bestFit && (distance < bestDistance
                || (distance === bestDistance && width * height > best.width * best.height)))) {
            best = candidate
            bestReadable = readable
            bestFit = fit
            bestDistance = distance
        }
    }

    for (let i = 0; i < yEdges.length - 1; ++i) {
        const y1 = yEdges[i]
        for (let j = i + 1; j < yEdges.length; ++j) {
            const y2 = yEdges[j]
            let x = left
            for (const obstacle of blocked) {
                if (obstacle.y1 >= y2 || obstacle.y2 <= y1)
                    continue
                if (obstacle.x1 > x)
                    consider(x, obstacle.x1, y1, y2 - y1)
                x = Math.max(x, obstacle.x2)
            }
            consider(x, right, y1, y2 - y1)
        }
    }
    return best
}

// Called after wrapping at the zone width. The viewport can scroll when
// contentHeight exceeds it, but must never extend out of its clear lane.
function placeDetails(surface, zone, placement, contentHeight) {
    const height = Math.min(zone.height, Math.max(0, contentHeight))
    const y = placement === "center"
        ? clamp((surface.height - height) / 2, zone.y, zone.y + zone.height - height)
        : placement === "top-left" || placement === "top-right" ? zone.y : zone.y + zone.height - height
    return {x: zone.x, y, width: zone.width, height}
}

// The anchor fixes one vertical edge. Reservations can only shorten the
// viewport on its growth side; they cannot push that edge or widen the lane.
function anchoredDetails(anchorRect, side, align, contentHeight, surface, occupied = []) {
    const {width} = anchorRect
    const x = align === "center" ? anchorRect.widthX : anchorRect.x
    const above = side === "above"
    const inset = surface.inset
    const gap = surface.gap
    const edge = above ? anchorRect.y - gap : anchorRect.y + anchorRect.height + gap
    let available = above ? edge - inset : surface.height - inset - edge
    if (x < inset || x + width > surface.width - inset || edge < inset || edge > surface.height - inset)
        available = 0
    for (const rect of occupied) {
        if (rect.width <= 0 || rect.height <= 0 || rect.x - gap >= x + width || rect.x + rect.width + gap <= x)
            continue
        if (above && rect.y - gap < edge)
            available = Math.min(available, edge - (rect.y + rect.height + gap))
        else if (!above && rect.y + rect.height + gap > edge)
            available = Math.min(available, rect.y - gap - edge)
    }
    const height = Math.max(0, Math.min(contentHeight, available))
    return {x, y: above ? edge - height : edge, width, height}
}

function fitsAnchoredDetails(zone, paddedLineHeight, padding) {
    return !!zone && zone.width > padding * 2 && zone.height >= paddedLineHeight
}
