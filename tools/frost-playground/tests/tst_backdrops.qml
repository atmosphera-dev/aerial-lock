import QtQuick
import QtTest
import "../Backdrops.js" as Backdrops

TestCase {
    name: "FrostPlaygroundBackdrops"

    function test_cacheTitles() {
        const index = { index: { entries: [
            { key: "bright", metadata: { accessibilityLabel: "  Dunes  " } },
            { key: "missing" },
            { key: "empty", metadata: { accessibilityLabel: "  " } }
        ] } }
        const titles = Backdrops.cacheTitles(JSON.stringify(index))
        compare(titles["bright.media"], "Dunes")
        verify(titles["missing.media"] === undefined)
        verify(titles["empty.media"] === undefined)
        compare(Object.keys(Backdrops.cacheTitles("broken")), [])
    }

    function test_fileEntries() {
        const names = ["bright.media", "dark.media", "A still.PNG"]
        const folder = { count: names.length, get: (i, role) => role === "fileName" ? names[i] : "file:///" + names[i] }
        const videos = Backdrops.fileEntries(folder, "video", { "bright.media": "Dunes" })
        compare(videos[0].name, "Dunes")
        compare(videos[1].name, "Aerial dark")
        compare(videos[1].key, "file:///dark.media")
        compare(Backdrops.fileEntries(folder, "image", null)[2].name, "A still")
    }

    function test_fileEntriesRejectStaleFolderRows() {
        const folder = { count: 2, get: (i, role) => role === "fileName" ? "scene.png"
            : ["file:///old/scene.png", "file:///new%20folder/scene.png"][i] }
        compare(Backdrops.fileEntries(folder, "image", null, "file:///pending"), [])
        const pictures = Backdrops.fileEntries(folder, "image", null, "file:///new%20folder/")
        compare(pictures.map(picture => picture.key), ["file:///new%20folder/scene.png"])
    }

    function test_cycle() {
        compare(Backdrops.cycle(0, -1, 8), 7)
        compare(Backdrops.cycle(7, 1, 8), 0)
        compare(Backdrops.cycle(3, 1, 8), 4)
        compare(Backdrops.scenes[Backdrops.scenes.length - 1].key, "stripes")
    }

    function test_sourceIdentity() {
        const first = { kind: "video", key: "first", url: "file:///one.media", name: "Aerial one" }
        const renamed = { kind: "video", key: "first", url: first.url, name: "Dunes" }
        const next = { kind: "video", key: "first", url: "file:///two.media", name: "Dunes" }
        compare(Backdrops.sourceIdentity(renamed), Backdrops.sourceIdentity(first))
        verify(Backdrops.sourceIdentity(next) !== Backdrops.sourceIdentity(first))
        verify(Backdrops.sourceIdentity({ kind: "image", url: first.url }) !== Backdrops.sourceIdentity(first))
        verify(Backdrops.sourceIdentity(Backdrops.scenes[0]) !== Backdrops.sourceIdentity(Backdrops.scenes[1]))
    }

    function test_wallpapers() {
        const entries = Backdrops.wallpaperEntries("/home/tester/scene/Soft # Sky.JPG\0/home/tester/sand.webp\0")
        compare(entries[0].name, "sand")
        compare(entries[1].name, "Soft # Sky")
        compare(entries[1].url, "file:///home/tester/scene/Soft%20%23%20Sky.JPG")
        compare(Backdrops.uniqueEntries(entries.concat(entries)), entries)
    }

    function test_imageFilters() {
        compare(Backdrops.imageFilters(["png", "jpg"]), ["*.[pP][nN][gG]", "*.[jJ][pP][gG]"])
    }

    function test_luminance() {
        compare(Backdrops.luminance([0, 0, 0, 255, 255, 255, 255, 255]), 0.5)
        fuzzyCompare(Backdrops.luminance([128, 128, 128, 255]), 0.216, 0.001)
        compare(Backdrops.summary(0, 8, 0.349, ""), "1 / 8   |   Dark (35%)")
        compare(Backdrops.summary(1, 8, 0.35, ""), "2 / 8   |   Light (35%)")
        compare(Backdrops.summary(0, 8, -1, ""), "1 / 8   |   Measuring...")
        compare(Backdrops.summary(0, 8, Backdrops.sampleUnknown, ""), "1 / 8   |   Unknown")
        compare(Backdrops.summary(0, 8, Backdrops.sampleUnknown, "error"), "1 / 8   |   Unavailable")
        compare(Backdrops.summary(0, 8, -1, "error"), "1 / 8   |   Unavailable")
    }
}
