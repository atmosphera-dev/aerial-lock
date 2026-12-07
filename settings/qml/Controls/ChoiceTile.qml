import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T

T.RadioButton {
    id: root
    property string glyph: ""
    property string detail: ""
    implicitHeight: 64
    implicitWidth: implicitContentWidth + 32
    leftPadding: 16
    rightPadding: 16
    topPadding: 0
    bottomPadding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    background: Rectangle {
        objectName: "choiceSurface"
        id: surface
        radius: 10
        color: root.enabled ? Viewfinder.raised : Viewfinder.disabledFill
        border.color: !root.enabled ? Viewfinder.disabledLine : root.checked ? Viewfinder.accent : Viewfinder.line
        border.width: root.checked ? 2 : 1
        StateLayer {
            surfaceRadius: surface.radius
            outlineWidth: surface.border.width
            hovered: root.hovered
            pressed: root.down
            focusVisible: root.visualFocus
        }
        FocusRing { shown: root.visualFocus }
    }
    contentItem: RowLayout {
        spacing: 12
        Icon { visible: root.glyph.length > 0; glyph: root.glyph; color: root.enabled ? Viewfinder.ink : Viewfinder.disabledInk }
        ColumnLayout {
            visible: root.text.length > 0 || root.detail.length > 0
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 2
            Txt { Layout.fillWidth: true; text: root.text; weight: Font.DemiBold; color: root.enabled ? Viewfinder.ink : Viewfinder.disabledInk }
            Txt { Layout.fillWidth: true; text: root.detail; visible: text.length > 0; color: root.enabled ? Viewfinder.ink2 : Viewfinder.disabledInk; font.pixelSize: 13 }
        }
        Rectangle {
            Layout.alignment: Qt.AlignCenter
            implicitWidth: 18; implicitHeight: 18; radius: 9
            color: "transparent"; border.color: !root.enabled ? Viewfinder.disabledInk : root.checked ? Viewfinder.accent : Viewfinder.ink3
            Rectangle { anchors.centerIn: parent; width: 8; height: 8; radius: 4; color: root.enabled ? Viewfinder.accent : Viewfinder.disabledInk; visible: root.checked }
        }
    }
}
