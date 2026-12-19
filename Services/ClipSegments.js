.pragma library

function captionEntries(poiMap, durationSec) {
    const byTime = new Map()
    for (const key of Object.keys(poiMap ?? {})) {
        const at = Number(key)
        if (key.trim() && Number.isFinite(at) && at >= 0 && at < durationSec)
            byTime.set(at, {at, text: poiMap[key]})
    }
    return Array.from(byTime.values()).sort((a, b) => a.at - b.at)
}

function fallbackDuration(poiMap) {
    const entries = captionEntries(poiMap, Infinity)
    return Math.max(60, (entries[entries.length - 1]?.at ?? 0) + 3)
}

function clipSegment(start, end, caption, stillTimeSec) {
    const useMainStill = Number.isFinite(stillTimeSec) && stillTimeSec >= start && stillTimeSec < end
    const span = end - start
    return {
        start, end, durationMs: Math.round(span * 1000),
        sampleAt: !caption && useMainStill ? stillTimeSec : start + Math.min(0.3, span / 4),
        captionAt: caption?.at ?? 0, text: caption?.text ?? "", useMainStill
    }
}

function buildClipSegments(poiMap, durationSec, stillTimeSec) {
    if (!Number.isFinite(durationSec) || durationSec <= 0)
        return []
    const entries = captionEntries(poiMap, durationSec)
    if (entries.length === 0)
        return [clipSegment(0, durationSec, null, stillTimeSec)]

    const segments = []
    const hasOpening = entries[0].at > 2
    if (hasOpening)
        segments.push(clipSegment(0, entries[0].at, null, stillTimeSec))
    for (let i = 0; i < entries.length; ++i) {
        const start = i === 0 && !hasOpening ? 0 : entries[i].at
        const end = entries[i + 1]?.at ?? durationSec
        if (end > start)
            segments.push(clipSegment(start, end, entries[i], stillTimeSec))
    }
    return segments
}

function segmentIndexForPosition(segments, positionSec) {
    if (segments.length === 0)
        return -1
    if (positionSec < 0)
        return 0
    const index = segments.findIndex(segment => segment.start <= positionSec && positionSec < segment.end)
    return index < 0 ? segments.length - 1 : index
}
