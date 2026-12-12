import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import "PickerColors.js" as Colors

ColumnLayout {
    id: root
    property color saved: "black"
    property color draft: "black"
    signal restore()
    spacing: 6

    component Block: T.AbstractButton {
        id: block
        required property color fill
        property bool restoreAction: false
        readonly property color contrast: Colors.ink(fill)
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 48
        hoverEnabled: restoreAction
        focusPolicy: restoreAction ? Qt.StrongFocus : Qt.NoFocus
        leftPadding: 12
        rightPadding: 12
        topPadding: 4
        bottomPadding: 4
        Accessible.role: restoreAction ? Accessible.Button : Accessible.StaticText
        Accessible.name: (restoreAction ? qsTr("Now, %1. Restore") : qsTr("New, %1")).arg(Colors.hex(fill))
        Keys.onReturnPressed: if (block.enabled && block.restoreAction) block.clicked()
        Keys.onEnterPressed: if (block.enabled && block.restoreAction) block.clicked()
        background: Rectangle {
            id: surface
            radius: 10
            color: block.fill
            border.width: 1
            border.color: Viewfinder.line
            StateLayer { surfaceRadius: surface.radius; outlineWidth: 1; ink: block.contrast; hovered: block.hovered; pressed: block.down }
            FocusRing { shown: block.visualFocus }
        }
        contentItem: Item {
            implicitHeight: labels.implicitHeight
            implicitWidth: labels.implicitWidth
            ColumnLayout {
                id: labels
                width: parent.width
                anchors.verticalCenter: parent.verticalCenter
                spacing: 0
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Readout { text: block.text; font.pixelSize: 17; color: block.contrast; Accessible.ignored: true }
                    Icon { visible: block.restoreAction && block.enabled; glyph: "rotate-ccw"; size: 14; color: block.contrast }
                    Item { Layout.fillWidth: true }
                }
                Txt { Layout.fillWidth: true; text: Colors.hex(block.fill); font.pixelSize: 13; font.features: { "tnum": 1 }; color: block.contrast; Accessible.ignored: true }
            }
        }
    }
    Block {
        objectName: "colorNow"
        text: qsTr("Now")
        fill: root.saved
        restoreAction: true
        enabled: !Qt.colorEqual(root.saved, root.draft)
        onClicked: root.restore()
    }
    Block { objectName: "colorNew"; text: qsTr("New"); fill: root.draft; enabled: false }
}
