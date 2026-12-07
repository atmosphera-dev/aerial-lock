import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T

T.Button {
    id: root
    property string kind: "secondary"
    property string glyph: ""
    property bool small: false
    property bool selected: false
    property bool dragged: false
    property real surfaceRadius: 10
    readonly property bool solid: kind === "primary" || kind === "destructive" || kind === "tile"
    readonly property bool outlined: kind === "secondary" || kind === "tile" || selected || checked
    readonly property color foreground: !enabled ? (solid && kind !== "tile" ? Viewfinder.disabledAccentInk : Viewfinder.disabledInk)
        : kind === "primary" ? Viewfinder.accentInk : kind === "destructive" ? "white" : Viewfinder.ink
    readonly property color base: kind === "primary" ? (enabled ? Viewfinder.accent : Viewfinder.disabledAccent)
        : kind === "destructive" ? (enabled ? Viewfinder.rec : Viewfinder.disabledError)
        : kind === "tile" ? (enabled ? Viewfinder.raised : Viewfinder.disabledFill) : "transparent"
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    padding: 0
    leftPadding: glyph ? 0 : 16
    rightPadding: text.length ? 16 : 0
    implicitHeight: small ? 40 : Viewfinder.controlHeight
    implicitWidth: Math.max(implicitHeight, implicitContentWidth + leftPadding + rightPadding)

    background: Rectangle {
        id: surface
        radius: root.surfaceRadius
        color: root.base
        border.width: root.selected || root.checked ? 2 : root.outlined ? 1 : 0
        border.color: !root.enabled ? Viewfinder.disabledLine : root.selected || root.checked ? Viewfinder.accent : Viewfinder.line
        StateLayer {
            surfaceRadius: surface.radius
            outlineWidth: surface.border.width
            ink: root.foreground
            hovered: root.hovered
            pressed: root.down
            focusVisible: root.visualFocus
            dragged: root.dragged
        }
        FocusRing { shown: root.visualFocus }
    }
    contentItem: RowLayout {
        spacing: 0
        Item {
            visible: root.glyph !== ""
            implicitWidth: root.implicitHeight
            implicitHeight: root.implicitHeight
            Icon { objectName: "buttonGlyph"; anchors.centerIn: parent; glyph: root.glyph; color: root.foreground }
        }
        Readout {
            visible: root.text.length > 0
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: root.text
            color: root.foreground
            font.pixelSize: root.small ? 17 : 19
        }
    }
}
