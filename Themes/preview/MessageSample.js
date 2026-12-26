.pragma library

function sampleState(message) {
    if (!String(message?.text ?? "").trim())
        return {draft: "", passwordRejected: false}
    const mode = message.show ?? "always"
    return {
        draft: mode === "typing" || mode === "with-field" ? "sample" : "",
        passwordRejected: mode === "after-failure"
    }
}
