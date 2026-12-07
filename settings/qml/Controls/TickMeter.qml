pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

RowLayout {
    id: root
    property real fraction: 0
    property int ticks: 44
    spacing: 3
    implicitHeight: 22
    Repeater {
        model: root.ticks
        Rectangle {
            required property int index
            Layout.fillWidth: true
            Layout.minimumWidth: 1
            Layout.preferredHeight: index % 5 === 0 ? 20 : 12
            color: (index + 1) / root.ticks <= root.fraction ? Viewfinder.accent : Viewfinder.track
            radius: 1
        }
    }
}
