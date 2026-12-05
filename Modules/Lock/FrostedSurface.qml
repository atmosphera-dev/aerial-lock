pragma ComponentBehavior: Bound
import QtQuick

// A rounded frost silhouette with a separate, unfiltered foreground.
Item {
    id: root

    property alias backdrop: frost.scenery
    property alias frostBlurRadius: frost.frostBlurRadius
    property alias tintColor: frost.tintColor
    property alias frostEdgeOpacity: frost.frostEdgeOpacity
    property alias frostSaturationLift: frost.frostSaturationLift
    property alias frostBrightnessLift: frost.frostBrightnessLift
    property real radius: 0
    readonly property alias materialActive: frost.materialActive
    readonly property alias contentItem: foreground
    default property alias content: foreground.data

    FrostedLayer {
        id: frost
        anchors.fill: parent

        maskContent: [
            Rectangle {
                anchors.fill: parent
                anchors.margins: frost.renderPadding
                radius: root.radius
                antialiasing: true
                color: frost.materialActive ? "white" : frost.fallbackColor
                border.width: frost.materialActive ? 0 : frost.frostEdgeWidth
                border.color: frost.frostEdgeColor
            }
        ]
    }

    Item {
        id: foreground
        anchors.fill: parent
    }
}
