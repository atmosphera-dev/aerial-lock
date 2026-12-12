pragma ComponentBehavior: Bound
import QtQuick

FocusScope {
    id: root
    property string title: ""
    property var swatches: []
    property color current: "black"
    property string emptyText: ""
    property int swatchSize: 32
    property int cursor: 0
    property bool keyboard: false
    signal picked(color value)

    readonly property int selectedIndex: swatches.findIndex(s => Qt.colorEqual(s.value, current))
    implicitWidth: Math.max(row.implicitWidth, hint.implicitWidth)
    implicitHeight: swatchSize
    activeFocusOnTab: swatches.length > 0
    Accessible.role: Accessible.List
    Accessible.name: title

    function move(to: int): void {
        cursor = Math.max(0, Math.min(swatches.length - 1, to))
        keyboard = true
    }
    function pick(index: int): void {
        if (index >= 0 && index < swatches.length) picked(swatches[index].value)
    }
    onActiveFocusChanged: {
        if (activeFocus) cursor = Math.max(selectedIndex, 0)
        // Mouse activation clears this explicitly; Tab/Backtab enter the group.
        keyboard = activeFocus
    }
    Keys.onPressed: event => {
        switch (event.key) {
        case Qt.Key_Left: case Qt.Key_Up: root.move(root.cursor - 1); break
        case Qt.Key_Right: case Qt.Key_Down: root.move(root.cursor + 1); break
        case Qt.Key_Home: root.move(0); break
        case Qt.Key_End: root.move(root.swatches.length - 1); break
        case Qt.Key_Space: case Qt.Key_Return: case Qt.Key_Enter: root.pick(root.cursor); break
        default: event.accepted = false; return
        }
        event.accepted = true
    }

    Row {
        id: row
        spacing: 6
        Repeater {
            model: root.swatches
            Swatch {
                required property int index
                required property var modelData
                objectName: "swatch_" + index
                swatch: modelData.value
                size: root.swatchSize
                name: modelData.name ?? ""
                selected: index === root.selectedIndex
                focusPolicy: Qt.NoFocus
                focusShown: root.activeFocus && root.keyboard && index === root.cursor
                onClicked: {
                    root.forceActiveFocus(Qt.MouseFocusReason)
                    root.keyboard = false
                    root.cursor = index
                    root.pick(index)
                }
            }
        }
    }
    Txt {
        id: hint
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        visible: root.swatches.length === 0
        text: root.emptyText
        color: Viewfinder.ink2
        font.pixelSize: 13
    }
}
