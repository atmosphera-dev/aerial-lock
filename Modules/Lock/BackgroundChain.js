.pragma library

const pictureSteps = Object.freeze(["still", "desktop", "image", "solid"])

function picturesFrom(start) {
    const index = pictureSteps.indexOf(start)
    return pictureSteps.slice(index < 0 ? pictureSteps.indexOf("desktop") : index)
}

function videoState(facts) {
    if (!facts.videoEnabled)
        return "off"
    if (facts.power === "battery" && !facts.videoOnBattery)
        return "battery"
    return facts.clipsReady ? "plays" : "no-clips"
}

function skipReason(kind, facts) {
    switch (kind) {
    case "still": return facts.stillReady ? "" : (facts.clipsReady ? "no-still" : "no-clips")
    case "desktop": return facts.wallpaperReady ? "" : "no-wallpaper"
    case "image": return facts.imageReady ? "" : (facts.imagePath ? "unreadable" : "no-image")
    default: return ""
    }
}

function resolve(facts) {
    const video = videoState(facts)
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
        return {kind, state: video === "plays" ? "until-video" : "shows", reason: ""}
    })
    return {video, steps, picture}
}
