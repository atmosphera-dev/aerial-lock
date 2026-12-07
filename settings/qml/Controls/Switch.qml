import QtQuick
import QtQuick.Templates as T

T.Switch {
    id: root
    implicitWidth: 64
    implicitHeight: 36
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    readonly property int motionDuration: Viewfinder.reducedMotion ? 0 : 150
    readonly property color trackColor: checked ? (enabled ? Viewfinder.accent : Viewfinder.disabledAccent)
                                                   : (enabled ? Viewfinder.track : Viewfinder.disabledTrack)
    property bool draggingThumb: false

    function updateDragFeedback(): void {
        if (!pressed) draggingThumb = false
        else if (position > 0 && position < 1) draggingThumb = true
    }
    onPressedChanged: updateDragFeedback()
    onPositionChanged: updateDragFeedback()

    indicator: Rectangle {
        objectName: "switchTrack"
        width: root.width
        height: root.height
        radius: height / 2
        color: root.trackColor
        border.width: 1
        border.color: root.enabled ? root.checked ? Viewfinder.accent : Viewfinder.line : Viewfinder.disabledLine
        Rectangle {
            objectName: "switchKnob"
            width: 28
            height: 28
            radius: 14
            anchors.verticalCenter: parent.verticalCenter
            x: root.visualPosition * (parent.width - width - 8) + 4
            color: root.enabled ? "white" : Viewfinder.disabledAccentInk
            Behavior on x { enabled: !root.down && root.motionDuration > 0; NumberAnimation { duration: root.motionDuration; easing.type: Easing.OutCubic } }
            StateLayer {
                radius: Math.min(width, height) / 2
                ink: root.checked ? Viewfinder.accentInk : Viewfinder.ink
                hovered: root.hovered
                pressed: root.down
                focusVisible: root.visualFocus
                dragged: root.draggingThumb
            }
        }
        FocusRing { shown: root.visualFocus }
    }
}
