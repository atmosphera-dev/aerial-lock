import QtQuick
import QtTest
import "../Fonts.js" as Fonts

TestCase {
    name: "FrostPlaygroundFonts"

    function test_snapWeight() {
        compare(Fonts.snapWeight(100, [200, 400, 700]), 200)
        compare(Fonts.snapWeight(900, [200, 400, 700]), 700)
        compare(Fonts.snapWeight(550, [200, 400, 700]), 400)
        compare(Fonts.snapWeight(300, [400]), 400)
        compare(Fonts.snapWeight(600, [400, 500, 600, 700]), 600)
    }

    function test_availableFamilies() {
        compare(Fonts.availableFamilies({}), [])
        const rows = Fonts.availableFamilies({
            "barlowcondensed/BarlowCondensed-Regular.ttf": "Barlow Condensed",
            "inter/InterVariable.ttf": "Inter Variable",
            "bebasneue/BebasNeue-Regular.ttf": "Bebas Neue"
        })
        compare(rows.map(entry => entry.label), ["Bebas Neue", "Inter Variable"])
        compare(rows[0].weights, [400])
        verify(rows[1].variable)
        verify(rows[1].weights.includes(100))
    }

    function test_sourcePaths() {
        const paths = Fonts.sourcePaths()
        compare(new Set(paths).size, paths.length)
        verify(paths.includes("inter/InterVariable.ttf"))
        verify(paths.includes("orbitron/Orbitron-VariableFont_wght.ttf"))
        compare(paths.length, 37)
        compare(paths[0], "bebasneue/BebasNeue-Regular.ttf")
        const loaded = {}
        for (const path of paths)
            loaded[path] = path
        compare(Fonts.availableFamilies(loaded)
            .map(entry => entry.label).sort(), ["Albert Sans", "Barlow Condensed", "Bebas Neue",
                "Chakra Petch", "Exo 2", "Google Sans", "IBM Plex Sans", "Inter Variable", "Manrope",
                "Noto Sans", "Orbitron (marked zero)", "Poppins", "Quicksand", "Raleway", "Rubik", "Urbanist"])
    }

    function test_styleName() {
        compare(Fonts.styleName({ explicitStyle: true }, 200), "ExtraLight")
        compare(Fonts.styleName({ variable: true }, 200), "")
    }

    function test_openTypeFeatures() {
        compare(Fonts.parseFeatures(""), {})
        compare(Fonts.parseFeatures(" zero=0, ss01=1 cv01=12 "), { zero: 0, ss01: 1, cv01: 12 })
        compare(Fonts.parseFeatures("zero=1 zero=0"), { zero: 0 })
        for (const text of ["zero", "zero=-1", "ss1=1", "zero=4294967296", "zero=1 oops"])
            compare(Fonts.parseFeatures(text), null)
        compare(Fonts.setFeature({ ss01: 1, zero: 0 }, "zero", undefined), "ss01=1")
        compare(Fonts.setFeature({ ss01: 1 }, "zero", 0), "ss01=1, zero=0")
    }

    function test_resolvedDescription() {
        compare(Fonts.resolvedDescription({ family: "Inter Variable", styleName: "Bold", weight: 700 }),
            "Inter Variable / Bold / 700")
        compare(Fonts.resolvedDescription({ family: "Inter Variable", styleName: "", weight: 600 }),
            "Inter Variable / unnamed style / 600")
    }
}
