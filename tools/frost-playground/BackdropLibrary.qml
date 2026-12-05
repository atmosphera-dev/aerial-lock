pragma ComponentBehavior: Bound
import QtQuick
import Quickshell
import Quickshell.Io
import "Backdrops.js" as Backdrops

Item {
    id: root

    property url imageFolder
    readonly property string home: Quickshell.env("HOME")
    readonly property string cachePath: (Quickshell.env("XDG_CACHE_HOME")
        || home + "/.cache") + "/aerial-lock/managed-v1"
    readonly property var titles: Backdrops.cacheTitles(indexFile.text())
    readonly property var videos: cached.snapshot
    // FolderListModel can retain the previous folder's rows during reload.
    readonly property var pictures: String(imageFolder) ? images.snapshot : []
    readonly property var wallpapers: Backdrops.wallpaperEntries(wallpaperOutput.text)
    readonly property var entries: Backdrops.uniqueEntries(videos.concat(wallpapers, pictures, Backdrops.scenes))
    property bool pickImageWhenReady: false
    property string selectedKey: ""
    readonly property int currentIndex: Math.max(0, entries.findIndex(entry => entry.key === selectedKey))
    readonly property var current: entries[currentIndex]

    function step(delta: int) {
        selectedKey = entries[Backdrops.cycle(currentIndex, delta, entries.length)].key
    }

    function chooseFirstImage() {
        if (pictures.length)
            selectedKey = pictures[0].key
    }

    function openFolder(folder: url) {
        if (imageFolder === folder) {
            chooseFirstImage()
            return
        }
        pickImageWhenReady = true
        imageFolder = folder
    }

    onPicturesChanged: {
        if (pickImageWhenReady && pictures.length) {
            pickImageWhenReady = false
            chooseFirstImage()
        }
    }

    FileView {
        id: indexFile
        path: root.cachePath + "/committed.json"
        printErrors: false
    }

    BackdropFolderModel {
        id: cached
        kind: "video"
        titles: root.titles
        folder: Backdrops.fileUrl(root.cachePath + "/objects")
        nameFilters: ["*.media"]
        showDirs: false
    }

    BackdropFolderModel {
        id: images
        kind: "image"
        folder: root.imageFolder
        requestedFolder: root.imageFolder
        nameFilters: Backdrops.imageFilters(["avif", "bmp", "gif", "heic", "jpeg", "jpg", "jxl", "png", "svg", "tif", "tiff", "webp"])
        showDirs: false
        showDotAndDotDot: false
    }

    // NUL-separated absolute paths also preserve spaces and newlines in filenames.
    // find's stderr is intentionally not read: either collection may be absent.
    Process {
        command: ["find", "-H", root.home + "/Documents/wallpapers", root.home + "/Documents/atmosphera/wallpapers",
            "-type", "f", "(", "-iname", "*.jpg", "-o", "-iname", "*.jpeg", "-o", "-iname", "*.png", "-o",
            "-iname", "*.webp", ")", "-print0"]
        running: true
        stdout: StdioCollector { id: wallpaperOutput }
    }
}
