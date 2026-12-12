import QtQuick
import QtQuick.Templates as T

T.Slider {
    id: root
    signal hueEdited(real hue)

    from: 0
    to: 360
    stepSize: 1
    implicitWidth: 402
    implicitHeight: knob.implicitHeight
    leftPadding: -knob.width / 2
    rightPadding: leftPadding
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: qsTr("Hue")
    Accessible.description: qsTr("%1 degrees").arg(Math.round(value))
    onMoved: hueEdited(value)

    function stepTo(hue: real): void { hueEdited(Math.max(from, Math.min(to, hue))) }
    Keys.onPressed: event => {
        const step = event.modifiers & Qt.ShiftModifier ? 10 : 1
        switch (event.key) {
        case Qt.Key_Left: case Qt.Key_Down: root.stepTo(root.value - step); break
        case Qt.Key_Right: case Qt.Key_Up: root.stepTo(root.value + step); break
        case Qt.Key_Home: root.stepTo(0); break
        case Qt.Key_End: root.stepTo(359); break
        default: event.accepted = false; return
        }
        event.accepted = true
    }

    background: Item {
        Rectangle {
            objectName: "hueTrack"
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width
            height: 16
            radius: height / 2
            border.width: 1
            border.color: "#26000000"
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: "#ff0000" }
                GradientStop { position: 1 / 6; color: "#ffff00" }
                GradientStop { position: 2 / 6; color: "#00ff00" }
                GradientStop { position: 3 / 6; color: "#00ffff" }
                GradientStop { position: 4 / 6; color: "#0000ff" }
                GradientStop { position: 5 / 6; color: "#ff00ff" }
                GradientStop { position: 1; color: "#ff0000" }
            }
        }
        FocusRing { shown: root.visualFocus; radius: height / 2 }
    }
    handle: ColorMarker {
        id: knob
        objectName: "hueKnob"
        implicitHeight: size
        x: root.leftPadding + root.visualPosition * (root.availableWidth - width)
        y: (root.height - height) / 2
        fill: Qt.hsva((root.value % 360) / 360, 1, 1, 1)
        hovered: root.hovered
        pressed: root.pressed
    }
}
