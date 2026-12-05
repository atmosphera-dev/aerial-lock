.pragma library

const steps = [100, 200, 300, 400, 500, 600, 700, 800, 900]
const styles = ["Thin", "ExtraLight", "Light", "Regular", "Medium", "SemiBold", "Bold", "ExtraBold", "Black"]
const groups = [
    ["Condensed and tall", [
        staticFaces("Bebas Neue", "bebasneue/BebasNeue", 400, 400),
        staticFaces("Barlow Condensed", "barlowcondensed/BarlowCondensed", 100, 900)
    ]],
    ["Geometric and modern", [
        variable("Urbanist", "urbanist/Urbanist[wght].ttf", 100, 900),
        variable("Albert Sans", "albertsans/AlbertSans[wght].ttf", 100, 900),
        staticFaces("Poppins", "poppins/Poppins", 100, 900)
    ]],
    ["Rounded and soft", [
        variable("Quicksand", "quicksand/Quicksand[wght].ttf", 300, 700),
        variable("Rubik", "rubik/Rubik[wght].ttf", 300, 900)
    ]],
    ["Tech and display", [
        staticFaces("Chakra Petch", "chakrapetch/ChakraPetch", 200, 700),
        variable("Exo 2", "exo2/Exo2[wght].ttf", 100, 900),
        variable("Orbitron (marked zero)", "orbitron/Orbitron-VariableFont_wght.ttf", 400, 900)
    ]],
    ["Light and elegant", [
        variable("Raleway", "raleway/Raleway[wght].ttf", 100, 900)
    ]],
    ["General-purpose sans", [
        variable("Google Sans", "google-sans/GoogleSans-VariableFont_GRAD,opsz,wght.ttf", 400, 700),
        variable("Inter Variable", "inter/InterVariable.ttf", 100, 900),
        variable("IBM Plex Sans", "ibmplexsans/IBMPlexSansVariable.ttf", 100, 700),
        variable("Manrope", "manrope/ManropeVariable.ttf", 200, 800),
        variable("Noto Sans", "notosans/NotoSans[wdth,wght].ttf", 100, 900)
    ]]
]

function weightRange(minimum, maximum) {
    return steps.filter(weight => weight >= minimum && weight <= maximum)
}

function variable(label, source, minimum, maximum) {
    return { label, weights: weightRange(minimum, maximum), paths: [source], variable: true }
}

function staticFaces(label, prefix, minimum, maximum) {
    const weights = weightRange(minimum, maximum)
    return { label, weights, paths: weights.map(weight => prefix + "-" + styles[steps.indexOf(weight)] + ".ttf"),
        variable: false }
}

function sourcePaths() {
    const paths = []
    for (const [, entries] of groups) {
        for (const entry of entries)
            paths.push(...entry.paths)
    }
    return paths
}

function availableFamilies(loaded) {
    const rows = []
    for (const [group, entries] of groups) {
        for (const entry of entries) {
            if (entry.paths.every(path => loaded[path]))
                rows.push({ label: entry.label, group, family: loaded[entry.paths[0]],
                    weights: entry.weights, variable: entry.variable, explicitStyle: !entry.variable })
        }
    }
    return rows
}

function snapWeight(requested, weights) {
    // Ascending weights resolve ties toward the lighter face.
    return weights.reduce((closest, weight) => Math.abs(requested - weight) < Math.abs(requested - closest)
        ? weight : closest)
}

function styleName(entry, weight) {
    // Some static fonts advertise Thin/ExtraLight as OS/2 250/275. Use the
    // actual style name to select that file, at its advertised CSS weight.
    return entry.explicitStyle ? styles[steps.indexOf(weight)] : ""
}

function parseFeatures(text) {
    const features = {}
    if (!text.trim())
        return features
    for (const pair of text.trim().split(/[\s,]+/)) {
        const match = /^([A-Za-z0-9]{4})=(\d+)$/.exec(pair)
        if (!match || Number(match[2]) > 0xffffffff)
            return null
        features[match[1]] = Number(match[2])
    }
    return features
}

function setFeature(features, tag, value) {
    const updated = Object.assign({}, features)
    if (value === undefined)
        delete updated[tag]
    else
        updated[tag] = value
    return Object.keys(updated).sort().map(key => key + "=" + updated[key]).join(", ")
}

function resolvedDescription(info) {
    return info.family + " / " + (info.styleName || "unnamed style") + " / " + info.weight
}
