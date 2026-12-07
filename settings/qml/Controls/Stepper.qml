import QtQuick
import QtQuick.Layouts

Panel {
    id: root
    property string value: ""
    property bool canDecrement: true
    property bool canIncrement: true
    signal stepped(int direction)
    implicitWidth: lane.implicitWidth
    implicitHeight: 44
    color: Viewfinder.raised
    RowLayout {
        id: lane
        anchors.fill: parent
        spacing: 8
        Button { glyph: "minus"; small: true; kind: "quiet"; Accessible.name: "Decrease"; enabled: root.canDecrement; onClicked: root.stepped(-1) }
        Readout { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; font.pixelSize: 19; text: root.value }
        Button { glyph: "plus"; small: true; kind: "quiet"; Accessible.name: "Increase"; enabled: root.canIncrement; onClicked: root.stepped(1) }
    }
}
