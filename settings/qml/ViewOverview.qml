pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import AerialLock.Settings
import "Controls" as VF

ViewPage {
    id: root
    required property SettingsController controller
    property Component recoveryContent
    readonly property bool connected: controller.panel === "settings"
    readonly property var appFacts: controller.about
    readonly property var tray: controller.tray
    signal openActivity()
    readonly property var facts: controller.statusModel.facts
    readonly property var view: controller.viewfinder
    readonly property var applied: controller.controls
    readonly property var newest: view.newest ?? ({})
    readonly property bool downloading: facts.downloading ?? false
    readonly property string primary: facts.primaryActionId ?? ""
    readonly property bool outcomeAction: (facts.outcomeAction ?? "") !== ""
    readonly property var recent: view.recent ?? []
    readonly property string activityError: controller.activityAvailable ? view.activityError ?? "" : ""

    function openAppPanel(): void {
        const flick = contentItem as Flickable
        if (flick) flick.contentY = Math.max(0, flick.contentHeight - flick.height)
    }

    VF.Panel {
        objectName: "decoderWarningBanner"
        visible: root.controller.decoderWarning
        Layout.fillWidth: true
        implicitHeight: warningContent.implicitHeight + 2 * warningContent.anchors.margins
        border.color: VF.Viewfinder.amber

        RowLayout {
            id: warningContent
            anchors.fill: parent
            anchors.margins: 16
            spacing: 12

            VF.Icon {
                objectName: "decoderWarningIcon"
                glyph: "circle-alert"
                color: VF.Viewfinder.amber
                Layout.alignment: Qt.AlignTop
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 4

                VF.Txt {
                    objectName: "decoderWarningTitle"
                    Layout.fillWidth: true
                    weight: Font.DemiBold
                    text: qsTr("Video is decoded in software")
                }
                VF.Txt {
                    objectName: "decoderWarningDetail"
                    Layout.fillWidth: true
                    text: qsTr("The last lock screen playback used the CPU to decode video. That means more heat, fan noise and battery use. Installing your GPU's VA-API driver (for example intel-media-driver or mesa-va-drivers) usually enables hardware decoding.")
                    color: VF.Viewfinder.ink2
                    font.pixelSize: 13
                    wrapMode: Text.WordWrap
                    elide: Text.ElideNone
                    maximumLineCount: 2147483647
                }
                VF.SaveError { objectName: "decoderDismissalError"; text: root.controller.decoderWarningError }
                VF.Button {
                    objectName: "dismissDecoderWarning"
                    Layout.alignment: Qt.AlignRight
                    kind: "quiet"
                    small: true
                    text: qsTr("Dismiss")
                    onClicked: root.controller.dismissDecodeWarning()
                }
            }
        }
    }

    Loader {
        objectName: "servicePanel"
        sourceComponent: root.recoveryContent
        visible: !root.connected && item !== null
        Layout.fillWidth: true
    }

    VF.ViewfinderFrame {
        objectName: "viewfinderHero"
        visible: root.connected
        Layout.fillWidth: true
        Layout.preferredHeight: root.compact ? 190 : 300
        source: root.newest.poster ?? ""
        RowLayout {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: quality.left
            anchors.rightMargin: 8
            spacing: 10
            Rectangle { objectName: "viewfinderLed"; implicitWidth: 10; implicitHeight: 10; radius: 5; color: root.downloading ? VF.Viewfinder.rec : VF.Viewfinder.ok }
            VF.Readout {
                objectName: "viewfinderStatus"
                Layout.fillWidth: true; text: root.facts.headline ?? ""; color: "white"; font.pixelSize: 20
                Accessible.description: root.downloading ? root.facts.source ?? "" : ""
            }
        }
        Rectangle {
            id: quality
            anchors.top: parent.top
            anchors.right: parent.right
            width: qualityText.implicitWidth + 18
            height: 28
            radius: 6
            color: "transparent"
            border.color: "#ccffffff"
            VF.Readout { id: qualityText; anchors.centerIn: parent; text: root.applied["acquisition.automatic.allowedResolutions"]?.on ? "4K" : "1080p"; color: "white"; font.pixelSize: 16 }
        }
        RowLayout {
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: 12
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.alignment: Qt.AlignBottom
                spacing: 0
                VF.Txt {
                    Layout.fillWidth: true; color: "#e6ffffff"; font.pixelSize: 13
                    text: root.newest.name ? "Newest video, from " + root.newest.sourceName
                        : root.downloading ? "The picture appears when this download finishes" : "Drawn art until the first video arrives"
                }
                VF.Readout {
                    objectName: "viewfinderHeroTitle"
                    Layout.fillWidth: true; color: "white"; font.pixelSize: root.compact ? 36 : 56
                    text: root.newest.name || (root.downloading ? root.view.transferTitle : "Your aerials start here")
                }
            }
            ColumnLayout {
                objectName: "viewfinderProgress"
                visible: root.downloading && root.facts.progressKnown
                Layout.preferredWidth: root.compact ? 96 : 240
                Layout.alignment: Qt.AlignBottom
                spacing: 4
                VF.Readout { objectName: "viewfinderPercent"; Layout.fillWidth: true; horizontalAlignment: Text.AlignRight; text: root.view.percent ?? ""; color: "white"; font.pixelSize: root.compact ? 28 : 40 }
                VF.TickMeter { objectName: "viewfinderTicks"; Layout.fillWidth: true; ticks: root.compact ? 16 : 44; fraction: root.facts.progress ?? 0 }
            }
        }
    }
    ViewReadouts {
        objectName: "viewfinderReadouts"
        visible: root.connected
        Layout.fillWidth: true
        digitSize: root.compact ? 34 : 44
        Accessible.description: root.view.storage?.storageDescription ?? ""
        values: [
            {value: root.view.ready, label: "videos ready"},
            {value: root.view.nextCheck, label: "next check"},
            {value: root.facts.usageKnown ? root.view.stored : "", label: root.facts.usageKnown ? "of " + root.view.limit + " used" : "usage unavailable"}
        ].concat(root.compact ? [] : [{value: root.view.rate || "0", label: root.view.rateLabel}])
    }
    GridLayout {
        visible: root.connected
        Layout.fillWidth: true
        columns: root.compact ? 1 : 2
        columnSpacing: 16
        rowSpacing: 16
        VF.Panel {
            Layout.fillWidth: true
            Layout.preferredWidth: 300
            Layout.fillHeight: true
            implicitHeight: shutterLane.implicitHeight + 40
            ColumnLayout {
                id: shutterLane
                anchors.fill: parent
                anchors.margins: 20
                spacing: 13
                VF.Shutter {
                    objectName: "viewDownload"
                    Layout.fillWidth: true
                    text: root.downloading ? "Stop download" : root.primary === "fetch-videos" ? "Download now" : root.facts.primaryActionLabel ?? "Download now"
                    detail: root.downloading ? root.view.transferSize : root.outcomeAction ? root.facts.detail : root.view.downloadFrom
                    stopping: root.downloading
                    enabled: root.primary !== "" && (root.outcomeAction || root.controller.cache.actionReason.length === 0)
                    Accessible.description: root.outcomeAction ? detail : root.controller.cache.actionReason || detail
                    onClicked: root.controller.dispatchAction(root.primary)
                }
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: VF.Viewfinder.line }
                RowLayout {
                    Layout.fillWidth: true
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        VF.Txt { Layout.fillWidth: true; text: "Automatic downloads"; weight: Font.DemiBold }
                        VF.Txt { Layout.fillWidth: true; text: "Next check " + (root.view.nextCheck ?? ""); color: VF.Viewfinder.ink2; font.pixelSize: 13 }
                    }
                    VF.Switch {
                        objectName: "viewAutomatic"
                        Accessible.name: "Automatic downloads"
                        checked: root.applied.automatic?.on ?? false
                        enabled: root.controller.panel === "settings"
                        onToggled: root.controller.edit("automatic", checked)
                    }
                }
                VF.Txt {
                    objectName: "overviewDownloadObservation"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: root.controller.downloadObservation
                    color: VF.Viewfinder.ink2
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    maximumLineCount: 2147483647
                }
            }
        }
        VF.Panel {
            Layout.fillWidth: true
            Layout.preferredWidth: 452
            Layout.fillHeight: true
            implicitHeight: historyLane.implicitHeight + 24
            ColumnLayout {
                id: historyLane
                anchors.fill: parent
                anchors.margins: 14
                spacing: 0
                RowLayout {
                    Layout.fillWidth: true
                    VF.Readout { Layout.fillWidth: true; text: "Recent activity" }
                    VF.Button { objectName: "openViewActivity"; kind: "quiet"; small: true; glyph: "history"; text: "Open Activity"; onClicked: root.openActivity() }
                }
                VF.Txt { Layout.fillWidth: true; visible: root.recent.length === 0 && !root.activityError; text: root.controller.activityAvailable ? "Nothing yet. Downloads and checks appear here." : "Restart the service to see activity"; color: VF.Viewfinder.ink2 }
                Repeater {
                    model: root.recent
                    ViewActivityRow {
                        required property int index
                        required property var modelData
                        Layout.fillWidth: true
                        record: modelData
                        viewport: root.contentItem as Flickable
                        divider: index + 1 < root.recent.length
                        onActionRequested: (action, scope) => root.controller.performOutcomeAction(action, scope)
                    }
                }
                VF.Txt { Layout.fillWidth: true; visible: root.activityError !== ""; text: root.activityError; color: VF.Viewfinder.rec }
                Item { Layout.fillHeight: true }
            }
        }
    }
    VF.Panel {
        objectName: "overviewAppPanel"
        Layout.fillWidth: true
        implicitHeight: appRows.implicitHeight + 32
        ColumnLayout {
            id: appRows
            anchors.fill: parent
            anchors.margins: 16
            spacing: 0
            VF.Readout { Layout.fillWidth: true; text: qsTr("App"); font.pixelSize: 26 }
            VF.SettingRow {
                Layout.fillWidth: true
                title: qsTr("Show in the tray"); glyph: "monitor"
                detail: root.tray.error || root.tray.note || qsTr("Status and quick actions in the panel, from login")
                VF.Switch {
                    objectName: "overview-tray"
                    Accessible.name: qsTr("Show tray icon")
                    enabled: !root.tray.pending && (root.tray.available || checked)
                    checked: root.tray.on || root.tray.persistent
                    onToggled: {
                        const requested = checked
                        checked = Qt.binding(() => root.tray.on || root.tray.persistent)
                        root.controller.showTray(requested)
                    }
                }
            }
            VF.SettingRow {
                Layout.fillWidth: true
                title: qsTr("Formats"); detail: root.controller.formats.summary ?? ""; glyph: "clock"
                VF.Button { objectName: "openFormats"; text: qsTr("Change"); glyph: "sliders-horizontal"; enabled: root.connected; small: true; onClicked: formatsDrawer.open() }
            }
            VF.SettingRow {
                Layout.fillWidth: true
                title: qsTr("Settings folder"); detail: root.appFacts.errors?.config || root.appFacts.config || qsTr("Path unavailable"); glyph: "folder"
                VF.Button { objectName: "overview-config"; text: qsTr("Open folder"); glyph: "external-link"; small: true; enabled: !!root.appFacts.config; onClicked: root.controller.dispatchAction("open-settings-folder") }
            }
            VF.SettingRow {
                Layout.fillWidth: true
                title: root.appFacts.serviceState ?? qsTr("Service unavailable")
                detail: root.appFacts.restartError || root.appFacts.serviceNote || root.appFacts.release || ""
                glyph: "circle-check"; divider: false
                VF.Button {
                    objectName: "overviewRestart"
                    text: root.appFacts.restarting ? qsTr("Restarting...") : qsTr("Restart service"); glyph: "rotate-ccw"; small: true
                    enabled: !!root.appFacts.canRestart && !root.appFacts.restarting && !root.appFacts.restartReason
                    onClicked: root.controller.dispatchAction("restart-service")
                }
            }
        }
    }
    ViewFormats { id: formatsDrawer; objectName: "viewFormatsDrawer"; controller: root.controller }
}
