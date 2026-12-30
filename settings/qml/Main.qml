import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts
import QtQuick.Templates as T
import AerialLock.Settings
import "Controls" as VF

C.ApplicationWindow {
    id: root
    required property SettingsController controller
    property int page: SettingsController.OverviewPage
    readonly property string intervalText: controller.controls["acquisition.checkIntervalSeconds"].choices[
        controller.controls["acquisition.checkIntervalSeconds"].selected]?.label ?? ""
    readonly property var destinations: [
        {index: SettingsController.OverviewPage, key: "overview", title: "Overview", glyph: "house"},
        {index: SettingsController.SourcesPage, key: "sources", title: "Sources", glyph: "layers"},
        {index: SettingsController.DownloadsPage, key: "downloads", title: "Downloads", glyph: "download"},
        {index: SettingsController.LockPage, key: "lock", title: "Lock screen", glyph: "lock"},
        {index: SettingsController.ActivityPage, key: "activity", title: "Activity", glyph: "history"},
        {index: SettingsController.AboutPage, key: "about", title: "About", glyph: "info"}
    ]
    readonly property bool connected: controller.panel === "settings"
    readonly property bool configurationBlocked: controller.panel === "diagnostic"
    readonly property bool connecting: controller.panel === "connecting"
    readonly property int presentedPage: connected || page === SettingsController.AboutPage ? page : SettingsController.OverviewPage
    readonly property bool compact: width < VF.Viewfinder.compactWidth
    signal closeAccepted()
    width: 920; height: 760
    minimumWidth: 640; minimumHeight: 480
    title: "Aerial"
    color: VF.Viewfinder.bg
    onActiveChanged: if (active) root.controller.refreshMonitorSleep()
    onClosing: close => {
        close.accepted = root.controller.requestWindowClose()
        if (close.accepted) root.closeAccepted()
    }
    function select(key: string): void {
        if (key === "app") {
            page = SettingsController.OverviewPage
            Qt.callLater(overview.openAppPanel)
            return
        }
        const destination = destinations.find(entry => entry.key === key)
        if (destination) page = destination.index
    }
    function escapeClosesWindow(openPopups: var): bool {
        return openPopups.length === 0
    }

    Shortcut {
        sequences: [StandardKey.Close, "Ctrl+W"]
        // Qt's WindowShortcut matcher blocks this shortcut behind an item
        // popup. Keep it scoped to the active window while allowing discard.
        context: Qt.ApplicationShortcut
        enabled: root.active
        autoRepeat: false
        onActivated: root.close()
        // On Linux StandardKey.Close already includes Ctrl+W. Qt registers
        // both bindings and emits one ambiguous activation for that key.
        onActivatedAmbiguously: root.close()
    }
    Shortcut {
        sequence: "Escape"
        autoRepeat: false
        enabled: root.escapeClosesWindow(layout.openPopups)
        onActivated: root.close()
    }

    ColumnLayout {
        id: layout
        // Qt puts each open item popup in the overlay as a Page; dimmers
        // are separate items. A tool tip is not an Escape-dismissable surface.
        readonly property Item toolTipPage: C.ToolTip.toolTip?.contentItem?.parent ?? null
        readonly property var openPopups: Array.from(C.Overlay.overlay?.visibleChildren ?? [])
            .filter(item => item instanceof T.Page && item !== layout.toolTipPage
                && item.contentItem?.Accessible.role !== Accessible.ToolTip)
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            VF.Rail {
                objectName: "settingsRail"
                Layout.fillHeight: true
                compact: root.compact || root.height < 640
                pages: root.connected ? root.destinations : root.destinations.filter(row => row.key === "overview" || row.key === "about")
                currentPage: root.presentedPage
                reconnecting: root.controller.reconnecting
                logo: Qt.resolvedUrl("../assets/icons/64.png")
                onSelected: page => root.page = page
                onCloseRequested: root.close()
            }
            Item {
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumWidth: 0
                ViewOverview {
                    id: overview
                    objectName: "overviewPage"
                    anchors.fill: parent
                    compact: root.compact
                    controller: root.controller
                    visible: root.presentedPage === SettingsController.OverviewPage
                    recoveryContent: serviceRecovery
                    onOpenActivity: root.page = SettingsController.ActivityPage
                }
                ViewSources { objectName: "sourcesPage"; anchors.fill: parent; compact: root.compact; controller: root.controller; visible: root.connected && root.page === SettingsController.SourcesPage }
                ViewDownloads { objectName: "downloadsPage"; anchors.fill: parent; compact: root.compact; controller: root.controller; visible: root.connected && root.page === SettingsController.DownloadsPage }
                ViewLockScreen { objectName: "lockPage"; anchors.fill: parent; compact: root.compact; controller: root.controller; visible: root.connected && root.page === SettingsController.LockPage }
                ViewActivity { objectName: "activityPage"; anchors.fill: parent; compact: root.compact; controller: root.controller; visible: root.connected && root.page === SettingsController.ActivityPage }
                ViewAbout { objectName: "aboutPage"; anchors.fill: parent; compact: root.compact; controller: root.controller; visible: root.page === SettingsController.AboutPage }
                Component {
                    id: serviceRecovery
                    ColumnLayout {
                    spacing: 16
                    VF.Readout {
                        Layout.fillWidth: true; font.pixelSize: 40
                        text: root.connecting ? "Connecting" : root.configurationBlocked ? "Settings need attention" : "The aerial service isn't available"
                    }
                    VF.Panel {
                        Layout.fillWidth: true; visible: !root.connecting
                        implicitHeight: recovery.implicitHeight + 32
                        ColumnLayout {
                            id: recovery
                            anchors.fill: parent; anchors.margins: 16; spacing: 10
                             VF.Txt {
                                 objectName: "serviceRecoveryInstructions"
                                 Layout.fillWidth: true
                                 Layout.minimumWidth: 0
                                 visible: root.configurationBlocked
                                 text: "Fix the settings file, then try again. The file is left unchanged."
                                 wrapMode: Text.Wrap
                                 elide: Text.ElideNone
                                 maximumLineCount: 2147483647
                             }
                            Text {
                                Layout.fillWidth: true; text: root.controller.diagnostic; wrapMode: Text.Wrap
                                textFormat: Text.PlainText; color: VF.Viewfinder.ink2; font.family: VF.Viewfinder.bodyFamily; font.pixelSize: 15
                            }
                             VF.Txt {
                                 objectName: "serviceRecoveryError"
                                 Layout.fillWidth: true
                                 Layout.minimumWidth: 0
                                 visible: text.length > 0
                                 text: root.controller.systemd.error
                                 color: VF.Viewfinder.ink2
                                 wrapMode: Text.Wrap
                                 elide: Text.ElideNone
                                 maximumLineCount: 2147483647
                             }
                            RowLayout {
                                Layout.fillWidth: true
                                VF.Button { objectName: "connectionRetry"; text: "Try again"; kind: "primary"; glyph: "rotate-ccw"; onClicked: root.controller.dispatchAction("retry-service") }
                                VF.Button {
                                    objectName: "recoverySecondary"
                                    text: root.controller.canStartService ? "Start service" : ""
                                    glyph: "play"; visible: text.length > 0
                                    onClicked: root.controller.dispatchAction("start-service")
                                }
                            }
                        }
                    }
                    }
                }
            }
        }
        VF.Txt { objectName: "portalError"; Layout.fillWidth: true; Layout.margins: 8; visible: text.length > 0; text: root.controller.portal.error; color: VF.Viewfinder.ink2 }
    }
    VF.Drawer {
        id: idleDialog
        objectName: "idleDialog"
        title: "Turn on automatic locking?"
        VF.Txt { Layout.fillWidth: true; text: "Start aerial-idle now and at future logins." }
        VF.Txt { Layout.fillWidth: true; text: "Your inactivity and sleep settings will apply." }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            VF.Button { text: "Cancel"; onClicked: idleDialog.close() }
            VF.Button { objectName: "idle-turn-on"; text: "Turn on"; kind: "primary"; onClicked: { root.controller.confirmIdleEnable(); idleDialog.close() } }
        }
    }
    VF.Drawer {
        id: discardDialog
        objectName: "discardDialog"
        title: "Discard unsaved changes?"
        VF.Txt { Layout.fillWidth: true; text: "Closing Aerial discards changes that haven't been saved." }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            VF.Button { text: "Cancel"; onClicked: discardDialog.close() }
            VF.Button { objectName: "discardEdits"; text: "Discard"; kind: "destructive"; glyph: "trash-2"; onClicked: root.controller.confirmDiscardAndQuit() }
        }
    }
    Connections {
        target: root.controller
        function onPageRequested(key: string): void { root.select(key) }
        function onIdleConfirmationRequested(): void { idleDialog.open() }
        function onDiscardConfirmationRequested(): void { discardDialog.open() }
    }
}
