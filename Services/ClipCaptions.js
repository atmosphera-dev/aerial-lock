.pragma library

function captionMap(captions) {
    const result = ({})
    for (const caption of captions)
        result[String(caption.at)] = caption.text
    return result
}

function updatePoi(poi, position) {
    let at = -1
    let text = ""
    for (const key in poi.map) {
        const second = Number(key)
        if (second >= 0 && second <= position && second >= at) {
            at = second
            text = poi.map[key] || ""
        }
    }
    if (poi.text === text && poi.at === at)
        return false
    poi.text = text
    poi.at = at
    return true
}
