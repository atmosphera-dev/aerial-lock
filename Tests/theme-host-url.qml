import QtQuick
import Quickshell as QS
import "../Services" as Services
import "../Modules/Lock" as LockModule

Item {
    id: root
    required property var content
    required property string profile
    required property string filename
    width: 640
    height: 480
    property alias host: themeHost
    readonly property var shell: QS.Quickshell
    Services.LockContext { id: fixtureContext }
    LockModule.ThemeHost {
        id: themeHost
        width: 640
        height: 480
        visible: false
        context: fixtureContext
        configDir: root.profile
        effectiveTheme: root.filename
        logger: Services.Logger
        localFileUrl: path => root.content.localFileUrl(path)
        promptGraceClock: Timer { interval: 60000 }
    }
    function begin() {
        root.shell.testFilePaths = []
        themeHost.allowLoading = true
        // Only the FileView probe is stubbed. Selection, native URL conversion,
        // asynchronous Loader, candidate creation and handoff are production.
        themeHost.loadCandidate()
    }
    function promote(item) {
        const model = fixtureContext.auth.input
        if (model.themeWriter >= 0)
            model.releaseWriter(model.themeWriter)
        return item.claim()
    }
}
