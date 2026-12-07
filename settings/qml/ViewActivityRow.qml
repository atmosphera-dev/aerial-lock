pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts
import "Controls" as VF

ColumnLayout {
    id: root
    required property var record
    required property Flickable viewport
    objectName: "activity-" + (record.id ?? "")
    property bool expandable: false
    property bool expanded: false
    property bool divider: true
    signal actionRequested(string action, var scope)
    spacing: 0
    readonly property var clips: record.clips ?? []
    readonly property string poster: clips[0]?.poster ?? ""
    readonly property string contextText: [record.repeat, record.source].filter(Boolean).join("  ")
    readonly property string clipTitles: clips.map(clip => clip.name).filter(Boolean).join("\n")
    readonly property string action: record.actionId ?? ""

    function reveal(item: Item): void {
        if (!viewport || !visible) return
        const top = item.mapToItem(viewport.contentItem, 0, 0).y
        if (top < viewport.contentY) viewport.contentY = top
        else if (top + item.height > viewport.contentY + viewport.height)
            viewport.contentY = top + item.height - viewport.height
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.minimumHeight: 62
        spacing: 14
        VF.ViewfinderFrame {
            objectName: "activityPoster"
            visible: root.clips.length > 0
            Layout.preferredWidth: 70
            Layout.preferredHeight: 40
            bracketSize: 0
            source: visible ? root.poster : ""
        }
        VF.Panel {
            objectName: "activityGlyphPlate"
            visible: root.clips.length === 0 && outcomeGlyph.available
            Layout.preferredWidth: 40
            Layout.preferredHeight: 40
            radius: 6
            color: VF.Viewfinder.raised
            VF.Icon {
                id: outcomeGlyph
                anchors.centerIn: parent
                glyph: root.clips.length === 0 ? root.record.glyph ?? "" : ""
                size: 18
                color: root.record.severity === "action" ? VF.Viewfinder.rec : VF.Viewfinder.ink2
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 1
            HoverHandler { id: hover }
            VF.Txt {
                id: title
                objectName: "activityTitle"
                Layout.fillWidth: true
                text: root.record.title ?? ""
                weight: Font.DemiBold
                Accessible.role: Accessible.StaticText
                Accessible.name: text
                Accessible.description: [guidance.text, root.contextText, timeLabel.text, root.clipTitles].filter(Boolean).join("\n")
                activeFocusOnTab: truncated || context.truncated || root.clipTitles.length > 0
                onActiveFocusChanged: if (activeFocus) root.reveal(title)
                C.ToolTip {
                    id: tooltip
                    objectName: "fullActivityTitle"
                    parent: title
                    popupType: C.Popup.Item
                    text: [title.text, context.truncated ? root.contextText : "", root.clipTitles].filter(Boolean).join("\n")
                    visible: title.visible && title.activeFocusOnTab && (hover.hovered || title.activeFocus)
                    width: Math.min(360, (root.viewport?.width ?? 360) - 2 * VF.Viewfinder.inset)
                    padding: 10
                    background: VF.Panel { color: VF.Viewfinder.raised }
                    contentItem: Text {
                        Accessible.role: Accessible.ToolTip
                        text: tooltip.text
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                        font.family: VF.Viewfinder.bodyFamily
                        font.pixelSize: 13
                        color: VF.Viewfinder.ink
                    }
                }
            }
            Text {
                id: guidance
                objectName: "activityGuidance"
                Layout.fillWidth: true
                text: root.record.detail ?? ""
                visible: text.length > 0
                textFormat: Text.PlainText
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                elide: Text.ElideNone
                font.family: VF.Viewfinder.bodyFamily
                font.pixelSize: 13
                color: VF.Viewfinder.ink
            }
            VF.Txt {
                id: context
                objectName: "activityContext"
                Layout.fillWidth: true
                text: root.contextText
                visible: text.length > 0
                font.pixelSize: 13
                color: VF.Viewfinder.ink2
            }
            VF.Button {
                id: actionButton
                objectName: "activityAction"
                visible: root.action.length > 0 && text.length > 0
                text: root.record.actionLabel ?? ""
                small: true
                onActiveFocusChanged: if (activeFocus) root.reveal(actionButton)
                onClicked: root.actionRequested(root.action, root.record.scope ?? [])
            }
        }
        VF.Readout { id: timeLabel; objectName: "activityTime"; text: root.record.time ?? ""; font.pixelSize: 17; color: VF.Viewfinder.ink2 }
        VF.Button {
            objectName: "activityExpand"
            visible: root.expandable && root.clips.length > 0
            glyph: root.expanded ? "arrow-up" : "chevron-down"
            implicitWidth: 36; implicitHeight: 36
            kind: "quiet"
            Accessible.name: root.expanded ? "Hide videos" : "Show videos"
            onClicked: root.expanded = !root.expanded
        }
    }
    Flow {
        Layout.fillWidth: true
        Layout.leftMargin: 84
        spacing: 8
        visible: root.expandable && root.expanded
        Repeater {
            model: root.expanded ? root.clips : []
            Column {
                required property int index
                required property var modelData
                objectName: "activityClip-" + index
                width: 128
                spacing: 3
                VF.ViewfinderFrame { width: parent.width; height: 72; source: modelData.poster ?? ""; bracketSize: 0 }
                VF.Txt { objectName: "activityClipTitle"; width: parent.width; text: modelData.name ?? ""; font.pixelSize: 13; weight: Font.DemiBold }
                VF.Txt { width: parent.width; text: modelData.sizeText ?? ""; font.pixelSize: 12; color: VF.Viewfinder.ink2 }
            }
        }
    }
    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: VF.Viewfinder.line; visible: root.divider }
}
