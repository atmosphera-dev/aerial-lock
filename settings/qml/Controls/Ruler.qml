pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T

T.Slider {
    id: root
    required property string label
    property var stops: []
    property int minorPerStop: 4
    // A controlled ruler uses Slider state only during input. At rest, the
    // model's applied stop owns the selection, including after a rejected edit.
    property int appliedStop: -1
    readonly property int intervals: Math.max(1, (stops.length - 1) * minorPerStop)
    from: 0
    to: Math.max(0, stops.length - 1)
    stepSize: 1
    snapMode: T.Slider.SnapAlways
    implicitWidth: 420
    implicitHeight: 70
    leftPadding: 18
    rightPadding: 18
    topPadding: 4
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    readonly property color activeInk: enabled ? Viewfinder.accent : Viewfinder.disabledAccent
    Accessible.name: label
    Accessible.onIncreaseAction: step(1)
    Accessible.onDecreaseAction: step(-1)
    // Slider's own accessible steps change the value without moved(), so the
    // caller never hears of them. Report them like a pressed and released key.
    function step(direction: int): void {
        if (!enabled) return
        const previous = value
        if (direction > 0) increase()
        else decrease()
        if (value !== previous) moved()
        syncAppliedStop()
    }
    function syncAppliedStop(): void {
        if (!pressed && appliedStop >= 0) value = appliedStop
    }
    function finishSelection(): void {
        pressed = false
        syncAppliedStop()
    }
    onAppliedStopChanged: syncAppliedStop()
    onToChanged: syncAppliedStop()
    onPressedChanged: syncAppliedStop()
    PointHandler { id: pointer }
    background: Item {
        x: root.leftPadding
        width: root.availableWidth
        Rectangle { y: 34; width: parent.width; height: 2; color: root.enabled ? Viewfinder.line : Viewfinder.disabledLine }
        Rectangle { y: 34; width: parent.width * root.visualPosition; height: 2; color: root.activeInk }
        Repeater {
            model: root.intervals + 1
            Rectangle {
                required property int index
                readonly property bool major: index % root.minorPerStop === 0
                x: parent.width * (index / root.intervals) - 1
                y: major ? 18 : 24
                width: 2; height: major ? 16 : 10
                color: index / root.intervals <= root.visualPosition ? root.activeInk
                    : !root.enabled ? Viewfinder.disabledLine : major ? Viewfinder.ink2 : Viewfinder.ink3
            }
        }
        Repeater {
            model: root.stops
            Readout {
                required property int index
                required property string modelData
                x: Math.min(parent.width + root.rightPadding - width,
                    Math.max(-root.leftPadding, parent.width * index / Math.max(1, root.to) - width / 2))
                y: 44
                width: Math.min(implicitWidth, root.width / Math.max(1, root.stops.length))
                text: modelData
                font.pixelSize: 16
                color: !root.enabled ? Viewfinder.disabledInk : index === root.value ? root.activeInk : Viewfinder.ink2
            }
        }
    }
    handle: Rectangle {
        x: root.leftPadding + root.visualPosition * root.availableWidth - width / 2
        y: root.topPadding
        width: 12
        height: 32
        radius: 4
        color: root.activeInk
        StateLayer {
            radius: 4
            ink: Viewfinder.accentInk
            hovered: root.hovered
            pressed: root.pressed
            focusVisible: root.visualFocus
            dragged: root.pressed && pointer.active
                && Math.abs(pointer.point.scenePosition.x - pointer.point.scenePressPosition.x) > pointer.dragThreshold
        }
        FocusRing { shown: root.visualFocus; radius: 7 }
    }
}
