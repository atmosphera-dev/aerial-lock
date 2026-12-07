import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T

T.Button {
    id: root
    property bool compact: false
    property string glyph: ""
    property bool current: false
    readonly property int orbit: compact ? 40 : Viewfinder.orbit
    readonly property color foreground: current ? (enabled ? Viewfinder.accentInk : Viewfinder.disabledAccentInk)
                                                : (enabled ? Viewfinder.ink2 : Viewfinder.disabledInk)
    implicitHeight: compact ? 60 : 82
    implicitWidth: orbit
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    padding: 0
    Accessible.selected: current
    contentItem: ColumnLayout {
        spacing: 3
        Rectangle {
            id: surface
            objectName: "railButtonSurface"
            Layout.alignment: Qt.AlignHCenter
            implicitWidth: root.orbit
            implicitHeight: root.orbit
            radius: width / 2
            color: root.current ? (root.enabled ? Viewfinder.accent : Viewfinder.disabledAccent) : "transparent"
            border.width: 2
            border.color: !root.enabled ? Viewfinder.disabledLine : root.current ? Viewfinder.accent : Viewfinder.line
            StateLayer {
                surfaceRadius: surface.radius
                outlineWidth: surface.border.width
                ink: root.foreground
                hovered: root.hovered
                pressed: root.down
                focusVisible: root.visualFocus
            }
            Icon { objectName: "railButtonGlyph"; anchors.centerIn: parent; glyph: root.glyph; size: root.compact ? 18 : 22; color: root.foreground }
            FocusRing { shown: root.visualFocus; radius: root.orbit / 2 + 3 }
        }
        Readout {
            Layout.fillWidth: true
            text: root.text
            font.pixelSize: root.compact ? 14 : 16
            horizontalAlignment: Text.AlignHCenter
            color: !root.enabled ? Viewfinder.disabledInk : root.current ? Viewfinder.accent : Viewfinder.ink2
        }
    }
}
