import QtQuick
import QtTest
import GlassQml
import "../Modules/Lock" as LockModule

Rectangle {
    id: root
    width: 320
    height: 420
    color: "black"

    Component {
        id: frostComponent
        GlassMask {
            id: glass
            x: 20
            y: 20
            property string text: ""
            property string dateText: ""
            Glass.adaptiveMode: Glass.Off

            Column {
                component GlyphRun: Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: text.length > 0
                    font.family: LockModule.MacintoshFonts.clockFamily
                    font.pixelSize: 340
                    textFormat: Text.PlainText
                    renderType: Text.CurveRendering
                    color: glass.contentColor
                }
                GlyphRun { objectName: "date"; text: glass.dateText }
                GlyphRun { objectName: "clock"; text: glass.text }
            }
        }
    }

    TestCase {
        name: "MacintoshGlyphCurves"
        when: windowShown

        function test_roundedRim_data() {
            return [{tag: "clock", text: "09", dateText: "", glyphRun: "clock"},
                    {tag: "date", text: "", dateText: "09", glyphRun: "date"}]
        }

        function test_roundedRim(data) {
            if (root.GraphicsInfo.shaderType !== GraphicsInfo.RhiShader)
                skip("Requires the native shader renderer")

            const frost = createTemporaryObject(frostComponent, root, {text: data.text, dateText: data.dateText})
            verify(frost.materialActive)
            const glyphs = findChild(frost, data.glyphRun) as Text
            verify(glyphs !== null)
            tryCompare(glyphs.fontInfo, "family", "Bebas Neue")
            verify(waitForRendering(frost))
            const actual = grabImage(root)

            // Change only the glyph rasterizer for the reference. The native
            // rasterizer uses the font outlines at output scale, not the
            // distance-field atlas. Keep the crop, tint and 1 px rim identical.
            glyphs.renderType = Text.NativeRendering
            verify(waitForRendering(frost))
            const reference = grabImage(root)
            compare(actual.width, reference.width)
            compare(actual.height, reference.height)

            let error = 0
            let ink = 0
            let peak = 0
            for (let y = 0; y < reference.height; ++y) {
                for (let x = 0; x < reference.width; ++x) {
                    const expected = reference.red(x, y)
                    error += Math.abs(actual.red(x, y) - expected)
                    ink += expected
                    peak = Math.max(peak, expected)
                }
            }
            verify(peak > 90, "Reference must contain the bright rim, not just the 25% fill")
            // Straight edges and opaque interiors already agree; the long
            // facets displace enough coverage at both the outer curves and
            // counters to exceed this tolerance for rasterizer AA differences.
            const relativeError = error / ink
            verify(relativeError < 0.025,
                `Frosted contour differs from the antialiased reference by ${(relativeError * 100).toFixed(2)}%`)
        }
    }
}
