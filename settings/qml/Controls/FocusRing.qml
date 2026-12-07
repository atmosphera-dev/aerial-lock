import QtQuick

Rectangle {
    objectName: "focusRing"
    property bool shown: false
    anchors.fill: parent
    anchors.margins: -3
    radius: 12
    color: "transparent"
    border.color: Viewfinder.focus
    border.width: 2
    visible: shown && enabled && parent !== null && parent.visible && parent.width > 0 && parent.height > 0
    z: 2
}
