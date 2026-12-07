import QtQuick
import QtQuick.Layouts

Item {
    id: root
    property string title: ""
    property string detail: ""
    property string glyph: ""
    property bool divider: true
    default property alias actions: actionRow.data
    implicitHeight: 64
    implicitWidth: lane.implicitWidth
    RowLayout {
        id: lane
        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        spacing: 12
        Icon { visible: root.glyph !== ""; glyph: root.glyph; color: Viewfinder.ink2 }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 2
            Txt { Layout.fillWidth: true; text: root.title; weight: Font.DemiBold }
            Txt { Layout.fillWidth: true; text: root.detail; visible: text.length > 0; color: Viewfinder.ink2; font.pixelSize: 13 }
        }
        RowLayout { id: actionRow; spacing: 8 }
    }
    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Viewfinder.line; visible: root.divider }
}
