import QtQml
import QtQuick
import "../../Services/ClipSegments.js" as Segments

QtObject {
    id: root
    required property var extractor
    required property var sourceCache
    property var playlist: []
    property bool active: false
    property bool dpmsPaused: false
    property var initialMedia: null

    readonly property var currentFrame: state.current
    readonly property var candidateFrame: state.candidate
    readonly property var previousFrame: state.previous
    readonly property real blend: state.blend
    readonly property bool exhausted: state.exhausted
    readonly property string currentClipPath: currentFrame?.path ?? ""
    readonly property real currentActualAt: currentFrame?.actualAt ?? 0
    readonly property color accentColor: currentFrame?.accent ?? "transparent"
    readonly property real remainingMs: timeLeft()
    signal clipDisplayed(string path)

    property QtObject internal: QtObject {
        id: state
        property bool initialized: false
        property var durations: new Map()
        property var reported: new Set()
        property int serial: 0
        property var probe: null
        property var accent: null
        property var step: null
        property var next: null
        property int firstClip: 0
        property bool displayedThisPass: false
        property bool exhausted: false
        readonly property real longestInterval: 2147483647 // Timer.interval is a 32-bit int
        property bool timing: false
        property real remaining: 0
        property real deadline: 0
        property var current: null
        property var previous: null
        property var candidate: null
        property var candidateStep: null
        property bool candidateReady: false
        property real blend: 1
    }

    property Timer timer: Timer {
        onTriggered: root.advance()
    }
    property NumberAnimation fade: NumberAnimation {
        target: state
        property: "blend"
        to: 1
        duration: 400
        onFinished: root.finishFade()
    }
    property Connections replies: Connections {
        target: root.extractor
        ignoreUnknownSignals: true
        function onDurationReady(requestId, durationSec) { root.durationReady(requestId, durationSec) }
        function onFrameReady(requestId, imageUrl, durationSec, actualAt, accent) {
            root.frameReady(requestId, imageUrl, durationSec, actualAt, accent)
        }
        function onAccentReady(requestId, accent) { root.accentReady(requestId, accent) }
        function onFrameFailed(requestId, reason) { root.requestFailed(requestId) }
    }

    function makeStep(clipIndex: int, position: real, knownPlan: var): var {
        const path = playlist[clipIndex].path
        const info = knownPlan?.info ?? sourceCache.slideshowInfo(path)
        const duration = info?.duration > 0 ? info.duration : state.durations.get(path)
        const planned = duration > 0 ? duration : Segments.fallbackDuration(info?.poi)
        const plan = knownPlan ?? {info, path, duration: planned,
            needsDuration: !(duration > 0) && !state.durations.has(path),
            segments: Segments.buildClipSegments(info?.poi, planned, info?.stillTime)}
        const index = Segments.segmentIndexForPosition(plan.segments, position)
        const segment = plan.segments[index]
        return {clipIndex, plan, index, segment, position: Math.max(segment.start, Math.min(position, segment.end)),
            frame: null, fileTried: false, failed: false}
    }

    function nextStep(step: var): var {
        const plan = step.plan
        const nextSegment = plan.segments[step.index + 1]
        if (nextSegment)
            return makeStep(step.clipIndex, nextSegment.start, plan)
        return makeStep((step.clipIndex + 1) % playlist.length, 0, null)
    }

    function remainingFor(step: var): real {
        return Math.round((step.segment.end - step.position) * 1000)
    }

    function timeLeft(): real {
        return state.deadline ? Math.max(0, state.deadline - Date.now()) : state.remaining
    }

    function armTimer(ms: real): void {
        timer.stop()
        state.timing = true
        state.remaining = Math.max(0, ms)
        state.deadline = 0
        if (active && !dpmsPaused) {
            state.deadline = Date.now() + state.remaining
            timer.interval = Math.max(1, Math.min(state.remaining, state.longestInterval))
            timer.start()
        }
    }

    // A segment's hold starts at its outcome, never while its frame is pending:
    // at the commit, or at the failure that leaves the previous still up. With
    // no still up yet there is nothing to hold.
    function startHold(step: var): void {
        if (step === state.step && !state.timing)
            armTimer(state.current ? remainingFor(step) : 0)
    }

    function stopTimer(): void {
        timer.stop()
        state.remaining = timeLeft()
        state.deadline = 0
    }

    function cancelRequests(): void {
        state.probe = null
        state.accent = null
        extractor.cancel()
    }

    function prepare(step: var): void {
        if (!step || !active || dpmsPaused)
            return
        if (step.failed) {
            startHold(step)
            return
        }
        if (!step.plan.info) {
            failStep(step)
            return
        }
        if (step.plan.needsDuration && !state.probe) {
            const id = ++state.serial
            state.probe = {id, step, duration: true}
            extractor.requestDuration(id, step.plan.path)
        }
        if (step.frame) {
            stage(step)
            return
        }
        const stillPath = step.plan.info.stillPath
        if (step.segment.useMainStill && stillPath && !step.fileTried && !state.accent) {
            const id = ++state.serial
            state.accent = {id, step}
            extractor.sampleFileAccent(id, stillPath)
        } else if (!step.plan.needsDuration && !state.probe && state.accent?.step !== step) {
            const id = ++state.serial
            state.probe = {id, step, duration: false}
            extractor.requestFrame(id, step.plan.path, step.position, step.segment.end)
        }
    }

    function durationReady(id: int, duration: real): void {
        const job = state.probe
        if (job?.id !== id || !job.duration)
            return
        state.probe = null
        const step = job.step
        const isCurrent = step === state.step
        const elapsed = isCurrent && state.timing ? remainingFor(step) - timeLeft() : 0
        const position = step.position + Math.max(0, elapsed) / 1000
        state.durations.set(step.plan.path, duration)
        const rebased = makeStep(step.clipIndex, position, null)
        step.plan = rebased.plan
        step.index = rebased.index
        step.segment = rebased.segment
        step.position = rebased.position
        // Only the opening file still can have been delivered provisionally.
        if (step.frame && !step.segment.useMainStill)
            discardPrefetch(step)
        else if (step.frame) {
            step.frame = presentation(step, step.frame.token, step.frame.url, step.frame.actualAt, step.frame.accent)
            if (state.current?.token === step.frame.token)
                state.current = Object.assign({slot: state.current.slot}, step.frame)
            if (state.candidateStep === step)
                state.candidate = Object.assign({slot: state.candidate.slot}, step.frame)
        }
        if (isCurrent && state.timing)
            armTimer(remainingFor(step))
        prepare(step)
        prefetch()
    }

    function presentation(step: var, token: int, url: string, at: real, accent: color): var {
        return {token, url, actualAt: at, accent, path: step.plan.path,
            position: step.position, duration: step.plan.duration, captionAt: step.segment.captionAt,
            caption: step.segment.text, start: step.segment.start, end: step.segment.end}
    }

    function frameReady(id: int, url: string, duration: real, at: real, accent: color): void {
        const job = state.probe
        if (job?.id !== id || job.duration) {
            releaseFrame({url})
            return
        }
        state.probe = null
        job.step.frame = presentation(job.step, id, url, at, accent)
        stage(job.step)
    }

    function fileUrl(path: string): string {
        return "file://" + path.split("/").map(encodeURIComponent).join("/")
    }

    function accentReady(id: int, accent: color): void {
        const job = state.accent
        if (job?.id !== id)
            return
        state.accent = null
        const step = job.step
        if (!step.segment.useMainStill) {
            prepare(step)
            return
        }
        const info = step.plan.info
        step.frame = presentation(step, id, fileUrl(info.stillPath), info.stillTime, accent)
        stage(step)
    }

    function requestFailed(id: int): void {
        if (state.probe?.id === id) {
            const job = state.probe
            if (job.duration)
                durationReady(id, 0)
            else {
                state.probe = null
                failStep(job.step)
            }
        } else if (state.accent?.id === id) {
            const step = state.accent.step
            state.accent = null
            step.fileTried = true
            prepare(step)
        }
    }

    function failStep(step: var): void {
        step.failed = true
        startHold(step)
    }

    function prefetch(): void {
        const step = state.step
        if (!active || dpmsPaused || !step || step.plan.needsDuration || !step.frame
                || state.current?.token !== step.frame.token)
            return
        if (!state.next)
            state.next = nextStep(step)
        prepare(state.next)
    }

    function frameInSlot(slot: int): var {
        if (state.current?.slot === slot)
            return state.current
        if (state.previous?.slot === slot)
            return state.previous
        return state.candidate?.slot === slot ? state.candidate : null
    }

    function stage(step: var): void {
        if (state.previous || state.candidate || state.current?.token === step.frame.token
                || (step !== state.step && step !== state.next))
            return
        state.candidateStep = step
        state.candidateReady = false
        state.candidate = Object.assign({slot: state.current ? 1 - state.current.slot : 0}, step.frame)
    }

    function imageReady(token: int): void {
        if (state.candidate?.token === token) {
            state.candidateReady = true
            present()
        }
    }

    function imageFailed(token: int): void {
        if (state.candidate?.token !== token)
            return
        const step = state.candidateStep
        const wasFile = step.frame.url.startsWith("file:")
        discardPrefetch(step)
        if (wasFile) {
            step.fileTried = true
            prepare(step)
        } else
            failStep(step)
    }

    function present(): void {
        if (!active || dpmsPaused || !state.candidateReady || state.candidateStep !== state.step)
            return
        const step = state.step
        state.previous = state.current
        state.blend = state.previous ? 0 : 1
        state.current = state.candidate
        state.candidate = null
        state.candidateStep = null
        state.candidateReady = false
        if (state.previous)
            fade.start()
        state.displayedThisPass = true
        if (!state.reported.has(step.plan.path)) {
            state.reported.add(step.plan.path)
            clipDisplayed(step.plan.path)
        }
        startHold(step)
        prefetch()
    }

    function releaseFrame(frame: var): void {
        if (frame?.url.startsWith("image://aerial-segment-still/"))
            extractor.releaseGeneration(Number(frame.url.split("/").pop()))
    }

    function discardPrefetch(step: var): void {
        if (!step)
            return
        if (state.candidateStep === step) {
            state.candidate = null
            state.candidateStep = null
            state.candidateReady = false
        }
        if (state.current?.token !== step.frame?.token && state.previous?.token !== step.frame?.token)
            releaseFrame(step.frame)
        step.frame = null
    }

    function finishFade(): void {
        fade.stop()
        state.blend = 1
        const prior = state.previous
        state.previous = null
        releaseFrame(prior)
        const pending = state.step?.frame && state.step.frame.token !== state.current?.token ? state.step : state.next
        if (pending?.frame)
            stage(pending)
    }

    function advance(): void {
        if (!active || dpmsPaused || !state.step)
            return
        const previous = state.step
        const next = state.next ?? nextStep(previous)
        // A prefetched request survives; a late result for the elapsed
        // segment must never displace the next one.
        if (state.probe?.step === previous || state.accent?.step === previous)
            cancelRequests()
        discardPrefetch(previous)
        if (next.clipIndex === state.firstClip && next.index === 0 && next.plan !== previous.plan) {
            if (!state.displayedThisPass) {
                state.exhausted = true
                clear()
                return
            }
            state.displayedThisPass = false
        }
        state.step = next
        state.next = null
        stopTimer()
        state.timing = false
        if (state.previous && next.frame)
            finishFade()
        prepare(next)
        present()
    }

    function clear(): void {
        stopTimer()
        cancelRequests()
        fade.stop()
        state.timing = false
        state.step = null
        state.next = null
        state.candidate = null
        state.candidateStep = null
        state.candidateReady = false
        state.previous = null
        state.current = null
        extractor.clearAll()
    }

    function start(): void {
        if (!active || state.step || state.exhausted || playlist.length === 0)
            return
        state.displayedThisPass = false
        const opener = playlist.findIndex(item => item.path === initialMedia?.path)
        state.firstClip = Math.max(0, opener)
        const position = opener >= 0 && Number.isFinite(initialMedia.position) ? initialMedia.position : 0
        state.step = makeStep(state.firstClip, position, null)
        prepare(state.step)
    }

    function freeze(): void {
        stopTimer()
        cancelRequests()
        discardPrefetch(state.step)
        discardPrefetch(state.next)
        state.step = null
        state.next = null
        state.timing = false
        finishFade()
    }

    function videoPresented(): void {
        if (!active)
            clear()
    }

    onActiveChanged: {
        if (!state.initialized)
            return
        if (active) {
            state.exhausted = false
            start()
        } else
            freeze()
    }
    onPlaylistChanged: if (state.initialized && active && !state.exhausted) Qt.callLater(root.start)
    onDpmsPausedChanged: {
        if (!state.initialized || !active)
            return
        if (dpmsPaused) {
            stopTimer()
            cancelRequests()
        } else {
            if (state.timing)
                armTimer(state.remaining)
            prepare(state.step)
            present()
            prefetch()
        }
    }
    Component.onCompleted: {
        state.initialized = true
        Qt.callLater(root.start)
    }
}
