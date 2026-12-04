// The episode owns the order, not any individual mpv player. The draw takes
// the pool size and is injected so rotation is testable without a PRNG.
function rotateForOpener(paths, drawIndex) {
    var start = paths.length > 1 ? drawIndex(paths.length) : 0
    return paths.slice(start).concat(paths.slice(0, start))
}

function restoreOrChoose(saved, inventory, playable, drawIndex, unresolved = []) {
    let receipt = null
    try { receipt = JSON.parse(saved) } catch (error) { /* Missing or invalid receipt. */ }
    const owners = Object.create(null)
    for (const clip of inventory)
        owners[clip.path] = clip.sourceKey || ""
    if (!receipt || !Array.isArray(receipt.ring) || !Array.isArray(receipt.failed)) {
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
