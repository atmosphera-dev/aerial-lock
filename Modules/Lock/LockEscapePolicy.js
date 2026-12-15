function escapePressAction(facts) {
    if (facts.composing || facts.confirming || facts.busy || facts.isAutoRepeat || facts.modifiers !== 0)
        return "ignore"
    return facts.hasText ? "clear" : "arm-sleep"
}

function escapeReleaseAction(facts) {
    return facts.armed && !facts.composing && !facts.confirming && !facts.busy && !facts.hasText
        ? "sleep" : "none"
}
