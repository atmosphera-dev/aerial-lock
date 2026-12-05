pragma ComponentBehavior: Bound
import QtQuick
import QtTest
import ".." as Playground
import "../Fonts.js" as Fonts
import "../Lock" as Lock

Item {
    id: fixture
    width: 850
    height: 600

    Playground.FontPicker {
        id: picker
        anchors.right: parent.right
        width: 350
    }

    Playground.FontFeatures {
        id: featureControl
        y: 170
        width: 350
    }

    Rectangle {
        id: specimen
        width: 490
        height: 160
        color: "black"

        Lock.FrostedText {
            id: clock
            anchors.centerIn: parent
            text: "10:26"
            fontPixelSize: 100
            fontFamily: picker.family
            fontWeight: picker.weight
            fontStyleName: picker.styleName
            fontAxes: picker.axes
            fontFeatures: featureControl.features
            frostOpacity: 1
            glassEnabled: false
            dropShadowEnabled: false
        }
    }

    TestCase {
        name: "FrostFontPicker"
        when: windowShown

        function initTestCase() {
            tryCompare(picker.catalog, "readyCount", Fonts.sourcePaths().length)
            compare(picker.text, "Bebas Neue")
            compare(picker.weight, Font.Normal)
            compare(clock.resolvedFont.family, "Bebas Neue")
            compare(clock.resolvedFont.weight, Font.Normal)
        }

        function test_keyboardRendersEveryBundledFamily() {
            picker.reset(700)
            mouseClick(picker)
            tryCompare(picker, "browsing", true)
            waitForRendering(specimen)
            compare(clock.resolvedFont.family, "Bebas Neue")
            const defaultFrame = grabImage(specimen)
            const slider = findChild(picker, "clockWeightSlider")
            verify(slider !== null)
            for (let index = 1; index < picker.catalog.rows.length; index++) {
                const entry = picker.catalog.rows[index]
                keyClick(Qt.Key_Down)
                compare(picker.family, entry.family)
                compare(picker.weight, Fonts.snapWeight(700, entry.weights))
                fuzzyCompare(slider.value, entry.weights.indexOf(picker.weight) / Math.max(1, entry.weights.length - 1), 0.001)
                compare(picker.browsing, true)
                waitForRendering(specimen)
                compare(clock.resolvedFont.family, entry.family)
                tryVerify(() => !grabImage(specimen).equals(defaultFrame), 1000,
                    entry.label + " rendered as Bebas Neue")
            }
            const last = picker.catalog.rows.length - 1
            keyClick(Qt.Key_Down)
            compare(picker.family, picker.catalog.rows[last].family)
            keyClick(Qt.Key_Up)
            compare(picker.family, picker.catalog.rows[last - 1].family)
            keyClick(Qt.Key_Escape)
            tryCompare(picker, "browsing", false)
        }

        function test_openTypeChangesRenderedZero() {
            picker.reset(700)
            mouseClick(picker)
            tryCompare(picker, "browsing", true)
            const rows = picker.catalog.rows
            const inter = rows.findIndex(entry => entry.label === "Inter Variable")
            verify(inter > 0)
            for (let index = 0; index < inter; index++)
                keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Escape)
            tryCompare(picker, "browsing", false)
            compare(clock.resolvedFont.family, "Inter Variable")
            verify(clock.resolvedFont.weight >= 600)
            const field = findChild(featureControl, "featureField")
            field.text = "zero=0"
            compare(clock.fontFeatures, { zero: 0 })
            waitForRendering(specimen)
            const plain = grabImage(specimen)
            field.text = "zero=1"
            compare(clock.fontFeatures, { zero: 1 })
            waitForRendering(specimen)
            verify(!grabImage(specimen).equals(plain), "Inter zero feature should change the glyph")
            field.text = "zero="
            compare(clock.fontFeatures, { zero: 1 })
            field.text = ""
            compare(clock.fontFeatures, {})
        }

        function test_weightSnapsAndChangesRenderedInk() {
            picker.reset(700)
            mouseClick(picker)
            tryCompare(picker, "browsing", true)
            const urbanist = picker.catalog.rows.findIndex(entry => entry.label === "Urbanist")
            verify(urbanist > 0)
            for (let index = 0; index < urbanist; index++)
                keyClick(Qt.Key_Down)
            compare(picker.family, "Urbanist")
            const slider = findChild(picker, "clockWeightSlider")
            verify(slider !== null)
            slider.forceActiveFocus()
            for (let index = 0; index < 6; index++)
                keyClick(Qt.Key_Left)
            compare(picker.weight, 100)
            waitForRendering(specimen)
            const thin = grabImage(specimen)
            for (let index = 0; index < 8; index++)
                keyClick(Qt.Key_Right)
            compare(picker.weight, 900)
            waitForRendering(specimen)
            verify(!grabImage(specimen).equals(thin), "Urbanist should render at both axis endpoints")
            keyClick(Qt.Key_Escape)
            tryCompare(picker, "browsing", false)
        }
    }
}
