pragma ComponentBehavior: Bound
import QtQuick

// Shared padded backdrop, mask, and frost shader passes. Mask content draws
// directly in fallback mode and is captured at native scale otherwise.
Item {
    id: root

    property alias maskContent: maskLayer.data
    property Item scenery: null
    property int blurRadius: root.frostBlurRadius
    property int padding: root.glassEnabled ? root.blurRadius : 0
    property real tintShadeFactor: 1.0
    property color tintColor: root.shadeTint(Qt.alpha(root.frostPigment, root.frostOpacity))
    property color fallbackColor: root.tintColor

    property bool glassEnabled: true
    property int frostBlurRadius: 8
    property color frostPigment: "white"
    property real frostOpacity: 0.25
    property real frostEdgeOpacity: 0.40
    property real frostEdgeWidth: 1 // logical pixels
    property color frostEdgePigment: root.frostPigment
    readonly property color frostEdgeColor: Qt.alpha(root.frostEdgePigment, root.frostEdgeOpacity)
    property real frostSaturationLift: 0.12
    property real frostBrightnessLift: 0.035
    property string adaptiveMode: "off"
    property real adaptiveEdgeStrength: 0.65
    property real adaptiveShadowStrength: 0.60
    property real adaptiveVibrancyStrength: 0.60
    property real adaptiveEdgeShadowStrength: 0.62
    property real adaptiveDarkenStrength: 0.55
    property real adaptivePivot: 0.55
    // Opt in to an offset drop shadow instead of the original adaptive halo.
    property bool dropShadowEnabled: false
    property int shadowRadius: 12 // logical pixels
    property int shadowOffsetY: 0 // positive is down
    property real shadowOpacity: 0.60

    readonly property bool sceneryActive: root.scenery !== null
    readonly property bool blurActive: root.glassEnabled && root.sceneryActive && root.blurRadius > 0
    readonly property bool shadowUsesLuma: root.adaptiveMode === "shadow" || root.adaptiveMode === "edge-shadow"
    readonly property bool sampleScenery: root.sceneryActive && (root.glassEnabled || (root.dropShadowEnabled
        && root.shadowUsesLuma && root.shadowOpacity > 0 && root.adaptiveWeights.y > 0))
    readonly property bool dropShadowActive: root.dropShadowEnabled && root.shadowOpacity > 0
        && (!root.shadowUsesLuma || (root.sceneryActive && root.adaptiveWeights.y > 0))
    readonly property bool materialActive: root.GraphicsInfo.api !== GraphicsInfo.Software
        && ((root.glassEnabled && (root.sceneryActive || root.frostEdgeOpacity > 0)) || root.dropShadowActive)
    readonly property vector4d adaptiveWeights: root.adaptationWeights()
    readonly property bool shadowActive: root.materialActive && (root.dropShadowEnabled ? root.dropShadowActive
        : root.glassEnabled && root.sceneryActive && root.adaptiveWeights.y > 0)
    readonly property int renderPadding: Math.max(root.padding, root.rimPadding(),
        root.shadowActive ? root.shadowPadding() : 0)

    function rimPadding(): int {
        return root.materialActive && root.glassEnabled && root.frostEdgeOpacity > 0 && root.frostEdgeWidth > 0
            ? Math.ceil(root.frostEdgeWidth) + 1 : 0
    }

    function shadeTint(tint: color): color {
        return Qt.darker(tint, root.tintShadeFactor)
    }

    function shadowPadding(): int {
        return root.shadowRadius + (root.dropShadowEnabled ? Math.abs(root.shadowOffsetY) : 0) + 1
    }

    function shadowOffsetUv(cropHeight: real): vector2d {
        return Qt.vector2d(0, root.shadowOffsetY / Math.max(1, cropHeight))
    }

    // Edge, shadow, vibrancy, and the legacy pigment shade, respectively.
    function adaptationWeights(): vector4d {
        switch (root.adaptiveMode) {
        case "edge": return Qt.vector4d(root.adaptiveEdgeStrength, 0, 0, 0)
        case "shadow": return Qt.vector4d(0, root.adaptiveShadowStrength, 0, 0)
        case "vibrancy": return Qt.vector4d(0, 0, root.adaptiveVibrancyStrength, 0)
        case "edge-shadow": return Qt.vector4d(0.8 * root.adaptiveEdgeShadowStrength,
            0.6 * root.adaptiveEdgeShadowStrength, 0, 0)
        case "darken-fill": return Qt.vector4d(0, 0, 0, root.adaptiveDarkenStrength)
        default: return Qt.vector4d(0, 0, 0, 0)
        }
    }

    function edgeSampleStep(cropWidth: real, cropHeight: real): vector2d {
        if (cropWidth <= 0 || cropHeight <= 0)
            return Qt.vector2d(0, 0)
        // UVs cover the logical crop; the native layer rasterizes it at output DPR.
        return Qt.vector2d(root.frostEdgeWidth / cropWidth, root.frostEdgeWidth / cropHeight)
    }

    // The theme host clears scenery before moving the theme across windows,
    // then binds the new surface's backdrop. Re-map when either side changes.
    function updateSampleRect() {
        if (!sample)
            return
        // ShaderEffectSource ignores assignments of an unchanged rectangle.
        sample.sourceRect = root.sampleScenery
            ? crop.mapToItem(root.scenery, Qt.rect(0, 0, crop.width, crop.height))
            : Qt.rect(0, 0, 0, 0)
    }

    onXChanged: updateSampleRect()
    onYChanged: updateSampleRect()
    onParentChanged: updateSampleRect()
    onSceneryChanged: updateSampleRect()
    onSampleSceneryChanged: updateSampleRect()
    Component.onCompleted: updateSampleRect()
    Connections {
        target: root.scenery
        function onXChanged() { root.updateSampleRect() }
        function onYChanged() { root.updateSampleRect() }
        function onWidthChanged() { root.updateSampleRect() }
        function onHeightChanged() { root.updateSampleRect() }
    }
    Connections {
        // mapToItem is not a binding dependency on ancestor transforms. Remap
        // before scene-graph sync when the window is already drawing a frame.
        target: root.visible && root.sampleScenery ? root.Window.window : null
        function onAfterAnimating() { root.updateSampleRect() }
    }

    Item {
        id: crop
        anchors.fill: parent
        anchors.margins: -root.renderPadding
        onWidthChanged: root.updateSampleRect()
        onHeightChanged: root.updateSampleRect()
        onXChanged: root.updateSampleRect()
        onYChanged: root.updateSampleRect()

        ShaderEffectSource {
            id: sample
            objectName: "frostedBackdropSample"
            anchors.fill: parent
            sourceItem: root.sampleScenery ? root.scenery : null
            live: root.sampleScenery
            visible: false
        }

        component BlurPass: ShaderEffectSource {
            required property Item source
            required property vector2d extentUv
            required property bool active

            id: blur
            anchors.fill: parent
            visible: false
            // Keep the texture provider stable when the inspector switches
            // modes, but release the intermediate texture when not needed.
            sourceItem: active ? pass : null

            ShaderEffect {
                id: pass
                anchors.fill: parent
                property Item source: blur.source
                property vector2d extentUv: blur.extentUv
                fragmentShader: "frost-blur.frag.qsb"
            }
        }

        BlurPass {
            id: horizontalBlur
            source: sample
            active: root.blurActive
            extentUv: Qt.vector2d(root.blurRadius / Math.max(1, width), 0)
        }

        BlurPass {
            id: verticalBlur
            source: horizontalBlur
            active: root.blurActive
            extentUv: Qt.vector2d(0, root.blurRadius / Math.max(1, height))
        }

        BlurPass {
            id: horizontalShadow
            source: mask
            active: root.shadowActive
            extentUv: Qt.vector2d(root.shadowRadius / Math.max(1, width), 0)
        }

        BlurPass {
            id: verticalShadow
            source: horizontalShadow
            active: root.shadowActive
            extentUv: Qt.vector2d(0, root.shadowRadius / Math.max(1, height))
        }

        ShaderEffect {
            objectName: "frostedMaterial"
            anchors.fill: parent
            visible: root.materialActive
            property Item source: mask
            property Item backdrop: root.blurActive ? verticalBlur : sample
            property Item shadowMask: verticalShadow
            property color tint: root.sceneryActive ? root.tintColor : root.fallbackColor
            property real saturationLift: root.frostSaturationLift
            property real brightnessLift: root.frostBrightnessLift
            property real hasScenery: root.sampleScenery ? 1 : 0
            property vector2d edgeStep: root.edgeSampleStep(crop.width, crop.height)
            property color edgeTint: root.frostEdgeColor
            property vector4d adaptiveWeights: root.adaptiveWeights
            property real adaptivePivot: root.adaptivePivot
            property real glassEnabled: root.glassEnabled ? 1 : 0
            property real dropShadowEnabled: root.dropShadowEnabled ? 1 : 0
            property real dropShadowOpacity: root.dropShadowActive ? root.shadowOpacity : 0
            property real dropShadowAdaptive: root.shadowUsesLuma ? 1 : 0
            property vector2d shadowOffset: root.shadowOffsetUv(crop.height)
            fragmentShader: "frost-text.frag.qsb"
        }

        ShaderEffectSource {
            id: mask
            anchors.fill: parent
            visible: false
            // Keep the mask subtree live when switching between direct and captured drawing.
            hideSource: true
            sourceItem: root.materialActive ? maskLayer : null
        }

        Item {
            id: maskLayer
            anchors.fill: parent
        }
    }
}
