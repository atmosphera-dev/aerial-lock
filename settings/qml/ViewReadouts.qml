pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import "Controls" as VF

VF.Panel {
    id: root
    property var values: []
    property int digitSize: 40
    implicitHeight: 90
    RowLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 0
        uniformCellSizes: true
        Repeater {
            model: root.values
            Item {
                required property int index
                required property var modelData
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                Rectangle { anchors.left: parent.left; height: parent.height; width: 1; color: VF.Viewfinder.line; visible: parent.index > 0 }
                ColumnLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    spacing: 0
                    VF.Readout { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: modelData.value ?? ""; font.pixelSize: root.digitSize; color: modelData.ink ?? VF.Viewfinder.ink }
                    VF.Txt { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: modelData.label ?? ""; font.pixelSize: 13; color: VF.Viewfinder.ink2 }
                }
            }
        }
    }
}
