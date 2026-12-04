import QtQuick
import QtQuick.Layouts
import InterActive
import InterActive.Components
import InterActive.Foundation as IA

PageScaffold {
    id: root
    required property var facts
    required property var notices
    required property var activity
    property string actionReason: ""
    signal actionRequested(string actionId, string sourceId)
    title: "Overview"

    function revealTitle(item: Item): void {
        const top = item.mapToItem(viewport.contentItem, 0, 0).y;
        if (top < viewport.contentY)
            viewport.contentY = top;
        else if (top + item.height > viewport.contentY + viewport.height)
            viewport.contentY = top + item.height - viewport.height;
    }

    function activityContext(event: var): string {
        const time = event.count > 1 ? event.count + " times, latest " + event.time : event.time;
        return [event.source, event.outcome, time].filter(part => !!part).join(" - ");
    }

    function activityColumns(rowWidth: real, actionWidth: real, gap: real): int {
        return actionWidth > 0 && actionWidth + gap > rowWidth / 2 ? 1 : 2;
    }
    Repeater {
        model: root.notices
        IAStatusBanner {
            required property var modelData
            objectName: "notice-" + modelData.id
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            title: modelData.title
            message: modelData.actionReason ? modelData.message + "\n" + modelData.actionReason : modelData.message
            validation: modelData.severity === "error" ? IA.Presentation.Invalid
                : modelData.severity === "warning" ? IA.Presentation.Warning : IA.Presentation.None
            iconSource: Qt.resolvedUrl("icons/alert.svg")
            actionText: modelData.actionReason ? "" : modelData.actionLabel
            onActionRequested: root.actionRequested(modelData.actionId, modelData.sourceId)
        }
    }
    StatusHeader {
        objectName: "overviewStatus"
        Layout.fillWidth: true
        facts: root.facts
        actionReason: ["fetch-videos", "stop-download"].includes(facts.primaryActionId) ? root.actionReason : ""
        onTitleFocused: item => root.revealTitle(item)
        onActionRequested: actionId => root.actionRequested(actionId, "")
    }
    SettingsSection {
        objectName: "overviewVideos"
        Layout.fillWidth: true
        title: "Videos"
        SettingRow {
            label: "Ready to play"
            IALabel { objectName: "overviewReady"; text: root.facts.readyCountText }
        }
        SettingRow {
            label: "Next check"
            IALabel { objectName: "overviewNextCheck"; text: root.facts.nextCheckText }
        }
        SettingRow {
            label: "Storage"
            description: root.facts.storageDescription
            StorageMeter { objectName: "overviewStorage"; facts: root.facts }
        }
    }
    SettingsSection {
        Layout.fillWidth: true
        title: "Recent activity"
        objectName: "overviewActivity"
        SettingRow {
            visible: root.activity.length === 0
            label: "No recent activity"
            description: "Downloads and source checks will appear here."
        }
        Repeater {
            model: root.activity
            Rectangle {
                id: row
                required property var modelData
                objectName: "activity-" + modelData.path
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                implicitHeight: Math.max(layout.implicitHeight + 2 * IA.Appearance.metrics.spacingS + 2, 46)
                color: IA.Appearance.colors.content
                GridLayout {
                    id: layout
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    // Keep the same stacked layout when the action would leave
                    // less than half the row for the title and its context.
                    columns: root.activityColumns(width, action.visible ? action.implicitWidth : 0, columnSpacing)
                    columnSpacing: IA.Appearance.metrics.spacingL
                    rowSpacing: IA.Appearance.metrics.spacingXS
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: IA.Appearance.metrics.spacingXS
                        ActivityTitle {
                            id: titleLabel
                            objectName: "activityTitle"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: row.modelData.title
                            details: row.modelData.clipTitles ?? ""
                            Accessible.description: [context.text, details].filter(part => !!part).join("\n")
                            onFocused: root.revealTitle(titleLabel)
                        }
                        IALabel {
                            id: context
                            objectName: "activityContext"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: root.activityContext(row.modelData)
                            textFormat: Text.PlainText
                            fontPixelSize: IA.Appearance.typography.supportingSize
                            foregroundColor: IA.Appearance.colors.secondaryText
                            wrapMode: Text.Wrap
                        }
                    }
                    RowLayout {
                        Layout.alignment: Qt.AlignVCenter
                        IALabel {
                            visible: !row.modelData.error
                            text: row.modelData.state
                            foregroundColor: IA.Appearance.colors.secondaryText
                        }
                        IAButton {
                            id: action
                            objectName: "activityAction"
                            visible: row.modelData.error && !!row.modelData.actionLabel
                            text: row.modelData.actionLabel
                            onClicked: root.actionRequested(row.modelData.actionId, row.modelData.sourceId)
                        }
                    }
                }
            }
        }
    }
}
