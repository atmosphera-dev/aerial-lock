import QtQuick
import QtTest
import "../Modules/Lock" as LockModule

TestCase {
    id: tests
    name: "StillSlideshow"
    property var catalogue: ({})
    property var requests: []
    property var released: []
    property int cancels: 0
    property int clears: 0

    QtObject {
        id: sources
        function slideshowInfo(path) { return tests.catalogue[path] }
    }
    QtObject {
        id: extractor
        signal frameReady(int requestId, string imageUrl, real durationSec, real actualAt, color accent)
        signal durationReady(int requestId, real durationSec)
        signal accentReady(int requestId, color accent)
        signal frameFailed(int requestId, string reason)
        function requestFrame(id, path, start, end) { tests.record({id, path, start, end, type: "frame"}) }
        function requestDuration(id, path) { tests.record({id, path, type: "duration"}) }
        function sampleFileAccent(id, path) { tests.record({id, path, type: "accent"}) }
        function cancel() { tests.cancels++ }
        function releaseGeneration(id) { tests.released = tests.released.concat(id) }
        function clearAll() { tests.clears++ }
    }
    Component {
        id: slideshowComponent
        LockModule.StillSlideshow {
            extractor: tests.extractorFixture
            sourceCache: sources
        }
    }
    readonly property alias extractorFixture: extractor
    SignalSpy { id: displayed; signalName: "clipDisplayed" }

    function record(request) { requests = requests.concat(request) }
    function init() {
        failOnWarning(/.*/)
        catalogue = ({})
        requests = []
        cancels = 0
        clears = 0
        released = []
    }

    function begin(playlist, initialMedia = null) {
        const slide = createTemporaryObject(slideshowComponent, tests, {
            playlist: playlist.map(path => ({kind: "file", path})), initialMedia
        })
        verify(slide)
        slide.active = true
        return slide
    }

    function lastRequest(type) {
        const matches = requests.filter(request => request.type === type)
        verify(matches.length > 0, "No " + type + " request")
        return matches[matches.length - 1]
    }

    function publish(request, duration, at, accent) {
        extractor.frameReady(request.id, "image://aerial-segment-still/" + request.id, duration, at, accent)
    }

    function ready(slide) {
        tryVerify(() => !!slide.candidateFrame)
        slide.imageReady(slide.candidateFrame.token)
    }

    function test_prefetchedFramesCommitWithTheirCaptions() {
        catalogue = {"/bands": {duration: 3, poi: {0: "Red", 1: "Green", 2: "Blue"}}}
        const slide = begin(["/bands"])
        displayed.target = slide
        displayed.clear()
        const first = lastRequest("frame")
        compare(first.start, 0)
        compare(first.end, 1)
        publish(first, 3, 0, "red")
        compare(slide.currentFrame, null)
        ready(slide)
        compare(slide.currentFrame.caption, "Red")
        compare(slide.accentColor, Qt.color("red"))
        const second = lastRequest("frame")
        compare(second.start, 1)
        compare(second.end, 2)
        publish(second, 3, 1, "lime")
        ready(slide)
        compare(slide.currentFrame.caption, "Red")
        tryVerify(() => slide.currentFrame.caption === "Green")
        compare(slide.accentColor, Qt.color("lime"))
        verify(slide.previousFrame)
        const third = lastRequest("frame")
        compare(third.start, 2)
        compare(third.end, 3)
        publish(third, 3, 2, "blue")
        ready(slide)
        verify(released.includes(first.id))
        tryVerify(() => slide.currentFrame.caption === "Blue")
        compare(slide.accentColor, Qt.color("blue"))
        compare(displayed.count, 1)
        compare(displayed.signalArguments[0][0], "/bands")
    }

    function test_unsegmentedStillSpansWholeClip() {
        catalogue = {"/clip": {duration: 48, poi: {}}}
        const slide = begin(["/clip"])
        const request = lastRequest("frame")
        compare(request.start, 0)
        compare(request.end, 48)
        publish(request, 48, 0.3, "red")
        ready(slide)
        compare(slide.currentFrame.caption, "")
        compare(slide.currentFrame.duration, 48)
        compare(slide.currentActualAt, 0.3)
        compare(slide.currentFrame.end - slide.currentFrame.start, 48)
    }

    function test_legacyDurationRebasesWithoutReplacingSavedOpening() {
        catalogue = {"/legacy": {duration: 0, poi: {120: "Later"}, stillPath: "/saved.jpg", stillTime: 0.4}}
        const slide = begin(["/legacy"])
        const duration = lastRequest("duration")
        const accent = lastRequest("accent")
        extractor.accentReady(accent.id, "blue")
        ready(slide)
        compare(slide.currentFrame.url, "file:///saved.jpg")
        compare(slide.currentFrame.caption, "")
        compare(slide.currentFrame.end, 120)
        verify(slide.remainingMs <= 120000)
        extractor.durationReady(duration.id, 240)
        compare(slide.currentFrame.url, "file:///saved.jpg")
        compare(slide.currentFrame.duration, 240)
        const next = lastRequest("frame")
        compare(next.start, 120)
        compare(next.end, 240)
    }

    function test_dpmsPausesAndReissuesCancelledPrefetch() {
        catalogue = {"/clip": {duration: 2, poi: {0: "First", 1: "Second"}}}
        const slide = begin(["/clip"])
        publish(lastRequest("frame"), 2, 0, "red")
        ready(slide)
        const cancelled = lastRequest("frame")
        compare(cancelled.start, 1)
        slide.dpmsPaused = true
        const remaining = slide.remainingMs
        verify(remaining > 0)
        compare(cancels, 1)
        publish(cancelled, 2, 1, "blue")
        compare(slide.candidateFrame, null)
        wait(1100)
        compare(slide.remainingMs, remaining)
        compare(slide.currentFrame.caption, "First")
        slide.dpmsPaused = false
        const reissued = lastRequest("frame")
        compare(reissued.start, 1)
        verify(reissued.id !== cancelled.id)
        publish(reissued, 2, 1, "blue")
        ready(slide)
        tryVerify(() => slide.currentFrame.caption === "Second")
    }

    function test_handoffUsesClipTwoPositionAndFreezesUntilVideoPresents() {
        catalogue = {"/one": {duration: 20}, "/two": {duration: 40, poi: {0: "Start", 10: "Middle"}}}
        const slide = begin(["/one", "/two"], {path: "/two", position: 16})
        const frame = lastRequest("frame")
        compare(frame.path, "/two")
        compare(frame.start, 16)
        compare(frame.end, 40)
        publish(frame, 40, 17, "blue")
        ready(slide)
        compare(slide.currentFrame.caption, "Middle")
        compare(slide.currentClipPath, "/two")
        compare(slide.currentActualAt, 17)
        compare(slide.currentFrame.position, 16)
        verify(slide.remainingMs <= 24000)
        slide.active = false
        compare(slide.currentClipPath, "/two")
        compare(slide.currentActualAt, 17)
        compare(clears, 0)
        slide.videoPresented()
        compare(slide.currentClipPath, "")
        compare(clears, 1)
    }

    function test_failsOnePassThenStops() {
        catalogue = {"/broken": {duration: 0.1}, "/also-broken": {duration: 0.1}}
        const slide = begin(["/broken", "/also-broken"])
        extractor.frameFailed(lastRequest("frame").id, "fixture")
        tryVerify(() => lastRequest("frame").path === "/also-broken")
        extractor.frameFailed(lastRequest("frame").id, "fixture")
        tryCompare(slide, "exhausted", true)
        compare(slide.currentFrame, null)
        compare(requests.length, 2)
    }
}
