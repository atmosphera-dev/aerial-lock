.pragma library

function fieldVisible(facts) {
    return Boolean(facts && (facts.textLength > 0 || facts.composing))
}
