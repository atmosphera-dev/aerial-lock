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

    // Three captions, with the second still requested but not delivered.
    function beginWithPendingStill() {
        catalogue = {"/bands": {duration: 60, poi: {0: "Red", 0.2: "Green", 0.4: "Blue"}}}
        const slide = begin(["/bands"])
        publish(lastRequest("frame"), 60, 0, "red")
        ready(slide)
        compare(slide.currentFrame.caption, "Red")
        compare(lastRequest("frame").start, 0.2)
        return slide
    }

    function test_pendingStillKeepsItsSegmentUntilItCommits() {
        const slide = beginWithPendingStill()
        const pending = lastRequest("frame")
        wait(700) // Past the ends of both Red and Green.
        compare(slide.currentFrame.caption, "Red")
        compare(lastRequest("frame").id, pending.id)
        compare(cancels, 0)
        publish(pending, 60, 0.2, "lime")
        ready(slide)
        tryVerify(() => slide.currentFrame.caption === "Green")
        const next = lastRequest("frame")
        compare(next.start, 0.4)
        publish(next, 60, 0.4, "blue")
        ready(slide)
        tryVerify(() => slide.currentFrame.caption === "Blue")
    }

    function test_failedStillKeepsThePreviousOneAndMovesOn_data() {
        return [{tag: "failed during prefetch", late: false}, {tag: "failed after its turn came", late: true}]
    }
    function test_failedStillKeepsThePreviousOneAndMovesOn(data) {
        const slide = beginWithPendingStill()
        const pending = lastRequest("frame")
        if (data.late)
            wait(700)
        extractor.frameFailed(pending.id, "fixture")
        compare(slide.currentFrame.caption, "Red")
        tryVerify(() => lastRequest("frame").start === 0.4)
        compare(slide.currentFrame.caption, "Red")
        publish(lastRequest("frame"), 60, 0.4, "blue")
        ready(slide)
        tryVerify(() => slide.currentFrame.caption === "Blue")
    }

    function test_dpmsPauseKeepsAPendingStillsTurn() {
        const slide = beginWithPendingStill()
        const cancelled = lastRequest("frame")
        wait(700)
        slide.dpmsPaused = true
        const paused = requests.length
        publish(cancelled, 60, 0.2, "lime")
        wait(700)
        compare(slide.currentFrame.caption, "Red")
        compare(slide.candidateFrame, null)
        compare(requests.length, paused)
        slide.dpmsPaused = false
        const reissued = lastRequest("frame")
        verify(reissued.id !== cancelled.id)
        compare(reissued.start, 0.2)
        publish(reissued, 60, 0.2, "lime")
        ready(slide)
        tryVerify(() => slide.currentFrame.caption === "Green")
    }

    function test_firstImageFailingWhileOffMovesOnAfterWake() {
        catalogue = {"/broken": {duration: 60}, "/good": {duration: 60}}
        const slide = begin(["/broken", "/good"])
        publish(lastRequest("frame"), 60, 0, "red")
        verify(slide.candidateFrame)
        slide.dpmsPaused = true
        slide.imageFailed(slide.candidateFrame.token)
        compare(requests.length, 1)
        slide.dpmsPaused = false
        tryVerify(() => lastRequest("frame").path === "/good")
        publish(lastRequest("frame"), 60, 0, "blue")
        ready(slide)
        compare(slide.currentClipPath, "/good")
    }

    function test_discoveredDurationPastADayReachesTheFrameRequest() {
        catalogue = {"/long": {duration: 0, poi: {}}}
        const slide = begin(["/long"])
        extractor.durationReady(lastRequest("duration").id, 90000)
        const request = lastRequest("frame")
        compare(request.start, 0)
        compare(request.end, 90000)
        publish(request, 90000, 0, "red")
        ready(slide)
        compare(slide.currentFrame.end, 90000)
    }

    function test_holdPastTheTimersRangeDoesNotWrap() {
        // 2^32 + 100 ms: a wrapped 32-bit interval would end the hold in 100 ms.
        catalogue = {"/long": {duration: 4294980, poi: {0: "First", 4294967.396: "Second"}}}
        const slide = begin(["/long"])
        publish(lastRequest("frame"), 4294980, 0, "red")
        ready(slide)
        const next = lastRequest("frame")
        compare(next.start, 4294967.396)
        publish(next, 4294980, 4294967.396, "blue")
        ready(slide)
        wait(700)
        compare(slide.currentFrame.caption, "First")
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
        catalogue = {"/broken": {duration: 60}, "/also-broken": {duration: 60}}
        const slide = begin(["/broken", "/also-broken"])
        extractor.frameFailed(lastRequest("frame").id, "fixture")
        tryVerify(() => lastRequest("frame").path === "/also-broken")
        extractor.frameFailed(lastRequest("frame").id, "fixture")
        tryCompare(slide, "exhausted", true)
        compare(slide.currentFrame, null)
        compare(requests.length, 2)
    }
}
