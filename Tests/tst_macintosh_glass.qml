pragma ComponentBehavior: Bound
import QtQuick
import QtTest
import GlassQml
import "../Services"
import "../Themes" as Themes

Item {
    id: root
    width: 800
    height: 600
    Rectangle { id: scenery; anchors.fill: parent; color: "#263447" }
    LockContext { id: ctx }
    Component {
        id: macintosh
        Themes.Macintosh { anchors.fill: parent; context: ctx; backdrop: scenery }
    }
    TestCase {
        name: "MacintoshGlass"
        when: windowShown

        function test_materialAndBackdrop() {
            const theme = createTemporaryObject(macintosh, root)
            const glass = findChild(theme, "macintoshClockGlass") as GlassMask
            verify(glass !== null)
            compare(glass.backdrop, scenery)
            tryCompare(glass, "backdropStatus", Glass.Ready)
            verify(glass.Glass.frosted)
            compare(glass.Glass.tintColor, Qt.rgba(1, 1, 1, 1))
            compare(glass.Glass.tintOpacity, 0.25)
            compare(glass.Glass.blurRadius, 8)
            compare(glass.Glass.edgeColor, Qt.rgba(1, 1, 1, 1))
            compare(glass.Glass.edgeWidth, 1)
            compare(glass.Glass.edgeOpacity, 0.40)
            compare(glass.Glass.saturationLift, 0.12)
            compare(glass.Glass.brightnessLift, 0.035)
            compare(glass.Glass.tintShade, 1)
            verify(!glass.Glass.dropShadow)
            compare(glass.Glass.adaptiveMode, Glass.Shadow)
            compare(glass.Glass.adaptiveShadowStrength, 0.60)
            compare(glass.Glass.adaptivePivot, 0.55)
            theme.backdrop = null
            tryCompare(glass, "backdropStatus", Glass.NoBackdrop)
        }

        function test_mode_data() {
            return [{ tag: "off", expected: Glass.Off }, { tag: "edge", expected: Glass.Edge },
                { tag: "shadow", expected: Glass.Shadow }, { tag: "vibrancy", expected: Glass.Vibrancy },
                { tag: "edge-shadow", expected: Glass.EdgeShadow },
                { tag: "darken-fill", expected: Glass.DarkenFill }]
        }

        function test_mode(data) {
            const theme = createTemporaryObject(macintosh, root)
            const glass = findChild(theme, "macintoshClockGlass") as GlassMask
            theme.clockAppearance = {adaptiveMode: data.tag}
            compare(glass.Glass.adaptiveMode, data.expected)
            theme.clockAppearance = ({})
            compare(glass.Glass.adaptiveMode, Glass.Shadow)
        }
    }
}
