import QtQuick
import QtQuick.Templates as T
import InterActive.Foundation as IA

T.Control {
    id: root
    property real hue: 0
    property real saturation: 0
    property real value: 0
    readonly property bool dragging: pointer.active || drag.active
    property bool keyboardEdited: false
    signal positionEdited(real saturation, real value)

    implicitWidth: 402
    implicitHeight: 150
    focusPolicy: Qt.StrongFocus
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Saturation and brightness")
    Accessible.focusable: true
    Accessible.description: qsTr("Saturation %1 percent, brightness %2 percent")
        .arg(Math.round(saturation * 100)).arg(Math.round(value * 100))

    function edit(s: real, v: real): void {
        positionEdited(Math.max(0, Math.min(1, s)), Math.max(0, Math.min(1, v)))
    }
    function editAt(point: point): void {
        if (width > 0 && height > 0) edit(point.x / width, 1 - point.y / height)
    }

    Keys.onPressed: event => {
        const step = event.modifiers & Qt.ShiftModifier ? 0.1 : 0.01
        switch (event.key) {
        case Qt.Key_Left: root.edit(root.saturation - step, root.value); break
        case Qt.Key_Right: root.edit(root.saturation + step, root.value); break
        case Qt.Key_Up: root.edit(root.saturation, root.value + step); break
        case Qt.Key_Down: root.edit(root.saturation, root.value - step); break
        case Qt.Key_PageUp: root.edit(root.saturation, root.value + 0.1); break
        case Qt.Key_PageDown: root.edit(root.saturation, root.value - 0.1); break
        default: event.accepted = false; return
        }
        event.accepted = true
        root.keyboardEdited = true
    }
    onActiveFocusChanged: if (!activeFocus) keyboardEdited = false

    contentItem: Item {
        RoundedClip {
            anchors.fill: parent
            radius: frame.radius
            IA.ColorPlaneSurface {
                anchors.fill: parent
                model: IA.ColorPlaneSurface.Hsv
                hue: root.hue / 360
                Accessible.ignored: true
            }
        }
        Rectangle {
            id: frame
            anchors.fill: parent
            radius: 10
            color: "transparent"
            border.width: 1
            border.color: Viewfinder.line
            FocusRing { shown: root.visualFocus || (root.activeFocus && root.keyboardEdited) }
        }
        ColorMarker {
            objectName: "colorPlaneMarker"
            size: root.dragging ? 28 : 20
            x: root.saturation * root.width - width / 2
            y: (1 - root.value) * root.height - height / 2
            fill: Qt.hsva((root.hue % 360) / 360, root.saturation, root.value, 1)
        }
    }

    PointHandler {
        id: pointer
        target: null
        acceptedButtons: Qt.LeftButton
        onActiveChanged: if (active) {
            root.forceActiveFocus(Qt.MouseFocusReason)
            root.keyboardEdited = false
            root.editAt(point.position)
        }
        onPointChanged: if (active && !drag.active) root.editAt(point.position)
    }
    DragHandler {
        id: drag
        target: null
        acceptedButtons: Qt.LeftButton
        dragThreshold: 0
        grabPermissions: PointerHandler.CanTakeOverFromItems | PointerHandler.ApprovesCancellation
        onCentroidChanged: if (active) root.editAt(centroid.position)
        onActiveChanged: if (active) root.editAt(centroid.position)
    }
}
