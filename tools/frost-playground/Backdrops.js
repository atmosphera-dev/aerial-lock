.pragma library

const scenes = [
    { kind: "scene", key: "day", name: "Alpine morning" },
    { kind: "scene", key: "night", name: "Starlit ridge" },
    { kind: "scene", key: "sunset", name: "Afterglow" },
    { kind: "scene", key: "sand", name: "White dunes" },
    { kind: "scene", key: "ocean", name: "Open water" },
    { kind: "scene", key: "stripes", name: "Test pattern (stripes)" }
]

const samplePending = -1
const sampleUnknown = -2

function sourceIdentity(entry) {
    return entry.kind + ":" + (entry.kind === "scene" ? entry.key : String(entry.url))
}

function cacheTitles(contents) {
    const titles = Object.create(null)
    try {
        const entries = JSON.parse(contents)?.index?.entries
        if (Array.isArray(entries)) {
            for (const entry of entries) {
                const name = entry?.metadata?.accessibilityLabel
                if (typeof name === "string" && name.trim())
                    titles[entry.key + ".media"] = name.trim()
            }
        }
    } catch (_) {
        // Missing/stale metadata does not stop the directory from being browsable.
    }
    return titles
}

function fileEntries(folder, kind, titles, folderUrl) {
    const result = []
    const directory = folderUrl ? String(folderUrl).replace(/\/$/, "") : null
    for (let i = 0; i < folder.count; ++i) {
        const file = folder.get(i, "fileName")
        const url = folder.get(i, "fileUrl")
        if (!file || !url)
            continue
        const key = String(url)
        if (directory !== null && key.slice(0, key.lastIndexOf("/")) !== directory)
            continue
        const stem = file.replace(/\.[^.]+$/, "")
        const name = kind === "video" ? (titles[file] ?? "Aerial " + stem.slice(0, 12)) : stem
        result.push({ kind, key, url, name })
    }
    return result
}

function fileUrl(path) {
    return "file://" + path.split("/").map(encodeURIComponent).join("/")
}

function imageFilters(extensions) {
    return extensions.map(extension => "*." + [...extension].map(letter => "[" + letter + letter.toUpperCase() + "]").join(""))
}

function wallpaperEntries(output) {
    return output.split("\0").filter(Boolean).sort().map(path => {
        const url = fileUrl(path)
        return { kind: "image", key: url, url, name: path.split("/").pop().replace(/\.[^.]+$/, "") }
    })
}

function uniqueEntries(entries) {
    const seen = new Set()
    return entries.filter(entry => {
        if (seen.has(entry.key))
            return false
        seen.add(entry.key)
        return true
    })
}

function cycle(index, delta, count) {
    return (index + delta + count) % count
}

function linearSrgb(channel) {
    const s = channel / 255
    return s <= 0.04045 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4)
}

function luminance(rgba) {
    let sum = 0
    for (let i = 0; i < rgba.length; i += 4)
        sum += 0.2126 * linearSrgb(rgba[i]) + 0.7152 * linearSrgb(rgba[i + 1])
            + 0.0722 * linearSrgb(rgba[i + 2])
    return sum / (rgba.length / 4)
}

function summary(index, count, light, error) {
    const classification = error ? "Unavailable" : light === sampleUnknown ? "Unknown" : light < 0 ? "Measuring..."
        : (light >= 0.35 ? "Light" : "Dark") + " (" + Math.round(light * 100) + "%)"
    return (index + 1) + " / " + count + "   |   " + classification
}
