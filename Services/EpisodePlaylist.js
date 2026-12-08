// The episode owns the order, not any individual mpv player. The draw takes
// the pool size and is injected so rotation is testable without a PRNG.
function rotateForOpener(paths, drawIndex) {
    var start = paths.length > 1 ? drawIndex(paths.length) : 0
    return paths.slice(start).concat(paths.slice(0, start))
}

function parseReceipt(saved) {
    try { return JSON.parse(saved) } catch (error) { return null }
}

function hasRing(receipt) {
    return receipt && Array.isArray(receipt.ring) && Array.isArray(receipt.failed)
}

function storedAppearance(receipt) {
    const scheme = receipt ? receipt.appearanceScheme : undefined
    if (scheme === 0 || scheme === 1 || scheme === 2) return scheme
    return hasRing(receipt) ? -1 : null
}

function waitsForAppearance(enabled, storedScheme, ready) {
    return enabled && storedScheme === null && !ready
}

function episodeAppearance(enabled, storedScheme, scheme, ready) {
    if (storedScheme !== null) return storedScheme
    return enabled ? (ready ? scheme : 0) : -1
}

function filterByAppearance(entries, scheme) {
    const preferred = scheme === 1 ? "night" : scheme === 2 ? "day" : ""
    if (!preferred) return entries
    const matches = entries.filter(clip => clip.daylight === preferred || clip.daylight === "mixed")
    return matches.length ? matches : entries
}

function restoreOrChoose(saved, inventory, playable, drawIndex, unresolved = []) {
    const receipt = parseReceipt(saved)
    const owners = Object.create(null)
    for (const clip of inventory)
        owners[clip.path] = clip.sourceKey || ""
    if (!hasRing(receipt)) {
        const ring = rotateForOpener(playable, drawIndex)
        return { ring, failed: [], owners, playable: ring, chosen: ring.length > 0 || unresolved.length === 0 }
    }

    // A pending scan can preserve previously recorded membership, never
    // create eligibility on its own. A path must appear in this inventory
    // before a player may try it, even if the file is readable on disk.
    const pending = new Set(unresolved)
    const ready = new Set(inventory.map(function (clip) { return clip.path }))
    function stillEnabled(path) {
        if (ready.has(path)) return true
        const owner = receipt.owners && receipt.owners[path]
        if (!pending.has(owner)) return false
        owners[path] = owner
        return true
    }
    const ring = receipt.ring.filter(stillEnabled)
    const failed = receipt.failed.filter(stillEnabled)
    const failedSet = new Set(failed)
    return { ring, failed, owners, chosen: true, playable: ring.filter(function (path) { return ready.has(path) && !failedSet.has(path) }) }
}

function receiptOwners(ring, failed, owners) {
    const kept = Object.create(null)
    for (const path of ring.concat(failed))
        if (owners[path]) kept[path] = owners[path]
    return kept
}
