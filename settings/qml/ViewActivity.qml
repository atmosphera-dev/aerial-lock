pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import AerialLock.Settings
import "Controls" as VF

ViewPage {
    id: root
    required property SettingsController controller
    property string filter: ""
    property var feed: ({})
    readonly property string activityError: controller.viewfinder.activityError ?? ""
    readonly property var filters: compact ? ["", "download", "problem"] : ["", "download", "check", "cleanup", "problem"]
    readonly property var labels: compact ? ["All", "Downloads", "Problems"] : ["All", "Downloads", "Checks", "Clean-ups", "Problems"]

    function refresh(): void { if (controller) feed = controller.activity(filter) }
    onFilterChanged: refresh()
    onFiltersChanged: { if (!filters.includes(filter)) filter = "" }
    Component.onCompleted: refresh()
    Connections { target: root.controller; function onChanged() { root.refresh() } }
    onNearEnd: if (controller.activityMore) controller.loadMoreActivity()

    RowLayout {
        Layout.fillWidth: true
        VF.Readout { Layout.fillWidth: true; text: "Activity"; font.pixelSize: 40 }
        VF.Dial {
            objectName: "activityFilter"
            visible: root.controller.activityAvailable
            Layout.maximumWidth: root.width * 0.65
            choices: root.labels
            currentIndex: root.filters.indexOf(root.filter)
            onSelected: index => root.filter = root.filters[index]
        }
    }

    ViewReadouts {
        Layout.fillWidth: true
        visible: root.controller.activityAvailable
        digitSize: root.compact ? 28 : 34
        values: [{value: root.feed.downloads, label: "downloaded today"}, {value: root.feed.checks, label: "checks today"},
            {value: root.feed.problems, label: "need attention", ink: VF.Viewfinder.rec},
            {value: (root.feed.freed ?? "") + " " + (root.feed.freedUnit ?? ""), label: "freed this week"}]
    }
    VF.SettingRow {
        objectName: "activityRestartNotice"
        Layout.fillWidth: true
        visible: !root.controller.activityAvailable
        title: "Restart the service to see activity"
        glyph: "history"
        divider: false
        VF.Button { objectName: "activityRestartAction"; text: "Restart"; enabled: root.controller.about.canRestart ?? false; glyph: "rotate-ccw"; onClicked: root.controller.dispatchAction("restart-service") }
    }
    VF.Txt { Layout.fillWidth: true; visible: root.controller.activityAvailable && !root.activityError && (root.feed.groups?.length ?? 0) === 0; text: "No activity to show."; color: VF.Viewfinder.ink2 }
    Repeater {
        model: root.feed.groups ?? []
        ColumnLayout {
            required property var modelData
            id: group
            Layout.fillWidth: true
            spacing: 6
            VF.Readout { Layout.fillWidth: true; text: group.modelData.label; color: VF.Viewfinder.ink2; font.pixelSize: 20 }
            VF.Panel {
                Layout.fillWidth: true
                implicitHeight: body.implicitHeight + 12
                ColumnLayout {
                    id: body
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 16
                    anchors.topMargin: 6
                    anchors.bottomMargin: 6
                    spacing: 0
                    Repeater {
                        model: group.modelData.rows
                        ViewActivityRow {
                            required property int index
                            required property var modelData
                            Layout.fillWidth: true
                            record: modelData
                            viewport: root.contentItem as Flickable
                            expandable: true
                            divider: index + 1 < group.modelData.rows.length
                            onActionRequested: (action, scope) => root.controller.performOutcomeAction(action, scope)
                        }
                    }
                }
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: root.controller.activityAvailable
        VF.Txt { Layout.fillWidth: true; text: root.activityError; color: VF.Viewfinder.rec }
        VF.Button { visible: root.controller.activityMore; text: "Load more"; small: true; onClicked: root.controller.loadMoreActivity() }
        VF.Button { objectName: "retryViewActivity"; visible: root.controller.activityRetry; text: "Retry"; glyph: "rotate-ccw"; small: true; onClicked: root.controller.retryActivity() }
        VF.Button { objectName: "clearViewActivity"; text: "Clear activity"; glyph: "trash-2"; small: true; enabled: !root.controller.viewfinder.clearingActivity; onClicked: confirm.open() }
    }
    VF.Drawer {
        id: confirm
        objectName: "clearActivityConfirmation"
        title: "Clear activity?"
        VF.Txt { Layout.fillWidth: true; text: "Downloaded videos stay on this device." }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            VF.Button { text: "Cancel"; onClicked: confirm.close() }
            VF.Button {
                objectName: "confirmClearActivity"
                text: "Clear activity"; kind: "destructive"; glyph: "trash-2"
                onClicked: { root.controller.clearActivity(); confirm.close() }
            }
        }
    }
}
