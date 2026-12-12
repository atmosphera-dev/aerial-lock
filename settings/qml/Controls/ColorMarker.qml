import QtQuick

Rectangle {
    id: root
    property int size: 28
    property color fill: "black"
    property bool hovered: false
    property bool pressed: false
    width: size
    height: size
    radius: width / 2
    color: fill
    border.width: 3
    border.color: "white"
    Accessible.ignored: true

    Rectangle {
        anchors.fill: parent
        anchors.margins: -1
        radius: width / 2
        color: "transparent"
        border.width: 1
        border.color: "#66000000"
    }
    StateLayer {
        surfaceRadius: root.radius
        outlineWidth: root.border.width
        hovered: root.hovered
        pressed: root.pressed
    }
}
