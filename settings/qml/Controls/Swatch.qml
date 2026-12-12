import QtQuick
import QtQuick.Templates as T
import "PickerColors.js" as Colors

T.AbstractButton {
    id: root
    property color swatch: "black"
    property string name: ""
    property bool selected: false
    property bool focusShown: visualFocus
    property int size: 32
    readonly property color contrast: Colors.ink(swatch)

    implicitWidth: size
    implicitHeight: size
    padding: 0
    hoverEnabled: true
    Accessible.role: Accessible.RadioButton
    Accessible.name: name ? qsTr("%1, %2").arg(name).arg(Colors.hex(swatch)) : Colors.hex(swatch)
    Accessible.checkable: true
    Accessible.checked: selected
    Accessible.focused: focusShown
    background: Rectangle {
        id: surface
        radius: 8
        color: root.swatch
        border.width: root.selected ? 2 : 1
        border.color: root.selected ? Viewfinder.accent : Viewfinder.line
        StateLayer {
            surfaceRadius: surface.radius
            outlineWidth: surface.border.width
            ink: root.contrast
            hovered: root.hovered
            pressed: root.down
        }
        FocusRing { shown: root.focusShown }
    }
    contentItem: Item {
        Icon { anchors.centerIn: parent; visible: root.selected; glyph: "check"; size: root.size / 2; color: root.contrast }
    }
}
