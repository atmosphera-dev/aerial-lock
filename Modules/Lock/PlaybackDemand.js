function playbackDemand({released, terminalFailure, power, videoState = "plays"}) {
    if (released || terminalFailure || videoState !== "plays")
        return "stop"
    return power === "off" ? "pause" : "play"
}

function playerActive(demand, loaded, waitingForStill) {
    return demand !== "stop" && (loaded || !waitingForStill)
}

function handoffOffset(items, still) {
    const first = items[0]
    return first?.kind === "file" && first.path === still?.clip
        && Number.isFinite(still.time) && still.time > 0 ? still.time : 0
}
