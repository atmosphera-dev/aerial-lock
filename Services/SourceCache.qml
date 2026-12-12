import QtQml
import QtQuick
import "ClipCaptions.js" as ClipCaptions
import Quickshell
import Quickshell.Io
import Qt.labs.folderlistmodel
import AerialLock.Native
import "ThemeSelection.js" as ThemeSelection
import "EpisodePlaylist.js" as EpisodePlaylist

// Playlist resolution for the lock background (d36/d40). Walks config
// sources[] in order and, per source, enumerates an explicit clip
// inventory — file → the clip, folder → its videos (extension rules
// retained), apple/community → cache clips that exist, are nonempty, and
// carry the sibling .mp4.done marker (entries.json is a catalog, never
// proof of download; this closes the partial-download dir-expansion hole).
//
// Everything is nonblocking: FolderListModel per directory source, one
// nonblocking FileView per remote manifest, a 2000 ms deadline from
// begin(). The resolved snapshot is published ONCE per lock (frozen);
// desktop appearance (when enabled) narrows ready clips before theme topics.
// The episode rotates that order once. The locker never fetches anything.
Scope {
    id: root

    required property ConfigStore config

    // d40: the theme's declared preference (from ThemeHost via Lock.qml),
    // assigned before begin(). [] = no preference → regular pool.
    property var topics: []

    // Frozen per-lock snapshot for Lock.qml, in {kind:"file", path} shape.
    readonly property var playlist: internal.playlist
    readonly property bool resolved: internal.resolved

    QtObject {
        id: internal
        property var playlist: []
        property bool resolved: false
    }

    readonly property string cacheBase: {
        var xdg = Quickshell.env("XDG_CACHE_HOME")
        if (xdg && xdg.length > 0) return xdg + "/aerial-lock"
        var home = Quickshell.env("HOME")
        return home ? home + "/.cache/aerial-lock" : ""
    }

    // One selection feeds delegates, metadata, managed/legacy fallback and all
    // indexing. Disabled sources never instantiate a scanner or manifest reader.
    readonly property var sources: enabledSources(config.data.sources || [])
    readonly property var vidFilters: ["*.mp4", "*.mkv", "*.webm", "*.mov"]

    LocalContent { id: managed }
    DesktopAppearance {
        id: appearance
        onChanged: root.checkAllDone()
    }

    readonly property string stateBase: {
        var xdg = Quickshell.env("XDG_STATE_HOME")
        if (xdg && xdg.length > 0) return xdg + "/aerial-lock"
        var home = Quickshell.env("HOME")
        return home ? home + "/.local/state/aerial-lock" : ""
    }

    // Parsed manifests per remote source (safeName → parsed entries.json),
    // filled by nonblocking reads. lookup() reads this at runtime.
    property var _manifests: ({})

    function enabledSources(inventory) {
        return inventory.filter(function (source) { return source.enabled !== false })
    }

    function expandHome(p) {
        var home = Quickshell.env("HOME")
        if (p === "~") return home
        if (p.startsWith("~/")) return home + p.slice(1)
        if (p.startsWith("$HOME")) return home + p.slice(5)
        return p
    }

    function stemOf(path) {
        var base = path.split("/").pop()
        return base.replace(/\.[^.]+$/, "")
    }

    // ---- begin / deadline / publish -------------------------------------

    property bool _begun: false
    property bool _matchAppearance: false
    property string _savedReceipt: ""
    property var _storedScheme: null
    property int _appearanceScheme: -1
    property var _inventory: []
    property var _episode: ({})
    property var _failedPaths: []
    property string _lastPlayedPath: ""

    // Called by Lock.qml once theme topics are known. Idempotent.
    function begin() {
        if (_begun)
            return
        _begun = true
        _matchAppearance = config.data.lockScreen?.matchDesktopAppearance === true
        managed.freeze(cacheBase + "/managed-v1", stateBase, sources)
        deadline.start()
        _savedReceipt = managed.playbackReceipt()
        _storedScheme = EpisodePlaylist.storedAppearance(EpisodePlaylist.parseReceipt(_savedReceipt))
        if (EpisodePlaylist.waitsForAppearance(_matchAppearance, _storedScheme, appearance.ready))
            appearance.start()
        checkAllDone()
    }

    Timer {
        id: deadline
        interval: 2000
        repeat: false
        onTriggered: root.publish(true)
    }

    function checkAllDone() {
        if (!_begun || internal.resolved)
            return
        if (EpisodePlaylist.waitsForAppearance(_matchAppearance, _storedScheme, appearance.ready))
            return
        for (let i = 0; i < inv.count; i++) {
            const o = inv.objectAt(i)
            // qmllint disable missing-property
            // objectAt() is typed QObject; the delegate below carries
            // done — dynamic by design.
            if (!o || !o.done) {
                // qmllint enable missing-property
                return
            }
        }
        publish(false)
    }

    function sourceKey(source) {
        // Changing a folder location must not preserve paths from the old
        // location while scanning the new one. Names are only presentation.
        return JSON.stringify([source.id, source.type, source.source])
    }

    function publish(timedOut) {
        if (internal.resolved)
            return
        deadline.stop()
        var inventory = []
        var unresolved = []
        for (let i = 0; i < sources.length; i++) {
            const o = inv.objectAt(i)
            const source = sources[i]
            const key = sourceKey(source)
            const complete = managed.forSource(source.id || "")
            const managedIds = ({})
            for (let n = 0; n < complete.length; n++) {
                complete[n].cached = true
                complete[n].sourceKey = key
                inventory.push(complete[n])
                managedIds[complete[n].assetId] = true
            }
            // qmllint disable missing-property
            // objectAt() is typed QObject; the delegates carry done/clips/
            // srcName — dynamic by design.
            if (!o || !o.done) {
                unresolved.push(key)
                if (timedOut && o)
                    Logger.w("SourceCache", "source \"" + o.srcName + "\" did not resolve in time; no clips from it this lock")
                continue
            }
            for (let j = 0; j < o.clips.length; j++) {
                if (!managedIds[o.clips[j]._stem]) {
                    o.clips[j].sourceKey = key
                    inventory.push(o.clips[j])
                }
            }
            // qmllint enable missing-property
        }
        _inventory = inventory
        _lastPlayedPath = managed.lastPlayedPath
        _appearanceScheme = EpisodePlaylist.episodeAppearance(_matchAppearance, _storedScheme, appearance.scheme, appearance.ready)
        const eligible = ThemeSelection.selectPlaylist(selectionPool(inventory), root.topics)
        const playable = availableItems(eligible).map(function (item) { return item.path })
        _episode = EpisodePlaylist.restoreOrChoose(_savedReceipt, inventory, playable, drawOpener, unresolved)
        _failedPaths = _episode.failed
        saveEpisode()
        var out = availableItems(_episode.playable)
        if (out.length === 0)
            out = fallbackPlaylist()
        internal.playlist = out
        internal.resolved = true
        if (timedOut)
            Logger.w("SourceCache", "inventory deadline hit; resolved with " + out.length + " clips")
        Logger.d("SourceCache", "resolved: " + out.length + " clips, topics=" + JSON.stringify(root.topics))
        var names = []
        for (let m = 0; m < out.length; m++)
            names.push(out[m].path.split("/").pop())
        Logger.d("SourceCache", "playlist: " + names.join(", "))
    }

    function drawOpener(count) {
        return managed.playbackStartIndex(count)
    }

    function saveEpisode() {
        if (!_episode.chosen && _appearanceScheme < 0)
            return
        managed.savePlaybackReceipt(_episode.ring, _failedPaths,
            EpisodePlaylist.receiptOwners(_episode.ring, _failedPaths, _episode.owners), _appearanceScheme, _episode.chosen)
    }

    function readyEntries(inventory) {
        return inventory.filter(function (clip) {
            return _failedPaths.indexOf(clip.path) === -1 && managed.available(clip.path)
        })
    }

    function selectionPool(inventory) {
        return _appearanceScheme >= 0 ? EpisodePlaylist.filterByAppearance(readyEntries(inventory), _appearanceScheme) : inventory
    }

    function availableItems(paths) {
        var out = []
        for (let i = 0; i < paths.length; i++) {
            const path = paths[i]
            if (_failedPaths.indexOf(path) === -1 && managed.available(path))
                out.push({ kind: "file", path: path })
        }
        return out
    }

    // Recovery uses only this episode's frozen configured-source pool. Never
    // rescan current.json, resurrect a removed source or ask for a download.
    function fallbackPlaylist() {
        if (_appearanceScheme >= 0) {
            const pool = EpisodePlaylist.filterByAppearance(readyEntries(_inventory), _appearanceScheme)
            return pool.map(function (clip) { return { kind: "file", path: clip.path } })
        }
        var cached = []
        var last = ""
        for (let i = 0; i < _inventory.length; i++) {
            const clip = _inventory[i]
            if (clip.path === _lastPlayedPath)
                last = clip.path
            if (clip.cached)
                cached.push(clip.path)
        }
        var candidates = availableItems(last ? [last].concat(cached) : cached)
        return candidates.length ? [candidates[0]] : []
    }

    function playbackFailed(path) {
        if (!internal.resolved || _failedPaths.indexOf(path) !== -1
                || !_inventory.some(function (clip) { return clip.path === path }))
            return
        _failedPaths = _failedPaths.concat([path])
        saveEpisode()
        var remaining = availableItems(_episode.playable)
        internal.playlist = remaining.length ? remaining : fallbackPlaylist()
    }

    // ---- per-source inventory -------------------------------------------

    Instantiator {
        id: inv
        model: root.sources

        delegate: QtObject {
            id: del
            required property var modelData
            readonly property string srcType: modelData.type
            readonly property string srcName: modelData.name
            readonly property string safeName: modelData.safeName !== undefined ? modelData.safeName : ""
            readonly property bool isRemote: srcType === "apple" || srcType === "community"

            property var clips: []
            property bool done: false

            property bool _invReady: false
            property bool _manifestReady: false

            function finish(list) {
                clips = list
                done = true
                root.checkAllDone()
            }

            // file: the clip itself, matched on its filename stem.
            function resolveFile() {
                var p = root.expandHome(modelData.source)
                finish([{ path: p, matchText: root.stemOf(p) }])
            }

            // folder: the model's name-ordered (case-insensitive) videos,
            // matched on filename stems. Nonrecursive per FolderListModel.
            function collectFolder() {
                var out = []
                for (let i = 0; i < invModel.count; i++) {
                    const p = invModel.get(i, "filePath")
                    if (p && p.length > 0)
                        out.push({ path: p, matchText: root.stemOf(p) })
                }
                finish(out)
            }

            // remote: clips = stems having BOTH name.mp4 (nonempty) and
            // name.mp4.done in one inventory; matchText from the manifest
            // (label/title/scene) joined to the actual file — metadata
            // never invents paths, and unmarked/partial files never play.
            function collectRemote() {
                var mp4 = ({})
                var doneMarks = ({})
                for (let i = 0; i < invModel.count; i++) {
                    const name = invModel.get(i, "fileName")
                    const p = invModel.get(i, "filePath")
                    const size = invModel.get(i, "fileSize")
                    if (!name || !p)
                        continue
                    if (name.slice(-5) === ".done") {
                        doneMarks[name.slice(0, -5)] = true
                    } else if (name.slice(-4) === ".mp4" && size > 0) {
                        mp4[name] = p
                    }
                }
                var entries = root._manifests[del.safeName]
                var assets = entries ? entries.assets : null
                var out = []
                for (const fname in mp4) {
                    // doneMarks keys are the marker's stem ("aaa111.mp4"
                    // for "aaa111.mp4.done"); the clip name is the same.
                    if (!doneMarks[fname])
                        continue
                    const stem = root.stemOf(fname)
                    let matchText = ""
                    if (assets) {
                        for (let a = 0; a < assets.length; a++) {
                            if (assets[a].id === stem) {
                                matchText = (assets[a].accessibilityLabel || "") + " "
                                          + (assets[a].title || "") + " "
                                          + (assets[a].scene || "")
                                break
                            }
                        }
                    }
                    out.push({ path: mp4[fname], matchText: matchText, _stem: stem, cached: true })
                }
                // FolderListModel sorts by name case-insensitively, but the
                // object built above lost that order — restore it by stem.
                out.sort(function (x, y) { var xl = x._stem.toLowerCase(), yl = y._stem.toLowerCase(); return xl < yl ? -1 : (xl > yl ? 1 : 0) })
                finish(out)
            }

            function maybeFinishRemote() {
                if (_invReady && _manifestReady)
                    collectRemote()
            }

            Component.onCompleted: {
                if (srcType === "file") {
                    resolveFile()
                } else if (srcType === "folder") {
                    // FolderListModel drives; a missing dir resolves to an
                    // empty inventory or is caught by the deadline.
                } else if (isRemote) {
                    // manifest FileView drives; the model below drives.
                } else {
                    finish([])   // unknown type: no clips, never an error
                }
            }

            // One directory inventory per folder/remote source.
            property FolderListModel invModel: FolderListModel {
                showDirs: false
                showHidden: false
                showDotAndDotDot: false
                sortField: FolderListModel.Name
                sortCaseSensitive: false
                nameFilters: del.srcType === "folder" ? root.vidFilters : ["*.mp4", "*.mp4.done"]
                folder: {
                    if (del.srcType === "folder")
                        return "file://" + root.expandHome(del.modelData.source)
                    if (del.isRemote)
                        return "file://" + root.cacheBase + "/" + del.safeName + "/videos"
                    return ""
                }

                onStatusChanged: {
                    if (status !== FolderListModel.Ready)
                        return
                    if (del.srcType === "folder")
                        del.collectFolder()
                    else if (del.isRemote) {
                        del._invReady = true
                        del.maybeFinishRemote()
                    }
                }
            }

            // One fresh nonblocking read of the remote manifest. Loaded
            // and load-failed are both readiness; the deadline bounds the
            // whole inventory regardless.
            property FileView manifest: FileView {
                blockLoading: false
                printErrors: false
                path: del.isRemote ? root.cacheBase + "/" + del.safeName + "/entries.json" : ""

                function parseManifest() {
                    var raw = manifest.text()
                    var parsed = null
                    if (raw && raw.length > 0) {
                        try { parsed = JSON.parse(raw) } catch (e) { parsed = null }
                    }
                    // Never memoize an early absent manifest forever: until
                    // the snapshot is frozen, content changes re-parse.
                    if (!root.resolved || parsed !== null)
                        root._manifests[del.safeName] = parsed
                }

                onLoaded: {
                    parseManifest()
                    del._manifestReady = true
                    del.maybeFinishRemote()
                }
                onTextChanged: {
                    if (!root.resolved)
                        parseManifest()
                }
                onLoadFailed: function (err) {
                    root._manifests[del.safeName] = null
                    del._manifestReady = true
                    del.maybeFinishRemote()
                }
            }
        }
    }

    function firstStill(items) {
        for (const item of items) {
            const record = managed.stillFor(item.path)
            if (record.path) return record
        }
        return ({})
    }

    // Resolve a playing path from the frozen generation or the legacy/local
    // source inventory. No network or service call on the playback path.
    function lookup(path) {
        if (!path || path.length === 0)
            return null
        var managedInfo = managed.lookup(path)
        if (managedInfo.assetKey) {
            const details = managedInfo.details
            managedInfo.name = details.name
            managedInfo.sourceName = details.sourceName
            managedInfo.poi = ClipCaptions.captionMap(details.captions)
            return managedInfo
        }
        var base = path.split("/").pop()
        var id = base.replace(/\.[^.]+$/, "")
        for (let i = 0; i < sources.length; i++) {
            const src = sources[i]
            if (src.type === "file") {
                if (expandHome(src.source) !== path)
                    continue
                return { id: id, name: base, sourceName: src.name }
            } else if (src.type === "folder") {
                const dir = expandHome(src.source)
                if (path !== dir && !path.startsWith(dir + "/"))
                    continue
                return { id: id, name: base, sourceName: src.name }
            } else {
                const prefix = cacheBase + "/" + src.safeName + "/videos/"
                if (!path.startsWith(prefix))
                    continue
                const entries = _manifests[src.safeName]
                const info = { id: id, name: base, sourceName: src.name }
                const assets = entries ? entries.assets : null
                if (assets) {
                    for (let a = 0; a < assets.length; a++) {
                        if (assets[a].id === id) {
                            info.name = assets[a].accessibilityLabel || assets[a].title || base
                            info.secondaryName = assets[a].title || ""
                            info.scene = assets[a].scene || ""
                            info.timeOfDay = assets[a].timeOfDay || ""
                            if (src.type === "community")
                                info.poi = assets[a].pointsOfInterest || ({})
                            break
                        }
                    }
                }
                return info
            }
        }
        return null
    }

    function reportPlayback(path) {
        _lastPlayedPath = path
        managed.reportPlayback(path)
    }
}
