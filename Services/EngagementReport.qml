import QtQuick
import Quickshell
import Quickshell.Io

// Reports this locker's actual engagement to the supervisor that launched it.
// The supervisor owns the channel (a private Unix socket it accepts only from
// this process) and passes its path in AERIAL_LOCK_ENGAGEMENT_SOCKET; without
// one (an unsupervised development run) nothing is reported.
//
// Protocol: while `secure` — the compositor's ext-session-lock `locked`
// confirmation — holds, keep one connection open after sending "locked\n".
// Only a PAM-authorized protocol release sends "unlocked\n". Every other
// loss of secure state closes the connection without an unlock report.
Scope {
    id: root

    required property string path
    required property bool secure
    property bool authenticatedUnlock: false
    property var transportOverride: null
    readonly property bool settled: _settled
    signal releaseRequested()
    property bool warnedUnknownCommand: false

    property bool _requested: false
    property bool _lockedSent: false
    property bool _unlockedSent: false
    property bool _closed: false
    property bool _settled: true
    readonly property var _transport: transportOverride ?? channel
    readonly property bool transportConnected: !!_transport && _transport.connected

    function closeReport() {
        root._closed = true
        root._settled = true
    }

    function updateReport() {
        if (root._closed || root._unlockedSent)
            return
        if (root.secure) {
            if (root.path.length > 0)
                root._requested = true
        } else if (root._requested) {
            if (root.transportConnected && root._lockedSent && root.authenticatedUnlock) {
                root._settled = false
                root._transport.write("unlocked\n")
                root._transport.flush()
                root._unlockedSent = true
                Qt.callLater(root.closeReport)
            } else {
                root.closeReport()
            }
        }
    }

    function observeConnection() {
        if (root._closed)
            return
        if (!root.transportConnected) {
            if (root._lockedSent)
                root.closeReport()
        } else if (root.secure && !root._lockedSent) {
            root._lockedSent = true
            root._transport.write("locked\n")
            root._transport.flush()
        }
    }

    Component.onCompleted: updateReport()
    onSecureChanged: updateReport()
    onPathChanged: updateReport()
    onTransportConnectedChanged: observeConnection()

    function readCommand(line) {
        if (line === "release") {
            root.releaseRequested()
        } else if (!root.warnedUnknownCommand) {
            root.warnedUnknownCommand = true
            console.warn("EngagementReport: ignored an unknown supervisor command")
        }
    }

    Socket {
        id: channel
        objectName: "engagementReportChannel"
        path: root.path
        connected: root.transportOverride === null && root._requested && !root._closed
        parser: SplitParser {
            objectName: "engagementReportParser"
            onRead: line => root.readCommand(line)
        }
    }

    Binding {
        target: root.transportOverride
        property: "connected"
        value: root._requested && !root._closed
        when: root.transportOverride !== null
    }
}
