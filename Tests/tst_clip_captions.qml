import QtQuick
import QtTest
import "../Services" as Services
import "../Services/ClipCaptions.js" as ClipCaptions

TestCase {
    name: "ClipCaptions"
    Services.LockContext { id: context }

    function test_resolvedCaptionBoundaries() {
        const poi = context.poi
        poi.map = ClipCaptions.captionMap([{at: 12.5, text: "Later waves"}, {at: 2, text: "A quiet shore"}])
        compare(ClipCaptions.updatePoi(poi, 1.999), false)
        compare(poi.text, "")
        compare(ClipCaptions.updatePoi(poi, 2), true)
        compare(poi.at, 2)
        compare(poi.text, "A quiet shore")
        compare(ClipCaptions.updatePoi(poi, 12.499), false)
        compare(ClipCaptions.updatePoi(poi, 12.5), true)
        compare(poi.at, 12.5)
        compare(poi.text, "Later waves")
        compare(ClipCaptions.updatePoi(poi, 3), true)
        compare(poi.text, "A quiet shore")
        poi.map = ClipCaptions.captionMap([])
        compare(ClipCaptions.updatePoi(poi, 3), true)
        compare(poi.at, -1)
        compare(poi.text, "")
    }
}
