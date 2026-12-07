import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T

T.Button {
    id: root
    property bool stopping: false
    property string detail: ""
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    implicitWidth: implicitContentWidth
    implicitHeight: 80
    readonly property color foreground: !enabled ? Viewfinder.disabledAccentInk : stopping ? "white" : Viewfinder.accentInk
    contentItem: RowLayout {
        spacing: 16
        Rectangle {
            implicitWidth: 80; implicitHeight: 80; radius: 40
            border.width: 4
            border.color: root.enabled ? Viewfinder.ink2 : Viewfinder.disabledLine
            color: "transparent"
            Rectangle {
                objectName: "shutterDisc"
                width: 64
                height: width
                radius: width / 2
                anchors.centerIn: parent
                color: root.stopping ? (root.enabled ? Viewfinder.rec : Viewfinder.disabledError)
                                     : (root.enabled ? Viewfinder.accent : Viewfinder.disabledAccent)
                StateLayer {
                    radius: width / 2
                    ink: root.foreground
                    hovered: root.hovered
                    pressed: root.down
                    focusVisible: root.visualFocus
                }
                Rectangle { visible: root.stopping; anchors.centerIn: parent; width: 20; height: 20; radius: 4; color: root.foreground }
                Icon { visible: !root.stopping; anchors.centerIn: parent; glyph: "arrow-down"; size: 28; color: root.foreground }
            }
            FocusRing { shown: root.visualFocus; radius: 43 }
        }
        ColumnLayout {
            visible: root.text.length > 0
            Layout.fillWidth: true
            spacing: 0
            Readout { Layout.fillWidth: true; text: root.text; color: root.enabled ? Viewfinder.ink : Viewfinder.disabledInk }
            Txt { Layout.fillWidth: true; text: root.detail; visible: text.length > 0; color: root.enabled ? Viewfinder.ink2 : Viewfinder.disabledInk; font.pixelSize: 13 }
        }
    }
}
