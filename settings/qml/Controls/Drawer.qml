import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts

C.Drawer {
    id: root
    property string title: ""
    property int preferredWidth: 450
    default property alias body: contents.data
    edge: Qt.RightEdge
    width: Math.min(preferredWidth, parent ? parent.width : preferredWidth)
    height: parent ? parent.height : implicitHeight
    modal: true
    focus: true
    dragMargin: 0
    closePolicy: C.Popup.CloseOnEscape
    padding: 0
    enter: Transition { NumberAnimation { property: "position"; duration: Viewfinder.reducedMotion ? 0 : 150; easing.type: Easing.OutCubic } }
    exit: Transition { NumberAnimation { property: "position"; duration: Viewfinder.reducedMotion ? 0 : 120; easing.type: Easing.InCubic } }
    background: Rectangle { color: Viewfinder.panel; border.width: 1; border.color: Viewfinder.line }
    C.Overlay.modal: Rectangle { color: "#77000000" }
    contentItem: ColumnLayout {
        Accessible.role: Accessible.Dialog
        Accessible.name: root.title
        spacing: 0
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 66
            color: Viewfinder.raised
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Viewfinder.inset
                anchors.rightMargin: 12
                Readout { Layout.fillWidth: true; text: root.title; font.pixelSize: 28 }
                Button { kind: "quiet"; glyph: "x"; small: true; Accessible.name: "Close"; onClicked: root.close() }
            }
        }
        C.ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                id: contents
                x: Viewfinder.inset
                y: Viewfinder.inset
                width: Math.max(0, scroll.availableWidth - 2 * Viewfinder.inset)
                spacing: 14
            }
            contentHeight: contents.implicitHeight + 2 * Viewfinder.inset
        }
    }
}
