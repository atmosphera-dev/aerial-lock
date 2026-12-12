.pragma library

const darkTones = [
    { name: qsTr("Black"), value: "#000000" }, { name: qsTr("Graphite"), value: "#1F2124" },
    { name: qsTr("Slate"), value: "#2B3138" }, { name: qsTr("Midnight"), value: "#101A33" },
    { name: qsTr("Deep sea"), value: "#0E2A33" }, { name: qsTr("Forest"), value: "#13261C" },
    { name: qsTr("Aubergine"), value: "#2A1630" }, { name: qsTr("Oxblood"), value: "#2E1214" }
]

function hex(color) {
    return "#" + [color.r, color.g, color.b].map(c => Math.round(c * 255).toString(16).padStart(2, "0")).join("").toUpperCase()
}

function ink(color) {
    const linear = c => c <= 0.04045 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4)
    const luminance = 0.2126 * linear(color.r) + 0.7152 * linear(color.g) + 0.0722 * linear(color.b)
    return luminance > 0.19 ? "#111417" : "#ffffff"
}

function detail(color) {
    const value = hex(color)
    const tone = darkTones.find(entry => entry.value === value)
    return tone ? qsTr("%1, %2").arg(tone.name).arg(value) : value
}
