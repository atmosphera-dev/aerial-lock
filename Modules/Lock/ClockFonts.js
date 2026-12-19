.pragma library

const styles = ["Thin", "ExtraLight", "Light", "Regular", "Medium", "SemiBold", "Bold", "ExtraBold", "Black"]
// These are also usable without a picker catalogue (e.g. a standalone theme).
const systemTile = "System font"
const clocklessThemes = Object.freeze(["Minimal"])
const themeDefaults = {
    Macintosh: { family: "Bebas Neue", file: "bebasneue/BebasNeue-Regular.ttf",
        weight: 400, style: "Regular", axes: {}, fallback: "Bebas Neue" },
    Clockwork: { family: "Outfit", file: "outfit/Outfit-Black.ttf",
        weight: 900, style: "Black", axes: {}, fallback: "sans-serif" },
    Enfield: { family: "Orbitron", file: "orbitron/Orbitron-VariableFont_wght.ttf",
        requestedWeight: 300, weight: 400, style: "", axes: { wght: 400 }, fallback: "sans-serif" },
    MaterialYou: { family: "Google Sans", file: "google-sans/GoogleSans-VariableFont_GRAD,opsz,wght.ttf",
        weight: 700, style: "", axes: { wght: 700 }, fallback: "Roboto, Inter, sans-serif" },
    Windows7: { family: "Segoe UI, Ubuntu, sans-serif", tile: systemTile, file: "", weight: 600,
        style: "", axes: {}, fallback: "Segoe UI, Ubuntu, sans-serif" }
}
const systemFace = { family: "sans-serif", tile: systemTile, file: "", weight: 400, style: "", axes: {}, fallback: "sans-serif" }

function themeHasClock(themeId) {
    return !clocklessThemes.includes(String(themeId || "").replace(/\.qml$/, ""))
}

function lookup(catalogue, family) {
    return catalogue.find(entry => entry.family === family) ?? null
}

function choiceForTheme(overrides, theme) {
    const id = theme.replace(/\.qml$/, "")
    const owns = Object.prototype.hasOwnProperty
    const choice = owns.call(overrides, id) ? overrides[id] : owns.call(overrides, theme) ? overrides[theme] : ""
    return typeof choice === "string" ? choice : ""
}

function fontTiles(catalogue, defaults = themeDefaults) {
    const families = catalogue.map(entry => entry.family)
    for (const standard of Object.values(defaults)) {
        const family = standard.tile ?? standard.family
        if (!families.includes(family)) families.push(family)
    }
    return families
}

function fontTileSpecimen(family, catalogue) {
    // Specimens identify a family, not the current theme's style. Retain
    // the stock Windows 7 stack on its System font tile.
    for (const [theme, standard] of Object.entries(themeDefaults)) {
        if ((standard.tile ?? standard.family) === family)
            return {theme, choice: "", weight: standard.weight}
    }
    return {theme: "", choice: family, weight: lookup(catalogue, family)?.clockWeight ?? 400}
}

function selectedFontTile(theme, choices, catalogue) {
    const effective = themeClockFace(theme, choiceForTheme(choices, theme), catalogue)
    return effective.choice || effective.tile || effective.family
}

function savedFontTile(theme, tile, catalogue) {
    return tile === selectedFontTile(theme, {}, catalogue) ? "" : tile
}

function themeClockFace(themeId, choice, catalogue) {
    const id = themeId.replace(/\.qml$/, "")
    const standard = Object.prototype.hasOwnProperty.call(themeDefaults, id) ? themeDefaults[id] : systemFace
    if (choice === systemTile)
        return Object.assign({}, systemFace, {choice, weight: standard.requestedWeight ?? standard.weight, fallback: ""})
    if (choice === themeDefaults.Clockwork.family)
        return Object.assign({}, themeDefaults.Clockwork, {choice})
    const entry = lookup(catalogue, choice)
    if (entry) {
        return Object.assign(face(catalogue, entry.family, standard.requestedWeight ?? standard.weight),
            { choice: entry.family, family: entry.family, fallback: standard.family })
    }
    return { file: standard.file, choice: "", tile: standard.tile, family: standard.family, weight: standard.weight,
        style: standard.style, axes: Object.assign({}, standard.axes), fallback: standard.fallback }
}

function resolve(overrides, theme, catalogue) {
    // Keep the legacy LockContext.fontFamily value for user themes and callers.
    const descriptor = themeClockFace(theme, choiceForTheme(overrides, theme), catalogue)
    return descriptor.file || descriptor.choice === systemTile ? descriptor.family : ""
}

function installedFamily(fallback, families) {
    // QML font.family takes one name, not a CSS family list.
    const stack = fallback.split(",").map(name => name.trim())
    return stack.find(name => families.includes(name)) ?? stack[stack.length - 1]
}

function snapWeight(requested, weights) {
    // Ascending weights resolve ties toward the lighter face.
    return weights.reduce((closest, weight) => Math.abs(requested - weight) < Math.abs(requested - closest)
        ? weight : closest)
}

function styleName(entry, weight) {
    // Some static faces report Thin/ExtraLight as OS/2 250/275.
    return entry.explicitStyle ? styles[weight / 100 - 1] : ""
}

function face(catalogue, family, requested) {
    const entry = lookup(catalogue, family)
    if (!entry)
        return { file: "", weight: requested, style: "", axes: {} }
    const weight = snapWeight(requested || entry.clockWeight, entry.weights)
    const style = styleName({ explicitStyle: !entry.variable }, weight)
    return { file: style ? entry.file.replace(/-Regular\.ttf$/, "-" + style + ".ttf") : entry.file,
        weight, style, axes: entry.variable ? { wght: weight } : {} }
}
