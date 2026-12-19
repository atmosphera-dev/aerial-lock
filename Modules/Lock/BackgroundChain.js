.pragma library

const pictureSteps = Object.freeze(["still", "desktop", "image", "solid"])

function picturesFrom(start) {
    const index = pictureSteps.indexOf(start)
    return pictureSteps.slice(index < 0 ? pictureSteps.indexOf("desktop") : index)
}

function videoState(facts) {
    if (!facts.videoEnabled)
        return "off"
    if (facts.power === "battery" && facts.videoStillOnBattery)
        return facts.clipsReady ? "battery-stills" : "no-clips"
    if (facts.power === "battery" && !facts.videoOnBattery)
        return "battery"
    return facts.clipsReady ? "plays" : "no-clips"
}

function skipReason(kind, facts) {
    switch (kind) {
    case "still": return facts.stillReady ? "" : (facts.clipsReady ? (facts.localOnly ? "local-no-still" : "no-still") : "no-clips")
    case "desktop": return facts.wallpaperReady ? "" : "no-wallpaper"
    case "image": return facts.imageReady ? "" : (facts.imagePath ? "unreadable" : "no-image")
    default: return ""
    }
}

function previewVideoFacts(inventory) {
    const rows = []
    for (const key of Object.keys(inventory)) {
        for (const row of inventory[key]) rows.push(row)
    }
    rows.sort((a, b) => (b.completedAt ?? 0) - (a.completedAt ?? 0))
    return {clipsReady: rows.length > 0, localOnly: rows.length > 0 && rows.every(row => row.local === true),
        video: rows[0] || {}, still: rows.find(row => !!row.stillPath) || {}}
}

function nextPictureIndex(index, count, move) {
    if (move === "first") return 0
    if (move === "last") return count - 1
    return Math.max(0, Math.min(count - 1, index + (move === "next" ? 1 : -1)))
}

function resolve(facts) {
    const video = videoState(facts)
    const coverState = video === "plays" ? "until-video" : video === "battery-stills" ? "until-stills" : "shows"
    const candidates = picturesFrom(facts.start)
    let picture = ""
    const steps = pictureSteps.map(function(kind) {
        if (!candidates.includes(kind))
            return {kind, state: "not-used", reason: ""}
        if (picture)
            return {kind, state: "ready", reason: ""}
        const reason = skipReason(kind, facts)
        if (reason)
            return {kind, state: "skipped", reason}
        picture = kind
        return {kind, state: coverState, reason: ""}
    })
    return {video, steps, picture}
}
