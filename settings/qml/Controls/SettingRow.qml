import QtQuick
import QtQuick.Layouts

Item {
    id: root
    property string title: ""
    property string detail: ""
    property color detailMark: "transparent"
    property string error: ""
    property string glyph: ""
    property bool divider: true
    property real contentOpacity: 1
    property bool keepDetailReadable: false
    readonly property real laneInset: 16
    readonly property real laneGap: 12
    readonly property real iconWidth: leadingIcon.implicitWidth
    default property alias actions: actionRow.data
    implicitHeight: error.length ? Math.max(64, copy.implicitHeight + 16) : 64
    implicitWidth: lane.implicitWidth
    RowLayout {
        id: lane
        anchors.fill: parent
        anchors.leftMargin: root.laneInset
        anchors.rightMargin: root.laneInset
        spacing: root.laneGap
        Icon { id: leadingIcon; objectName: "settingLeadingIcon"; visible: root.glyph !== ""; glyph: root.glyph; color: Viewfinder.ink2; opacity: root.contentOpacity }
        ColumnLayout {
            id: copy
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 2
            Txt { objectName: "settingTitle"; Layout.fillWidth: true; text: root.title; weight: Font.DemiBold; opacity: root.contentOpacity }
            RowLayout {
                opacity: root.keepDetailReadable ? 1 : root.contentOpacity
                Layout.fillWidth: true
                spacing: 6
                visible: root.detail.length > 0
                Rectangle {
                    objectName: "settingDetailMark"
                    visible: root.detailMark.a > 0
                    implicitWidth: 12
                    implicitHeight: 12
                    radius: 3
                    border.width: 1
                    border.color: Viewfinder.ink3
                    color: root.detailMark
                }
                Txt { objectName: "settingDetail"; Layout.fillWidth: true; text: root.detail; color: Viewfinder.ink2; font.pixelSize: 13 }
            }
            Txt {
                Layout.fillWidth: true
                visible: text.length > 0
                text: root.error
                opacity: root.contentOpacity
                color: Viewfinder.rec
                font.pixelSize: 13
                wrapMode: Text.WordWrap
                elide: Text.ElideNone
                maximumLineCount: 6
            }
        }
        RowLayout { id: actionRow; spacing: 8; opacity: root.contentOpacity }
    }
    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Viewfinder.line; visible: root.divider }
}
