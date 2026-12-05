import QtQuick
import QtTest
import "../Values.js" as Values

TestCase {
    name: "FrostPlaygroundValues"

    function test_presetAdjustments() {
        compare(Values.presetAdjustments(20), { frostOpacity: 0.2, adaptiveMode: "off" })
        compare(Values.presetAdjustments(78), {
            frostPigment: "#a6bacd", frostOpacity: 0.78, frostBlurRadius: 48,
            frostSaturationLift: 0, frostBrightnessLift: 0, frostEdgeOpacity: 0, adaptiveMode: "off"
        })
    }

    function test_adaptivePresets() {
        const defaults = { adaptivePivot: 0.55, adaptiveEdgeStrength: 0.65,
            adaptiveShadowStrength: 0.60, adaptiveVibrancyStrength: 0.60,
            adaptiveEdgeShadowStrength: 0.62, adaptiveDarkenStrength: 0.55 }
        const modes = Values.adaptiveModes()
        compare(modes.map(mode => mode.value), ["off", "edge", "shadow", "vibrancy", "edge-shadow", "darken-fill"])
        compare(Values.adaptivePreset("off", defaults), { adaptiveMode: "off", adaptivePivot: 0.55 })
        for (const mode of modes.slice(1)) {
            const preset = Values.adaptivePreset(mode.value, defaults)
            compare(preset.adaptiveMode, mode.value)
            compare(preset.adaptivePivot, defaults.adaptivePivot)
            compare(preset[mode.strengthKey], defaults[mode.strengthKey])
            compare(Object.keys(preset).length, 3)
        }
        compare(Values.adaptiveMode("invalid").value, "off")
    }

    function test_macAerialPresets() {
        compare(Values.macAerialPresets(), [
            { label: "Mac Aerial (exact)", value: "mac" },
            { label: "Frost + Mac shadow", value: "frost-mac" },
            { label: "Frost + Mac shadow, adaptive", value: "frost-mac-adaptive" }
        ])
        const shadow = { dropShadowEnabled: true, shadowRadius: 3, shadowOffsetY: 2, shadowOpacity: 0.6 }
        compare(Values.macAerialPreset("mac"), Object.assign({}, shadow, {
            glassEnabled: false, frostOpacity: 0.6, frostBlurRadius: 0, frostEdgeOpacity: 0,
            showDate: false, adaptiveMode: "off"
        }))
        compare(Values.macAerialPreset("frost-mac"), Object.assign({}, shadow, { adaptiveMode: "off" }))
        compare(Values.macAerialPreset("frost-mac-adaptive"), Object.assign({}, shadow, {
            adaptiveMode: "shadow", adaptiveShadowStrength: 1
        }))
        compare(Values.macAerialPreset("invalid"), {})
    }

    function test_serializeTaskbar() {
        compare(Values.serializeTaskbar(0, "Starlit ridge", "", false),
            "taskbarBlurRadius: 0\n// Backdrop: Starlit ridge")
        compare(Values.serializeTaskbar(37, "Aerial", "file:///clip.mp4", true),
            'taskbarBlurRadius: 37\n// Backdrop: Aerial "file:///clip.mp4" (moving)')
    }

    function test_backdropCommentIsSingleLine() {
        compare(Values.backdropComment("a\nb\rc\u2028d\u2029e", "line\nbreak", true),
            '// Backdrop: a\\nb\\rc\\u2028d\\u2029e "line\\nbreak" (moving)')
    }

    function test_serialize() {
        const frost = {
            glassEnabled: true, dropShadowEnabled: true, shadowRadius: 3, shadowOffsetY: 2, shadowOpacity: 0.60,
            frostPigment: Qt.rgba(1, 1, 1, 1), frostOpacity: 0.2, frostBlurRadius: 8,
            frostSaturationLift: 0.12, frostBrightnessLift: 0.035,
            frostEdgePigment: Qt.rgba(0, 0, 0, 1), frostEdgeOpacity: 0.4,
            frostEdgeWidth: 1, tintShadeFactor: 1, adaptiveMode: "edge-shadow",
            adaptiveEdgeStrength: 0.65, adaptiveShadowStrength: 0.60, adaptiveVibrancyStrength: 0.60,
            adaptiveEdgeShadowStrength: 0.62, adaptiveDarkenStrength: 0.55, adaptivePivot: 0.6, fontPixelSize: 144,
            fontFamily: "Google Sans", fontWeight: 600, fontStyleName: "", fontAxes: { wght: 600 },
            fontFeatures: { zero: 0, ss01: 1 },
            dateText: "Friday, December 4"
        }
        compare(Values.serialize(frost, "Open water", "", true), [
            "glassEnabled: true",
            'frostPigment: "#ffffff"', "frostOpacity: 0.2", "frostBlurRadius: 8",
            "frostSaturationLift: 0.12", "frostBrightnessLift: 0.035",
            'frostEdgePigment: "#000000"', "frostEdgeOpacity: 0.4", "frostEdgeWidth: 1",
            "tintShadeFactor: 1", "dropShadowEnabled: true", "shadowRadius: 3", "shadowOffsetY: 2",
            "shadowOpacity: 0.6", 'adaptiveMode: "edge-shadow"', "adaptiveEdgeStrength: 0.65",
            "adaptiveShadowStrength: 0.6", "adaptiveVibrancyStrength: 0.6", "adaptiveEdgeShadowStrength: 0.62",
            "adaptiveDarkenStrength: 0.55", "adaptivePivot: 0.6",
            "fontPixelSize: 144", 'fontFamily: "Google Sans"', "fontWeight: 600",
            'fontStyleName: ""', 'fontAxes: ({"wght":600})',
            'fontFeatures: ({"zero":0,"ss01":1})',
            "// Date: on", "// Backdrop: Open water (moving)"
        ].join("\n"))

        frost.dateText = ""
        frost.adaptiveMode = "off"
        verify(Values.serialize(frost, "Image", "", false).includes('\nadaptiveMode: "off"\n'))
        verify(Values.serialize(frost, "Image", 'file:///a "b".png', false)
            .endsWith('// Date: off\n// Backdrop: Image "file:///a \\"b\\".png"'))
    }

    function test_serializeClockwork() {
        const theme = { clockGlassTint: 0.45, numberShadowRadius: 4, numberShadowOffsetY: -2, numberShadowOpacity: 0.6 }
        compare(Values.serializeClockwork(theme, "Alpine morning", "", false),
            "clockGlassTint: 0.45\nnumberShadowRadius: 4\nnumberShadowOffsetY: -2\nnumberShadowOpacity: 0.6\n// Backdrop: Alpine morning")
    }
}
