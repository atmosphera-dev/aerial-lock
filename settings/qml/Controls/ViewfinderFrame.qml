pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Effects

Item {
    id: root
    property url source
    property int bracketSize: 26
    property bool clouds: false
    readonly property bool showingFallback: poster.status !== Image.Ready
    default property alias hud: overlay.data
    implicitHeight: 230
    Rectangle {
        id: roundedMask
        anchors.fill: parent
        radius: 12
        layer.enabled: true
        visible: false
    }
    Item {
        id: footage
        anchors.fill: parent
        layer.enabled: true
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: roundedMask
        }
        HorizonArt { anchors.fill: parent; visible: root.showingFallback; clouds: root.clouds }
        Image { id: poster; anchors.fill: parent; source: root.source; fillMode: Image.PreserveAspectCrop; asynchronous: true }
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0; color: "#73000000" }
                GradientStop { position: 0.25; color: "transparent" }
                GradientStop { position: 0.60; color: "transparent" }
                GradientStop { position: 1; color: "#99000000" }
            }
        }
    }
    Repeater {
        model: 4
        Item {
            required property int index
            visible: root.bracketSize > 0
            readonly property bool rightCorner: index % 2 === 1
            readonly property bool bottomCorner: index > 1
            width: root.bracketSize; height: root.bracketSize
            anchors.left: rightCorner ? undefined : root.left
            anchors.right: rightCorner ? root.right : undefined
            anchors.top: bottomCorner ? undefined : root.top
            anchors.bottom: bottomCorner ? root.bottom : undefined
            anchors.margins: 14
            Rectangle { anchors.right: parent.rightCorner ? parent.right : undefined; width: 3; height: parent.height; color: "#e6ffffff" }
            Rectangle { anchors.bottom: parent.bottomCorner ? parent.bottom : undefined; width: parent.width; height: 3; color: "#e6ffffff" }
        }
    }
    Item { id: overlay; anchors.fill: parent; anchors.margins: 30 }
}
