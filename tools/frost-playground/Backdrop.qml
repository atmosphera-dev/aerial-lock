pragma ComponentBehavior: Bound
import QtQuick
import "Backdrops.js" as Backdrops

Rectangle {
    id: root

    required property var entry
    readonly property bool isVideo: entry.kind === "video"
    readonly property bool canPlay: video.status === Loader.Ready && !error
    readonly property bool playing: video.player?.playbackState === video.playingState
    readonly property string error: {
        if (entry.kind === "image" && image.status === Image.Error)
            return "Could not open this image"
        if (isVideo) {
            if (video.sourceComponent?.status === Component.Error)
                return "Install Qt Multimedia to play cached videos"
            return video.player?.errorString ?? ""
        }
        return ""
    }
    readonly property real luminance: sample.value

    color: "#131a23"
    clip: true

    QtObject {
        id: selection
        property string identity
        property int generation: 0
    }

    Component.onCompleted: selectSource()
    onEntryChanged: if (selection?.generation > 0) selectSource()

    function selectSource() {
        const identity = Backdrops.sourceIdentity(entry)
        if (identity === selection.identity)
            return

        selection.identity = identity
        ++selection.generation
        sample.clearFrame()
        sample.value = Backdrops.samplePending
        sampleDeadline.stop()
        video.active = false // Unload the previous player and its output before using the new URI.
        if (entry.kind === "video") {
            video.uri = entry.url
            if (!video.sourceComponent)
                video.sourceComponent = Qt.createComponent("QtMultimedia", "Video")
            sampleDeadline.restart()
            video.active = true
        }
        settle.restart()
    }

    function togglePlayback() {
        if (!canPlay)
            return
        if (playing)
            video.player.pause()
        else
            video.player.play()
    }

    Scenery {
        anchors.fill: parent
        visible: root.entry.kind === "scene"
        scene: visible ? root.entry.key : ""
        onPaintedScene: if (visible) settle.restart()
    }

    Image {
        id: image
        anchors.fill: parent
        visible: root.entry.kind === "image"
        source: visible ? root.entry.url : ""
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        onStatusChanged: if (status === Image.Ready) settle.restart()
    }

    // Keep Qt Multimedia optional for the still-image and built-in scenes.
    Loader {
        id: video
        anchors.fill: parent
        active: false
        property url uri
        readonly property var player: item
        readonly property int playingState: 1 // MediaPlayer.PlayingState
        // Video does not expose its VideoOutput. Its implicit size follows that
        // output's native frame dimensions, updated together with sourceRect.
        readonly property bool frameReady: (player?.implicitWidth ?? 0) > 0
            && (player?.implicitHeight ?? 0) > 0

        onFrameReadyChanged: if (frameReady) settle.restart()
        onLoaded: startPlayback()

        function startPlayback() {
            player.fillMode = 2 // VideoOutput.PreserveAspectCrop
            player.muted = true
            player.loops = -1 // MediaPlayer.Infinite
            player.source = uri
            player.play()
        }
    }

    // Grab the rendered crop, not the full file or the clock/inspector.
    // Sample periodically while a clip plays, and once for static scenes.
    onWidthChanged: settle.restart()
    onHeightChanged: settle.restart()
    onPlayingChanged: if (!playing) settle.restart()

    function measure() {
        if (!visible || width < 1 || height < 1 || error)
            return
        if ((isVideo && !video.frameReady)
                || (entry.kind === "image" && image.status !== Image.Ready))
            return
        const generation = selection.generation
        grabToImage(frame => sample.acceptFrame(frame, generation), Qt.size(sample.width, sample.height))
    }

    Timer { id: settle; interval: 100; onTriggered: root.measure() }
    Timer { interval: 750; repeat: true; running: root.playing; onTriggered: root.measure() }
    Timer {
        id: sampleDeadline
        interval: 5000
        onTriggered: if (sample.value === Backdrops.samplePending) sample.value = Backdrops.sampleUnknown
    }
    // Fully transparent, so the sampler does not alter the capture target.
    Canvas {
        id: sample
        width: 48
        height: 48
        opacity: 0
        property var frame: null
        property real value: Backdrops.samplePending

        function acceptFrame(grab, generation) {
            if (generation !== selection.generation)
                return
            clearFrame()
            frame = grab
            loadImage(grab.url)
            requestPaint()
        }

        function clearFrame() {
            if (!frame)
                return
            unloadImage(frame.url)
            frame = null
        }

        onImageLoaded: requestPaint()
        onPaint: {
            if (!frame || !isImageLoaded(frame.url))
                return
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            ctx.drawImage(frame.url, 0, 0, width, height)
            value = Backdrops.luminance(ctx.getImageData(0, 0, width, height).data)
            sampleDeadline.stop()
            clearFrame()
        }
    }
}
