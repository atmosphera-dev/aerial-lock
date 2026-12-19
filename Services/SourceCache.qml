import QtQml
import QtQuick
import "ClipCaptions.js" as ClipCaptions
import Quickshell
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
// Scans run on the shared inventory worker with a 2000 ms deadline from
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
    LocalContent {
        id: managed
        onInventoryChanged: root.checkAllDone()
    }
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

    function enabledSources(inventory) {
        return inventory.filter(function (source) { return source.enabled !== false })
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
        managed.scanVideos(cacheBase + "/managed-v1", sources)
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
        if (!managed.inventoryReady) return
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
            const source = sources[i]
            const key = sourceKey(source)
            // At the episode deadline, keep already pinned managed objects
            // even if a local or legacy directory has not answered.
            const ready = managed.sourceReady(source.id || "")
            const rows = ready ? managed.videosFor(source.id || "") : managed.forSource(source.id || "")
            if (!ready)
                unresolved.push(key)
            for (const row of rows) {
                if (!ready) row.cached = true
                row.sourceKey = key
                inventory.push(row)
            }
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
        return _inventory.find(row => row.path === path) || null
    }

    function slideshowInfo(path) {
        const info = lookup(path)
        if (!info)
            return null
        const still = info.assetKey ? managed.stillFor(path) : ({})
        return {path, name: info.name ?? "", sourceName: info.sourceName ?? "", poi: info.poi ?? ({}),
            duration: info.duration ?? 0, stillPath: still.path ?? "", stillTime: still.time ?? -1}
    }

    function reportPlayback(path) {
        _lastPlayedPath = path
        managed.reportPlayback(path)
    }
}
