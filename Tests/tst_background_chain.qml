import QtQuick
import QtTest
import "../Modules/Lock/BackgroundChain.js" as Chain

TestCase {
    name: "BackgroundChain"

    function test_pictureMatrix() {
        const order = ["still", "desktop", "image", "solid"]
        for (let start = 0; start < order.length; ++start) {
            compare(Chain.picturesFrom(order[start]), order.slice(start))
            for (let mask = 0; mask < 8; ++mask) {
                const ready = [!!(mask & 1), !!(mask & 2), !!(mask & 4), true]
                const picture = ready.findIndex((value, i) => i >= start && value)
                for (const live of [false, true]) {
                    const facts = {start: order[start], videoEnabled: live, videoOnBattery: true,
                        power: "ac", clipsReady: true, stillReady: ready[0], wallpaperReady: ready[1],
                        imageReady: ready[2], imagePath: "/photo.png"}
                    const result = Chain.resolve(facts)
                    compare(result.picture, order[picture])
                    for (let i = 0; i < order.length; ++i) {
                        compare(result.steps[i].kind, order[i])
                        const state = i < start ? "not-used" : i < picture ? "skipped"
                            : i > picture ? "ready" : live ? "until-video" : "shows"
                        compare(result.steps[i].state, state)
                        compare(result.steps[i].reason, state === "skipped"
                            ? ["no-still", "no-wallpaper", "unreadable"][i] : "")
                    }
                }
            }
        }
        compare(Chain.picturesFrom("invalid"), ["desktop", "image", "solid"])
    }

    function test_videoAndMissingFacts() {
        const f = {start: "still", videoEnabled: true, videoOnBattery: false,
            power: "unknown", clipsReady: true, stillReady: false,
            wallpaperReady: false, imageReady: false, imagePath: ""}
        compare(Chain.videoState(f), "plays")
        f.power = "battery"
        compare(Chain.videoState(f), "battery")
        f.videoOnBattery = true
        compare(Chain.videoState(f), "plays")
        f.clipsReady = false
        const result = Chain.resolve(f)
        compare(result.video, "no-clips")
        compare(result.steps[0].reason, "no-clips")
        compare(result.steps[2].reason, "no-image")
        f.videoEnabled = false
        compare(Chain.videoState(f), "off")
    }

    function test_batteryStillsTakePrecedenceAndKeepThePictureChain() {
        const f = {start: "still", videoEnabled: true, videoOnBattery: false,
            videoStillOnBattery: true, power: "battery", clipsReady: true, stillReady: false,
            wallpaperReady: true, imageReady: true, imagePath: "/photo.png"}
        for (const videoOnBattery of [false, true]) {
            f.videoOnBattery = videoOnBattery
            const result = Chain.resolve(f)
            compare(result.video, "battery-stills")
            compare(result.picture, "desktop")
            compare(result.steps.map(step => step.state), ["skipped", "until-stills", "ready", "ready"])
        }
        f.clipsReady = false
        compare(Chain.resolve(f).video, "no-clips")
        compare(Chain.resolve(f).steps[1].state, "shows")
        f.clipsReady = true
        f.power = "ac"
        compare(Chain.resolve(f).video, "plays")
        f.power = "battery"
        f.videoEnabled = false
        compare(Chain.resolve(f).video, "off")
    }

    function test_previewAvailabilityAndNavigation() {
        const local = {local: true, path: "/local.mp4"}
        const older = {path: "/download.media", completedAt: 1, stillPath: "/saved.jpg"}
        const newer = {path: "/newer.media", completedAt: 2}
        const only = Chain.previewVideoFacts({local: [local]})
        verify(only.clipsReady && only.localOnly)
        compare(only.video.path, local.path)
        compare(Chain.resolve({start: "still", clipsReady: only.clipsReady, localOnly: only.localOnly}).steps[0].reason,
                "local-no-still")
        const mixed = Chain.previewVideoFacts({local: [local], downloaded: [older, newer]})
        verify(mixed.clipsReady && !mixed.localOnly)
        compare(mixed.video.path, newer.path)
        compare(mixed.still.stillPath, older.stillPath)
        compare(Chain.nextPictureIndex(0, 4, "previous"), 0)
        compare(Chain.nextPictureIndex(0, 4, "next"), 1)
        compare(Chain.nextPictureIndex(3, 4, "next"), 3)
        compare(Chain.nextPictureIndex(2, 4, "first"), 0)
        compare(Chain.nextPictureIndex(0, 4, "last"), 3)
    }
}
