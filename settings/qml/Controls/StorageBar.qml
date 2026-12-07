pragma ComponentBehavior: Bound
import QtQuick

Rectangle {
    id: root
    property var segments: [] // [{fraction, color}], with the track showing free space
    implicitHeight: 18
    radius: height / 2
    color: Viewfinder.track
    clip: true
    Row {
        anchors.fill: parent
        Repeater {
            model: root.segments
            Rectangle {
                required property var modelData
                height: root.height
                width: Math.max(0, Math.min(root.width, root.width * modelData.fraction))
                color: modelData.color
            }
        }
    }
}
