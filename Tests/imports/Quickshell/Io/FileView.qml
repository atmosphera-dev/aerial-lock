import QtQml
import Quickshell

// Probe tests may record paths but don't perform I/O. Accidental use fails loudly.
QtObject {
    readonly property var shell: Quickshell
    property string path: ""
    property bool blockLoading: false
    property bool printErrors: false
    property bool atomicWrites: false
    signal loaded()
    signal loadFailed(int error)
    signal saveFailed(int err)
    onPathChanged: {
        if (shell.testFilePaths !== null)
            shell.testFilePaths.push(path)
        else
            throw new Error("File probing is outside the handoff test")
    }
    function text() { throw new Error("Unexpected FileView read") }
    function setText(value) { throw new Error("Unexpected FileView write") }
    function waitForJob() { throw new Error("Unexpected FileView wait") }
}
