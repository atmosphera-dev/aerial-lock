function playbackDemand({released, terminalFailure, power}) {
    if (released || terminalFailure)
        return "stop"
    return power === "off" ? "pause" : "play"
}
