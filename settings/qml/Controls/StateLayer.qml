import QtQuick

Rectangle {
    id: root
    objectName: "stateLayer"
    property color ink: Viewfinder.ink
    property bool hovered: false
    property bool pressed: false
    property bool focusVisible: false
    property bool dragged: false
    // The outline belongs to committed state, outside the feedback shape.
    property real outlineWidth: 0
    property real surfaceRadius: 0
    anchors.fill: parent
    anchors.margins: outlineWidth
    radius: Math.max(0, surfaceRadius - outlineWidth)
    antialiasing: radius > 0
    color: Viewfinder.stateLayer(ink, enabled, hovered, pressed, focusVisible, dragged)
    visible: color.a > 0 && width > 0 && height > 0
}
