.pragma library

const modes = [
    { label: "Off", value: "off" },
    { label: "Edge", value: "edge", strengthKey: "adaptiveEdgeStrength" },
    { label: "Shadow", value: "shadow", strengthKey: "adaptiveShadowStrength" },
    { label: "Vibrancy", value: "vibrancy", strengthKey: "adaptiveVibrancyStrength" },
    { label: "Edge + Shadow", value: "edge-shadow", strengthKey: "adaptiveEdgeShadowStrength" },
    { label: "Darken fill", value: "darken-fill", strengthKey: "adaptiveDarkenStrength" }
]

function adaptiveModes() {
    return modes
}

function adaptiveMode(value) {
    return modes.find(mode => mode.value === value) ?? modes[0]
}

function adaptivePreset(value, defaults) {
    const mode = adaptiveMode(value)
    const preset = { adaptiveMode: mode.value, adaptivePivot: defaults.adaptivePivot }
    if (mode.strengthKey)
        preset[mode.strengthKey] = defaults[mode.strengthKey]
    return preset
}

function presetAdjustments(preset) {
    if (preset === 78) {
        return {
            frostPigment: "#a6bacd", frostOpacity: 0.78, frostBlurRadius: 48,
            frostSaturationLift: 0, frostBrightnessLift: 0, frostEdgeOpacity: 0, adaptiveMode: "off"
        }
    }
    return { frostOpacity: preset / 100, adaptiveMode: "off" }
}

const macPresets = [
    { label: "Mac Aerial (exact)", value: "mac" },
    { label: "Frost + Mac shadow", value: "frost-mac" },
    { label: "Frost + Mac shadow, adaptive", value: "frost-mac-adaptive" }
]

function macAerialPresets() {
    return macPresets
}

function macAerialPreset(value) {
    const shadow = { dropShadowEnabled: true, shadowRadius: 3, shadowOffsetY: 2, shadowOpacity: 0.60 }
    switch (value) {
    case "mac":
        return Object.assign(shadow, { glassEnabled: false, frostOpacity: 0.60,
            frostBlurRadius: 0, frostEdgeOpacity: 0, showDate: false, adaptiveMode: "off" })
    case "frost-mac":
        return Object.assign(shadow, { adaptiveMode: "off" })
    case "frost-mac-adaptive":
        return Object.assign(shadow, { adaptiveMode: "shadow", adaptiveShadowStrength: 1 })
    default:
        return {}
    }
}

function escapeLineSeparators(text) {
    const escapes = { "\n": "\\n", "\r": "\\r", "\u2028": "\\u2028", "\u2029": "\\u2029" }
    return text.replace(/[\n\r\u2028\u2029]/g, separator => escapes[separator])
}

function backdropComment(backdrop, detail, moving) {
    return "// Backdrop: " + escapeLineSeparators(String(backdrop))
        + (detail ? " " + escapeLineSeparators(JSON.stringify(detail)) : "")
        + (moving ? " (moving)" : "")
}

function serializeTaskbar(radius, backdrop, detail, moving) {
    return "taskbarBlurRadius: " + radius + "\n" + backdropComment(backdrop, detail, moving)
}

function serializeClockwork(theme, backdrop, detail, moving) {
    return ["clockGlassTint: " + theme.clockGlassTint,
        "numberShadowRadius: " + theme.numberShadowRadius,
        "numberShadowOffsetY: " + theme.numberShadowOffsetY,
        "numberShadowOpacity: " + theme.numberShadowOpacity,
        backdropComment(backdrop, detail, moving)].join("\n")
}

function serialize(frost, backdrop, detail, moving) {
    return [
        "glassEnabled: " + frost.glassEnabled,
        "frostPigment: " + JSON.stringify(String(frost.frostPigment)),
        "frostOpacity: " + frost.frostOpacity,
        "frostBlurRadius: " + frost.frostBlurRadius,
        "frostSaturationLift: " + frost.frostSaturationLift,
        "frostBrightnessLift: " + frost.frostBrightnessLift,
        "frostEdgePigment: " + JSON.stringify(String(frost.frostEdgePigment)),
        "frostEdgeOpacity: " + frost.frostEdgeOpacity,
        "frostEdgeWidth: " + frost.frostEdgeWidth,
        "tintShadeFactor: " + frost.tintShadeFactor,
        "dropShadowEnabled: " + frost.dropShadowEnabled,
        "shadowRadius: " + frost.shadowRadius,
        "shadowOffsetY: " + frost.shadowOffsetY,
        "shadowOpacity: " + frost.shadowOpacity,
        "adaptiveMode: " + JSON.stringify(frost.adaptiveMode),
        ...modes.slice(1).map(mode => mode.strengthKey + ": " + frost[mode.strengthKey]),
        "adaptivePivot: " + frost.adaptivePivot,
        "fontPixelSize: " + frost.fontPixelSize,
        "fontFamily: " + JSON.stringify(frost.fontFamily),
        "fontWeight: " + frost.fontWeight,
        "fontStyleName: " + JSON.stringify(frost.fontStyleName),
        "fontAxes: (" + JSON.stringify(frost.fontAxes) + ")",
        "fontFeatures: (" + JSON.stringify(frost.fontFeatures) + ")",
        "// Date: " + (frost.dateText.length ? "on" : "off"),
        backdropComment(backdrop, detail, moving)
    ].join("\n")
}
