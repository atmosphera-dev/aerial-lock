pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Shapes
import QtQuick.Templates as T

FocusScope {
    id: root
    property var choices: []
    property int currentIndex: -1
    signal selected(int index)
    implicitWidth: lane.implicitWidth + 12
    implicitHeight: Viewfinder.controlHeight
    activeFocusOnTab: true
    property bool keyboardFocus: false

    function move(direction: int): void {
        const next = Math.max(0, Math.min(currentIndex + direction, choices.length - 1))
        if (choices.length && next !== currentIndex) selected(next)
    }
    function reactivate(): void {
        keyboardFocus = true
        if (currentIndex >= 0 && currentIndex < choices.length) selected(currentIndex)
    }

    Keys.onLeftPressed: { root.keyboardFocus = true; root.move(-1) }
    Keys.onRightPressed: { root.keyboardFocus = true; root.move(1) }
    Keys.onReturnPressed: root.reactivate()
    Keys.onEnterPressed: root.reactivate()
    Keys.onSpacePressed: root.reactivate()
    onActiveFocusChanged: keyboardFocus = activeFocus

    Rectangle {
        anchors.fill: parent
        radius: 10
        border.width: 1
        border.color: root.enabled ? Viewfinder.line : Viewfinder.disabledLine
        color: root.enabled ? Viewfinder.raised : Viewfinder.disabledFill
        FocusRing { shown: root.activeFocus }
    }
    RowLayout {
        id: lane
        anchors.fill: parent
        anchors.margins: 5
        spacing: 0
        Repeater {
            model: root.choices
            T.AbstractButton {
                id: choice
                required property int index
                required property string modelData
                readonly property bool selected: index === root.currentIndex
                readonly property color ink: !enabled ? Viewfinder.disabledInk : selected ? Viewfinder.accent : Viewfinder.ink2
                readonly property color marker: enabled ? Viewfinder.accent : Viewfinder.disabledInk
                objectName: "dialChoice_" + index
                text: modelData
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                implicitWidth: caption.implicitWidth + 24
                hoverEnabled: true
                focusPolicy: Qt.NoFocus
                Accessible.role: Accessible.RadioButton
                Accessible.checked: selected
                onClicked: { root.forceActiveFocus(Qt.MouseFocusReason); root.keyboardFocus = false; root.selected(index) }
                background: StateLayer {
                    radius: 7
                    ink: choice.ink
                    hovered: choice.hovered
                    pressed: choice.down
                    focusVisible: choice.selected && root.activeFocus && root.keyboardFocus
                }
                contentItem: Readout {
                    id: caption
                    text: choice.text
                    font.pixelSize: 19
                    color: choice.ink
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                Shape {
                    visible: choice.selected
                    anchors.top: parent.top
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 10; height: 6
                    ShapePath { strokeWidth: 0; fillColor: choice.marker; startX: 0; startY: 0; PathLine { x: 10; y: 0 } PathLine { x: 5; y: 6 } PathLine { x: 0; y: 0 } }
                }
                Rectangle {
                    visible: choice.selected
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    height: 3; radius: 1.5
                    width: Math.min(choice.width - 4, caption.contentWidth)
                    color: choice.marker
                }
            }
        }
    }
}
