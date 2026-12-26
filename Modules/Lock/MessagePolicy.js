.pragma library

function displayText(text) {
    return String(text ?? "").replace(/\s+$/, "")
}

function reserved(facts) {
    return displayText(facts.text).length > 0 && facts.show !== "off"
}

function shown(facts) {
    if (!reserved(facts))
        return false
    switch (facts.show) {
    case "with-field": return Boolean(facts.fieldVisible)
    case "typing": return facts.textLength > 0 || Boolean(facts.composing)
    case "after-failure": return Boolean(facts.passwordRejected)
    default: return true
    }
}
