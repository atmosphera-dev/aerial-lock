import QtQuick
import MpvQml
import "PlaybackDemand.js" as PlaybackDemand

// Video background for a lock surface. Pure scenery: no config access, no
// PAM, no input. The parent (Lock.qml) injects items after load and calls
// shutdown() on unlock; playback errors surface as loadFailed for the
// parent to log.
Item {
    id: root

    // One mpv playlist in list order: {kind: "file"} loads the clip,
    // {kind: "dir"} expands to the directory's videos. The first playable
    // entry replaces, the rest append. Missing files/dirs are skipped by
    // mpv (error + advance), never a crash.
    property var items: []
    property var initialStill: ({})
    property bool waitingForStillHandoff: false
    property bool stopped: false
    // Native media failure (core or renderer) is final for this background:
    // the surface keeps its fallback background; authentication is unaffected.
    property bool mediaFailed: false
    property bool presented: false
    property bool framePending: false
    // Injected by Lock: the locker's private runtime directory for frame
    // grabs, and whether this background's accent is the consumed one.
    property string frameDirectory: ""
    property bool samplingActive: false
    // Lock supplies the per-output decision. The default is for standalone
    // scenery (no output facts), including the renderer fixtures.
    property string playbackDemand: PlaybackDemand.playbackDemand({released: stopped,
        terminalFailure: mediaFailed, power: "unknown"})

    signal loadFailed(string message)
    signal frameObserved(string path)
    signal playbackFailed(string path)
    signal decoderObserved(string codec, string decoder, string option)
    property var decoderQuery: null
    property bool decoderObservedOnce: false
    property string activePath: ""
    onCurrentFilenameChanged: {
        decoderQuery = null
        if (currentFilename)
            activePath = currentFilename
    }

    readonly property var filters: ["*.mp4", "*.mkv", "*.webm", "*.mov"]

    // d38: playback export for LockContext. The plugin has no
    // currentFilename Q_PROPERTY, but mpv's `playlist` marks the playing
    // entry — derive it from there ("" when nothing plays).
    readonly property real position: videoPlayer.position
    readonly property real duration: videoPlayer.duration
    readonly property bool hasVideo: videoPlayer.hasVideo
    // d45: the sensed prominent color of the current frame (transparent
    // when unsensed). The 600 ms crossfade lives at the value's origin
    // (AccentSampler) and animates the whole downstream chain.
    readonly property color accentColor: sampler.accent
    readonly property string currentFilename: {
        var pl = videoPlayer.playlist
        for (let i = 0; i < pl.length; i++) {
            if (pl[i] && pl[i].current && pl[i].filename)
                return pl[i].filename
        }
        // Single-file mode (videoPlayer.source) never populates `playlist`.
        return videoPlayer.source || ""
    }

    function shutdown() {
        if (stopped)
            return
        stopped = true
        sampler.shutdown()
        stopPlayback()
    }
    Component.onDestruction: shutdown()

    // The one place playback stops, at most once. Without a core there is
    // nothing to stop (stop() would only report an unavailable core).
    property bool playbackStopped: false
    function stopPlayback() {
        if (playbackStopped || !videoPlayer.coreAvailable)
            return
        playbackStopped = true
        videoPlayer.stop(false)
    }

    // Media failure is final for this background, i.e. for this lock: the
    // surface keeps its fallback until unlock and the next lock tries
    // again. The player reports the failure itself (errorOccurred →
    // loadFailed), so this only retires the scenery. Playback is stopped too:
    // mpvqml keeps the core and the playback intent across a render failure,
    // so the hidden player would otherwise keep decoding, and a later
    // renderer recovery could resume video behind the fallback.
    function mediaFailure() {
        if (mediaFailed)
            return
        mediaFailed = true
        sampler.shutdown()
        stopPlayback()
    }

    // Single drive point: the parent assigns items after
    // Component.onCompleted, so loading hangs off the property change,
    // not construction.
    function applySource() {
        resetPresentation()
        waitingForStillHandoff = false
        if (playbackDemand === "stop" || items.length === 0)
            return
        const offset = PlaybackDemand.handoffOffset(items, initialStill)
        if (offset > 0 && !videoPlayer.rendererReady) {
            waitingForStillHandoff = true
            return
        }
        var first = true
        activePath = items[0].path || ""
        for (let i = 0; i < items.length; i++) {
            const it = items[i]
            if (!it || !it.path || it.path.length === 0)
                continue
            if (it.kind === "dir")
                videoPlayer.loadDirectory(it.path, filters, first ? "replace" : "append", "name")
            else if (first && offset > 0) {
                // Per-file options affect only the still's own opener. Start
                // there before its first frame, not with a visible late seek.
                if (videoPlayer.commandAsync(["loadfile", it.path, "replace", "-1", "start=" + offset + ",hr-seek=yes"]) < 0)
                    videoPlayer.load(it.path, "replace")
            }
            else
                videoPlayer.load(it.path, first ? "replace" : "append")
            first = false
        }
    }

    onItemsChanged: applySource()

    function resetPresentation() {
        presented = false
        framePending = false
    }

    function observeFrameProgress() {
        if (presented || !videoPlayer.rendererReady || !videoPlayer.hasVideo || videoPlayer.position <= 0)
            return
        framePending = true
        // Request a swap even on compositors that coalesce the last update.
        const window = root.Window.window
        if (window)
            window.update()
    }

    function queryDecoder() {
        if (decoderObservedOnce || decoderQuery || !samplingActive || stopped || mediaFailed
                || !videoPlayer.hasVideo || videoPlayer.position <= 0 || !currentFilename)
            return
        const decoder = videoPlayer.readMpvPropertyAsync("hwdec-current")
        const codec = videoPlayer.readMpvPropertyAsync("video-format")
        decoderQuery = {track: currentFilename, decoder, codec, result: "unknown", format: "unknown"}
        finishDecoderQuery()
    }

    function receiveDecoderReply(id, error, value) {
        const query = decoderQuery
        if (!query || query.track !== currentFilename || (id !== query.decoder && id !== query.codec))
            return
        const result = error === 0 && typeof value === "string" && value ? value : "unknown"
        if (id === query.decoder) {
            query.result = result
            query.decoder = -1
        } else {
            query.format = result
            query.codec = -1
        }
        finishDecoderQuery()
    }

    function finishDecoderQuery() {
        const query = decoderQuery
        if (!query || query.decoder >= 0 || query.codec >= 0)
            return
        decoderQuery = null
        if (!samplingActive || stopped || mediaFailed || !videoPlayer.hasVideo)
            return
        decoderObservedOnce = true
        decoderObserved(query.format, query.result, videoPlayer.hwdec)
    }

    function observeSwap() {
        if (framePending && !stopped && !mediaFailed && videoPlayer.rendererReady && videoPlayer.hasVideo) {
            framePending = false
            presented = true
        }
    }

    Connections {
        target: root.Window.window
        function onFrameSwapped() { root.observeSwap() }
    }

    AccentSampler {
        id: sampler
        player: videoPlayer
        trackKey: root.currentFilename
        shotDirectory: root.frameDirectory
        active: root.samplingActive
        suspended: root.playbackDemand === "pause"
        onSamplingFailed: function (reason) { root.loadFailed(reason) }
        onFrameObserved: function (path) {
            if (!root.stopped && !root.mediaFailed && videoPlayer.rendererReady)
                root.frameObserved(path)
        }
    }

    MpvPlayer {
        id: videoPlayer
        objectName: "backgroundPlayer"
        anchors.fill: parent
        enabled: false            // keys stay on the password field
        // Native readiness must be allowed before loading yields hasVideo.
        // The renderer's blank target exposes the solid surface until then.
        visible: !root.stopped && !root.mediaFailed
        paused: root.playbackDemand !== "play"
        mute: true
        fillMode: "preserveAspectCrop"
        // A lone file loops seamlessly (loopFile); anything else is a
        // playlist and loops as one.
        loopFile: root.items.length === 1
                  && root.items[0].kind === "file" ? "inf" : "no"
        loopPlaylist: "inf"

        onErrorOccurred: function (code, message) {
            root.loadFailed(message)
        }
        onPositionChanged: {
            root.observeFrameProgress()
            root.queryDecoder()
        }
        onMpvPropertyReadFinished: (id, error, value) => root.receiveDecoderReply(id, error, value)
        onHasVideoChanged: if (!hasVideo) root.resetPresentation()
        onRendererReadyChanged: {
            if (!rendererReady) root.resetPresentation()
            else if (root.waitingForStillHandoff) root.applySource()
        }
        // endFile distinguishes unusable content from core/render failures and
        // ordinary EOF/stop. The selection owner, not this scenery component,
        // decides the next local candidate. Defer replacement out of mpv's event.
        onEndFile: function (reason) {
            if (reason === "error" && !root.stopped && !root.mediaFailed) {
                root.resetPresentation()
                const path = root.activePath
                Qt.callLater(function () {
                    if (!root.stopped && !root.mediaFailed)
                        root.playbackFailed(path)
                })
            }
        }
        onInitializationFailed: root.mediaFailure()
        onRenderingFailed: root.mediaFailure()
    }
}
