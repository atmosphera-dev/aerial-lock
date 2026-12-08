import QtQuick
import Quickshell
import Quickshell.Io
import "../../Services"
import "ClockFonts.js" as ClockFontLogic

// Keep the opaque surface's background alone while preparing a candidate.
// A ready candidate takes over the shared draft via the writer handoff;
// a known failure or the prompt grace pins the built-in panel for the episode.
Item {
    id: root

    required property LockContext context
    required property Logger logger
    required property string configDir
    required property string effectiveTheme
    property bool bundledOnly: false
    property Item backdrop: null
    property bool allowLoading: false
    property bool fallbackPinned: false

    signal ready()
    signal fallbackRequested()

    readonly property string activeThemePath: internal.selectedPath
    readonly property bool usingFallback: internal.presentation === "fallback"
    readonly property bool settled: internal.presentation !== "background"
    readonly property var preferredTopics: internal.topics
    readonly property Item detailsTheme: internal.useTheme ? candidate.themeItem : null
    // Declarative focus is subject to the same authority boundary as the
    // focus callback. Displaying a mirror must not focus its native editor.
    readonly property bool editorActive: settled && context.auth.input.activeWriter >= 0
            && context.auth.input.activeWriter === context.auth.input.themeWriter
    // A custom theme may implement its own conforming writer rather than
    // AuthField. Surface activation selects that theme writer as well.
    property bool windowActive: Window.active
    onWindowActiveChanged: {
        root.context.auth.input.setWindowActive(root.context.auth.input.themeWriter, windowActive)
        if (windowActive && root.visible && root.enabled && root.settled) {
            root.context.auth.input.transferFocus(root.context.auth.input.themeWriter)
            Qt.callLater(root.focusInput)
        }
    }

    // QObject ownership stays with Lock's Scope; only visual attachment moves.
    // Clear the old backdrop before crossing windows, including equal geometry.
    function attachTo(attachment, scenery) {
        if (root.parent === attachment) {
            root.backdrop = scenery || null
            return
        }
        root.backdrop = null
        root.parent = attachment
        root.backdrop = scenery || null
        if (attachment)
            Qt.callLater(root.focusInput)
    }

    QtObject {
        id: internal
        objectName: "themeLifecycle"
        property bool complete: false
        property string presentation: "background"
        readonly property bool useTheme: presentation === "theme"
        property string phase: "waiting"
        property string name: ""
        property string selectedPath: ""
        property var topics: []
        // A candidate prepared successfully and is waiting for the shared
        // draft's handoff to complete before promotion.
        property bool handoffPending: false
        property int nominatedWriter: -1
        property int handoffGeneration: -1
    }

    function validThemeFilename(name) {
        return typeof name === "string" && name.length > 0 && name.length <= 255
            && name.slice(-4) === ".qml" && name.indexOf("/") === -1
            && name.indexOf("\\") === -1 && name.indexOf("..") === -1
            && name.indexOf(":") === -1
    }

    function settle(useTheme, topics) {
        if (root.settled && (useTheme || root.usingFallback))
            return
        promptGraceClock.stop()
        if (!useTheme) {
            internal.handoffPending = false
            context.auth.input.restoreThemeWriter(fallbackPanel.authWriterToken)
        }
        internal.topics = topics
        internal.presentation = useTheme ? "theme" : "fallback"
        if (!useTheme)
            root.fallbackRequested()
        const face = useTheme && root.bundledOnly
            ? ClockFontLogic.themeClockFace(internal.name, context.clock.fontChoice, context.clock.fontCatalogue).family : ""
        root.logger.d("ThemeHost", "loaded " + (useTheme ? "theme " + internal.selectedPath : "fallback panel")
                      + " topics=" + JSON.stringify(topics) + (face ? " face=" + face : ""))
        root.ready()
        Qt.callLater(root.focusInput)
    }

    function cancelPendingHandoff() {
        if (!internal.handoffPending)
            return
        internal.handoffPending = false
        context.auth.input.abortHandoff()
    }

    function failSelected(reason) {
        if (root.usingFallback)
            return
        cancelPendingHandoff()
        root.logger.w("ThemeHost", "theme " + internal.selectedPath + " failed: " + reason
                      + " - using built-in panel")
        settle(false, [])
    }

    // The candidate's editor claimed the shared draft: promote.
    function promote(writer, serial) {
        if (root.settled || !internal.handoffPending
                || writer !== internal.nominatedWriter || serial !== internal.handoffGeneration
                || root.context.auth.input.themeWriter !== writer)
            return
        internal.handoffPending = false
        const item = candidate.themeItem
        if (!item || root.readWriter(item) !== writer) {
            failSelected("theme vanished during handoff")
            return
        }
        item.focus = true
        settle(true, internal.topics)
    }

    function begin() {
        if (!internal.complete || !allowLoading || root.settled)
            return
        if (fallbackPinned) {
            settle(false, [])
            return
        }
        promptGraceClock.start()
        if (internal.phase !== "waiting")
            return
        internal.name = root.effectiveTheme
        internal.selectedPath = String(internal.name)
        if (!validThemeFilename(internal.name)) {
            failSelected("invalid filename")
            return
        }
        if (root.bundledOnly) {
            probeBundled()
            return
        }
        internal.phase = "user"
        internal.selectedPath = root.configDir + "/themes/" + internal.name
        userProbe.path = internal.selectedPath
    }

    function probeBundled(): void {
        internal.phase = "bundled"
        internal.selectedPath = Quickshell.shellDir + "/Themes/" + internal.name
        bundledProbe.path = internal.selectedPath
    }

    function loadCandidate() {
        if (root.settled || !allowLoading)
            return
        internal.phase = "candidate"
        // Bundled imports must share Quickshell's root URL/type identity.
        var url = internal.selectedPath.indexOf(Quickshell.shellDir + "/Themes/") === 0
                ? "root:/Themes/" + internal.name : "file://" + internal.selectedPath
        candidate.setSource(url, { "context": root.context })
    }

    function readTopics(item) {
        var topics = item.preferredTopics
        if (topics === undefined || topics === null)
            return []
        if (!Array.isArray(topics)) {
            root.logger.w("ThemeHost", "preferredTopics is not a list; treating as no preference")
            return []
        }
        var result = []
        for (let i = 0; i < topics.length; i++) {
            if (typeof topics[i] === "string")
                result.push(topics[i])
            else
                root.logger.w("ThemeHost", "preferredTopics[" + i + "] is not a string; dropped")
        }
        return result
    }

    // Like the optional focus hook, nomination is a structural theme-root
    // contract rather than a dependency on a particular bundled QML type.
    function readWriter(theme: var): int {
        if (!theme || !theme.hasOwnProperty("authWriterToken"))
            return -1
        var token = theme.authWriterToken
        return typeof token === "number" && token === Math.floor(token) ? token : -1
    }

    // Separate one-shot probes: switching a FileView's path in its own
    // completion handler can overlap the finishing and replacement reads.
    FileView {
        id: userProbe
        blockLoading: false
        printErrors: false
        onLoaded: {
            if (root.settled || internal.phase !== "user")
                return
            if (text().length === 0)
                root.failSelected("empty user override")
            else
                root.loadCandidate()
        }
        onLoadFailed: function (error) {
            if (root.settled || internal.phase !== "user")
                return
            if (error !== FileViewError.FileNotFound) {
                root.failSelected("user override: " + FileViewError.toString(error))
                return
            }
            root.probeBundled()
        }
    }

    FileView {
        id: bundledProbe
        blockLoading: false
        printErrors: false
        onLoaded: {
            if (root.settled || internal.phase !== "bundled")
                return
            if (text().length === 0)
                root.failSelected("empty bundled theme")
            else
                root.loadCandidate()
        }
        onLoadFailed: function (error) {
            if (!root.settled && internal.phase === "bundled")
                root.failSelected("bundled theme: " + FileViewError.toString(error))
        }
    }

    // User decision 2026-12-05. This is not a lock deadline.
    readonly property int promptGraceMs: 10000
    property Timer promptGraceClock: Timer { interval: root.promptGraceMs }
    Connections {
        target: root.promptGraceClock
        function onTriggered() { root.expirePromptGrace() }
    }

    function expirePromptGrace() {
        if (!root.allowLoading || root.settled)
            return
        failSelected(internal.handoffPending ? "theme editor did not claim the shared draft"
                                             : "loading deadline reached")
    }

    Connections {
        target: context.auth.input
        function onThemeWriterChanged() {
            root.context.auth.input.setWindowActive(root.context.auth.input.themeWriter, root.windowActive)
        }
        function onActiveWriterChanged() {
            if (root.context.auth.input.activeWriter >= 0
                    && root.context.auth.input.activeWriter === root.context.auth.input.themeWriter)
                Qt.callLater(root.focusInput)
        }
        function onHandoffCompleted(writer, handoffGeneration) {
            root.promote(writer, handoffGeneration)
        }
    }

    LockContent {
        id: fallbackPanel
        anchors.fill: parent
        context: root.context
        visible: root.usingFallback
        enabled: visible
        focus: visible && root.editorActive
    }

    Loader {
        id: candidate
        objectName: "themeCandidateLoader"
        anchors.fill: parent
        asynchronous: true
        // Settlement owns candidate lifetime, including an incubation that
        // has not completed yet. A pinned fallback retains no hidden theme.
        active: !root.usingFallback
        visible: internal.useTheme
        enabled: visible
        focus: internal.useTheme && root.editorActive
        readonly property Item themeItem: item as Item
        property bool prepared: false
        onItemChanged: {
            if (internal.useTheme && item === null)
                root.failSelected("theme vanished after promotion")
        }
        onLoaded: {
            if (root.settled || !root.allowLoading || root.fallbackPinned)
                return
            if (!themeItem) {
                root.failSelected("root is not a visual Item")
                return
            }
            try {
                prepared = true
                internal.topics = root.readTopics(item)
                // Read the component's public nomination, never its children.
                // A missing/invalid contract keeps the trusted fallback.
                const writer = root.readWriter(item)
                if (typeof writer !== "number" || writer < 0) {
                    root.failSelected("theme has no authWriterToken")
                    return
                }
                // Preparation alone does not settle presentation: the nominated
                // editor must claim the shared draft before the grace expires.
                internal.handoffPending = true
                internal.nominatedWriter = writer
                internal.handoffGeneration = root.context.auth.input.handoffGeneration + 1
                if (!root.context.auth.input.requestHandoff(writer))
                    root.failSelected("theme writer nomination failed")
            } catch (error) {
                root.failSelected("theme contract: " + error)
            }
        }
        onStatusChanged: {
            if (status !== Loader.Ready)
                prepared = false
            if (status === Loader.Error && !root.settled)
                root.failSelected("load error")
        }
    }

    // Themes have a visual Item contract, with an optional Item backdrop
    // (docs/theming.md). Bind the declared capability without requiring
    // user themes to inherit a particular bundled component.
    Binding {
        target: candidate.themeItem
        property: "backdrop"
        value: root.backdrop
        when: candidate.prepared && candidate.themeItem !== null
              && candidate.themeItem.hasOwnProperty("backdrop")
    }

    function focusInput() {
        if (!root.settled)
            return
        if (root.context.power.interactionActive) {
            if (root.visible && root.enabled && root.windowActive && internal.useTheme && candidate.themeItem)
                root.focusTheme(candidate.themeItem)
            return
        }
        if (!root.visible || !root.enabled || root.context.auth.input.themeWriter < 0)
            return
        root.context.auth.input.setWindowActive(root.context.auth.input.themeWriter, root.windowActive)
        if (root.windowActive)
            root.context.auth.input.transferFocus(root.context.auth.input.themeWriter)
        // Custom theme callbacks (including the root-focus fallback) must
        // obey the same native-composition boundary as the common editor.
        if (!root.editorActive)
            return
        if (!internal.useTheme) {
            fallbackPanel.focusInput()
            return
        }
        const item = candidate.themeItem
        if (!item)
            return
        root.focusTheme(item)
    }

    // User themes implement a structural contract, not a bundled base type.
    // Dispatch the optional callback at that boundary; visual attachment and
    // default focus use the validated Item declared by the loader.
    function focusTheme(theme: var) {
        try {
            if (typeof theme.focusInput === "function")
                theme.focusInput()
            else
                candidate.themeItem.forceActiveFocus()
        } catch (error) {
            root.logger.w("ThemeHost", "focus hook failed: " + error)
            candidate.themeItem.forceActiveFocus()
        }
    }

    onAllowLoadingChanged: begin()
    onFallbackPinnedChanged: {
        if (fallbackPinned && allowLoading && !root.settled) {
            cancelPendingHandoff()
            settle(false, [])
        }
    }
    Component.onCompleted: {
        internal.complete = true
        begin()
    }
}
