function playbackDemand({released, terminalFailure, power, videoState = "plays"}) {
    if (released || terminalFailure || videoState !== "plays")
        return "stop"
    return power === "off" ? "pause" : "play"
}

function playerActive(demand, loaded, waitingForStill) {
    return demand !== "stop" && (loaded || !waitingForStill)
}

// Whether the lock draws its panel, clock and carets. Only an exact "off"
// reading may hide them, and never before the user can get them back.
function panelPresented({power, inputSinceOff, settled, composing}) {
    return power !== "off" || inputSinceOff || !settled || composing
}

function handoffOffset(items, still) {
    const first = items[0]
    return first?.kind === "file" && first.path === still?.clip
        && Number.isFinite(still.time) && still.time > 0 ? still.time : 0
}
