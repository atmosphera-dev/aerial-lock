import QtQuick
import Quickshell
import AerialLock.Native
import "BackgroundChain.js" as BackgroundChain
import "PlaybackDemand.js" as PlaybackDemand
import "ClockFonts.js" as ClockFontLogic
import Quickshell.Wayland
import "../../Services"
import "../../Services/ClipCaptions.js" as ClipCaptions
import "../../Services/ThemeSelection.js" as ThemeSelection

Scope {
    id: root

    required property ConfigStore config
    required property Logger logger

    signal unlocked()
    signal unlockRequested()

    property bool locked: true
    property bool unlockHandled: false
    // The compositor's ext-session-lock `locked` confirmation for this lock.
    readonly property bool secure: root.lockEndpoint.secure
    // Construct-time native boundary seam; normal shells use WlSessionLock.
    property var sessionLockOverride: null
    readonly property var lockEndpoint: root.sessionLockOverride || sessionLock

    Binding {
        target: root.lockEndpoint
        property: "locked"
        value: root.locked
        when: root.sessionLockOverride !== null
    }

    // d43: the response accepted from the shared draft, queued for PAM's
    // first password prompt (first prompt with leading-space filtering off).
    // null = no queued response. Empty initial submissions
    // don't start PAM; empty answers to active prompts go straight to PAM. Cleared
    // before pam.respond, and on failure, abort and teardown.
    property var acceptedResponse: null
    readonly property bool ignoreLeadingSpaces: root.config.data.ignoreLeadingSpaces === true
    // True exactly while a PAM call is in flight (start/respond until its
    // next prompt, completion or error). The PAM watchdog follows it: it never
    // runs while PAM waits for the user.
    property bool unlockInProgress: false
    onUnlockInProgressChanged: {
        if (unlockInProgress)
            watchdog.restart()
        else
            watchdog.stop()
    }
    property bool attemptCancelled: false
    property string authStatusMessage: ""
    property bool responseLimitHint: false
    readonly property string statusMessage: responseLimitHint
            ? (i18n.passwordTooLongBytes || "Password too long (maximum %1 UTF-8 bytes)")
                .replace("%1", String(lockContext.auth.maxResponseSize - 1))
            : authStatusMessage
    property int authState: authIdle
    property bool passwordRejected: false

    readonly property int authIdle: 0
    readonly property int authPrompting: 1
    readonly property int authAuthenticating: 2
    readonly property int authFailed: 3
    readonly property int authMaxTries: 4
    readonly property int authError: 5
    readonly property int authSuccess: 6
    readonly property bool authIsError: authState === authFailed
            || authState === authMaxTries
            || authState === authError

    function authStateName(state) {
        switch (state) {
        case root.authIdle: return "idle"
        case root.authPrompting: return "prompting"
        case root.authAuthenticating: return "authenticating"
        case root.authFailed: return "failed"
        case root.authMaxTries: return "max-tries"
        case root.authError: return "error"
        case root.authSuccess: return "success"
        }
        return "unknown"
    }

    function rejectsPassword(state): bool {
        return state === root.authFailed || state === root.authMaxTries
    }

    // The auth owner emits once, before a synchronous PAM callback can move
    // it again. Reasons are fixed labels, never prompts, responses or input.
    function setAuthState(state, reason) {
        if (root.rejectsPassword(state))
            root.passwordRejected = true
        if (root.authState === state)
            return
        logger.i("lock-state", "auth " + root.authStateName(root.authState)
                 + " -> " + root.authStateName(state) + " reason=" + reason)
        root.authState = state
    }

    property bool _authenticatedUnlock: false
    readonly property bool authenticatedUnlock: _authenticatedUnlock

    function requestUnlock(reason) {
        if (!root.locked)
            return
        root._authenticatedUnlock = reason === "pam-success" && root.secure && !root.unlockHandled
        root.powerEndpoint.cancel()
        logger.i("lock-state", "lock " + (root.secure ? "engaged" : "requested")
                 + " -> unlock-requested reason=" + reason)
        root.unlockRequested()
        root.locked = false
        // Read the native getters after the setter returns, even if it omitted
        // its notify signal (Quickshell 0.3.2). Also escape a setter that is
        // still realizing its target; notifications can arrive reentrantly.
        Qt.callLater(root.observeRelease)
        root.observeRelease()
    }

    function observeRelease() {
        if (root.unlockHandled || root.lockEndpoint.locked || root.lockEndpoint.secure)
            return
        root.unlockHandled = true
        // Native surfaces can retire before the shell's deferred teardown.
        // Confirmed release is terminal: do not migrate the panel between
        // disappearing surfaces while the release stack is still unwinding.
        root.tearingDown = true
        logger.i("lock-state", "lock " + (root.locked ? "requested-or-engaged" : "unlock-requested")
                 + " -> released reason=" + (root.locked ? "compositor-invalidated" : "compositor-unlocked"))
        if (root.locked)
            logger.w("aerial-lock", "lock invalidated externally by compositor")
        root.unlocked()
    }

    readonly property var i18n: config.i18n

    // Construct-time test seam (Tests/lock-lifecycle-shell.qml); the
    // production shell never overrides the real PAM context.
    property var pamEndpoint: pam
    // Construct-time platform boundary, following pamEndpoint. Production
    // always uses the native owner; the real-session test supplies its peer.
    property var powerEndpoint: powerActions
    readonly property bool powerEnabled: root.config.data.powerActions
            ? root.config.data.powerActions.enabled : false
    readonly property LockContext context: lockContext

    property string panelScreenName: ""
    property bool themeFallbackPinned: false
    property bool themeTopicsSet: false

    // Output failover: every lock surface registers {surface, screen,
    // attachment (its content item), background}. The panel output is
    // selected among *usable* registrations — a registered surface whose
    // screen is still in Quickshell.screens — and stays pinned while it
    // exists. A nonempty screen list alone does not prove a lock surface.
    property var surfaceRecords: []
    property bool tearingDown: false

    // Video background resolution (d36/d40): SourceCache publishes ONE
    // frozen playlist per lock after its nonblocking inventory resolves
    // (theme topics applied, 2000 ms deadline). Still or solid while it
    // resolves; authentication never waits on it. LockBackground.qml is
    // the only MpvQml importer and only activates with a nonempty list —
    // libmpv never starts for nothing. qt6-mpvqml itself is a hard
    // dependency (README).
    readonly property var bgItems: sourceCache.playlist
    readonly property bool hasBackground: sourceCache.resolved && bgItems.length > 0
    readonly property string pictureStart: root.config.data.fallbackBackground?.mode ?? "desktop"
    readonly property string chosenImagePath: root.config.data.fallbackBackground?.imagePath ?? ""
    readonly property var stillClip: pictureStart === "still" ? sourceCache.firstStill(bgItems) : ({})
    readonly property string stillPath: stillClip.path ?? ""
    readonly property bool stillsOnBattery: root.config.data.lockScreen?.video?.stillOnBattery ?? false
    property string lastKnownPower: "unknown"
    // The picture last on screen: `position` continues its still schedule,
    // `resumeAt` is where video picks it up (for a still, its frame's own time).
    property var lastPresentedMedia: null
    // Where the next player starts. Each player reads it once, on load, so
    // saving it never reloads one that is already playing.
    property var videoResume: ({})
    readonly property string videoState: BackgroundChain.videoState({
        videoEnabled: root.config.data.lockScreen?.video?.enabled ?? true,
        videoOnBattery: root.config.data.lockScreen?.video?.onBattery ?? true,
        videoStillOnBattery: root.stillsOnBattery,
        power: companion.power === "unknown" && root.stillsOnBattery && root.lastKnownPower === "battery"
            ? "battery" : companion.power,
        clipsReady: root.hasBackground
    })
    readonly property var stillDetails: selectedBackground?.presented ? null : stillSlideshow.currentFrame
    readonly property string videoDetailsPath: selectedBackground?.presented ? (selectedBackground.currentFilename || "")
        : stillDetails ? stillDetails.path
        : pictureKindForScreen(selectedSurface?.screen) === "still" ? (stillClip.clip ?? "") : ""
    readonly property real videoDetailsPosition: selectedBackground?.presented ? selectedBackground.position
        : stillDetails ? stillDetails.captionAt : videoDetailsPath ? (stillClip.time ?? 0) : 0
    onVideoDetailsPathChanged: updateVideoInfo(videoDetailsPath)
    onVideoDetailsPositionChanged: updatePoi(videoDetailsPosition)
    onStillDetailsChanged: updatePoi(videoDetailsPosition)
    onStillPathChanged: refreshStillImages()
    onVideoStateChanged: {
        if (videoState !== "plays" && sourceCache.resolved)
            logger.i("playback", "video off reason=" + (videoState === "off" ? "setting" : videoState))
        // Power can return before the first still commits.
        if (videoState === "battery-stills")
            saveVideoResume()
        Qt.callLater(root.retireStillHandoff)
    }
    readonly property var selectedSurface: {
        var usable = root.usableSurfaces()
        for (let i = 0; i < usable.length; i++) {
            if (usable[i].screen.name === root.panelScreenName)
                return usable[i]
        }
        return null
    }
    // The one producer of the shared video/accent presentation.
    readonly property LockBackground selectedBackground: selectedSurface ? selectedSurface.background : null
    readonly property var surfacePower: collectSurfacePower(usableSurfaces())
    readonly property bool allOutputsOff: Object.values(surfacePower).every(power => power === "off")
    // The one decision whether anything of the panel is drawn. The theme, the
    // details, the clock and the panel output's input sink all follow it.
    // Deferred both ways: a waking key first reaches the hidden editor, and an
    // ending composition publishes its commit before the panel leaves.
    property bool panelPresented: true
    readonly property bool panelWanted: PlaybackDemand.panelPresented({
        power: selectedSurface?.observer?.power ?? "unknown",
        inputSinceOff: selectedSurface?.observer?.inputSinceOff ?? false,
        settled: themeHost.settled,
        composing: lockContext.auth.input.compositionActive
    })
    onPanelWantedChanged: Qt.callLater(root.reconcilePresentation)
    readonly property bool videoHandoffReady: {
        const surfaces = usableSurfaces()
        return surfaces.length > 0 && surfaces.every(record => record.background?.presented)
    }
    onVideoHandoffReadyChanged: Qt.callLater(root.retireStillHandoff)
    // Private per-locker runtime directory created by the launch wrapper
    // (Scripts/aerial-lock-run). Frame grabs never fall back to /tmp:
    // without it, accent sensing is simply off.
    readonly property string frameDirectory: Quickshell.env("AERIAL_LOCK_RUNTIME_DIR") || ""

    SourceCache {
        id: sourceCache
        config: root.config
    }
    readonly property alias slideshowSources: sourceCache

    SegmentStillExtractor { id: stillExtractor }
    StillSlideshow {
        id: stillSlideshow
        extractor: stillExtractor
        sourceCache: root.slideshowSources
        playlist: root.bgItems
        active: root.locked && root.videoState === "battery-stills"
        dpmsPaused: root.allOutputsOff
        initialMedia: root.lastPresentedMedia
        onClipDisplayed: path => root.reportPlayedClip(path)
        onCurrentFrameChanged: {
            if (!currentFrame)
                return
            // If power changes again before video presents, this is still
            // the last visible position. A decoded video alone cannot replace it.
            root.rememberPresentedMedia(currentFrame.path, currentFrame.position, currentFrame.actualAt)
            root.saveVideoResume()
            root.logger.d("StillSlideshow", "presented " + JSON.stringify({
                path: currentFrame.path, at: currentFrame.actualAt, start: currentFrame.start, end: currentFrame.end,
                caption: currentFrame.caption, accent: String(currentFrame.accent)
            }))
        }
        onCandidateFrameChanged: Qt.callLater(root.checkStillReadiness)
        onDpmsPausedChanged: if (active) root.logger.d("StillSlideshow", dpmsPaused ? "DPMS paused" : "DPMS resumed")
    }

    Connections {
        target: root.selectedBackground
        function onPresentedChanged() { root.rememberPresentedVideo() }
        function onPositionChanged() { root.rememberPresentedVideo() }
    }

    function rememberPresentedMedia(path: string, position: real, resumeAt: real): void {
        root.lastPresentedMedia = {path, position, resumeAt}
    }

    function saveVideoResume(): void {
        const media = root.lastPresentedMedia
        if (media)
            root.videoResume = {clip: media.path, time: media.resumeAt}
    }

    function rememberPresentedVideo(): void {
        const video = selectedBackground
        if (root.videoState === "plays" && video?.presented && video.currentFilename)
            root.rememberPresentedMedia(video.currentFilename, video.position, video.position)
    }

    function rotateForVideoResume(items: var, path: string): var {
        const index = items.findIndex(item => item.path === path)
        return index > 0 ? items.slice(index).concat(items.slice(0, index)) : items
    }

    function collectSurfacePower(surfaces: var): var {
        const result = ({})
        for (const record of surfaces)
            result[record.screen.name] = record.observer?.power ?? "unknown"
        return result
    }

    function retireStillHandoff(): void {
        if (stillSlideshow.currentFrame && !stillSlideshow.active
                && (root.videoState !== "plays" || root.videoHandoffReady)) {
            if (root.videoState === "plays")
                root.logger.d("StillSlideshow", "video presented on all outputs")
            stillSlideshow.videoPresented()
        }
    }

    function checkStillReadiness(): void {
        const frame = stillSlideshow.candidateFrame
        const surfaces = usableSurfaces()
        if (!frame || surfaces.length === 0)
            return
        if (surfaces.some(record => record.surface.stillStatus === Image.Error))
            stillSlideshow.imageFailed(frame.token)
        else if (surfaces.every(record => record.surface.stillStatus === Image.Ready))
            stillSlideshow.imageReady(frame.token)
    }

    function reportPlayedClip(path: string): void {
        sourceCache.reportPlayback(path)
        const info = sourceCache.lookup(path)
        if (info && info.assetKey)
            companion.reportPlayback(root.config.profile, info.assetKey)
    }

    function refreshStillImages() {
        stillImages.refreshCandidates(BackgroundChain.picturesFrom(pictureStart), stillPath, chosenImagePath,
                                      Quickshell.screens.map(screen => screen.name))
    }

    function stillSourceForScreen(screen) {
        return screen ? (stillImages.sources[screen.name] || "") : ""
    }

    function pictureKindForScreen(screen) {
        return screen ? (stillImages.kinds[screen.name] || "solid") : "solid"
    }

    StillImageResolver { id: stillImages }
    Connections {
        target: Quickshell
        function onScreensChanged() { root.refreshStillImages() }
    }

    CompanionClient {
        id: companion
        onPowerChanged: if (power !== "unknown") root.lastKnownPower = power
    }

    // d38: the one context object the panel (and future themes) consume.
    // Lock.qml owns every binding into it; LockContext itself knows no
    // PAM, no MpvQml, no pixels.
    //
    // Grouped-property syntax on alias groups (auth.status: …) compiles
    // under qmllint but the runtime rejects it ("Cannot assign to
    // non-existent property") — aliases carry no static group type. Bind
    // via Binding elements instead.
    Formats { id: formats }
    readonly property var clockFontCatalogue: formats.clockFontCatalog(Qt.resolvedUrl("../../Themes/fonts/catalog.json"))
    readonly property var detailSettings: root.config.data.lockScreen?.details ?? ({})
    readonly property var formattedClock: formats.clockParts(lockContext.clock.now, root.config.data.formats || ({}))
    Binding { target: lockContext.clock; property: "use12Hour"; value: root.formattedClock.use12Hour }
    Binding { target: lockContext.clock; property: "hours"; value: root.formattedClock.hours }
    Binding { target: lockContext.clock; property: "minutes"; value: root.formattedClock.minutes }
    Binding { target: lockContext.clock; property: "meridiem"; value: root.formattedClock.meridiem }
    Binding { target: lockContext.clock; property: "timeText"; value: root.formattedClock.timeText }
    Binding { target: lockContext.clock; property: "longDate"; value: root.formattedClock.longDate }
    Binding { target: lockContext.clock; property: "monthDay"; value: root.formattedClock.monthDay }
    Binding { target: lockContext.clock; property: "weekday"; value: root.formattedClock.weekday }
    Binding { target: lockContext.clock; property: "fontCatalogue"; value: root.clockFontCatalogue }
    Binding { target: lockContext.clock; property: "fontFamily"; value: root.clockFontFamily() }
    Binding { target: lockContext.clock; property: "fontChoice"; value: root.clockFontChoice }
    Binding { target: lockContext.details; property: "enabled"; value: root.detailSettings.enabled ?? true }
    Binding { target: lockContext.details; property: "showName"; value: root.detailSettings.name?.show ?? true }
    Binding { target: lockContext.details; property: "showCaptions"; value: root.detailSettings.caption?.show ?? true }
    Binding { target: lockContext.details; property: "showSource"; value: root.detailSettings.source ?? false }
    Binding { target: lockContext.details; property: "namePosition"; value: root.detailSettings.name?.position ?? "bottom-left" }
    Binding { target: lockContext.details; property: "captionPosition"; value: root.detailSettings.caption?.position ?? "bottom-left" }
    Binding { target: lockContext.message; property: "text"; value: root.config.data.lockScreen?.message?.text ?? "" }
    Binding { target: lockContext.message; property: "show"; value: root.config.data.lockScreen?.message?.show ?? "always" }
    Binding { target: lockContext.auth; property: "passwordRejected"; value: root.passwordRejected }

    readonly property string clockFontChoice: ClockFontLogic.choiceForTheme(
        root.config.data.lockScreen?.clockFonts ?? ({}), root.effectiveTheme)
    function clockFontFamily(): string {
        return ClockFontLogic.resolve(root.config.data.lockScreen?.clockFonts ?? ({}),
                                     root.effectiveTheme, root.clockFontCatalogue)
    }

    LockContext {
        id: lockContext
        clockActive: root.panelPresented
        displaySleepAllowed: root.locked && root.secure && !root.tearingDown && !root.unlockHandled
        onDisplaySleepRequested: root.requestDisplaySleep()

        Component.onCompleted: {
            auth.input.normalizeDraft = draft => root.normalizePasswordDraft(draft)
            submitRequested.connect(root.tryUnlock)
            dismissRequested.connect(root.dismissRequested)
            powerRequested.connect(root.requestPower)
            powerConfirmRequested.connect(function () { root.powerEndpoint.confirm() })
            powerCancelRequested.connect(function () { root.powerEndpoint.cancel() })
            powerErrorDismissRequested.connect(function () { root.powerEndpoint.clearError() })
        }
    }

    MonitorSleep {
        id: monitorSleep
        secure: root.locked && root.secure && !root.tearingDown
        powers: Object.values(root.surfacePower)
        logger: root.logger
        sleepEnabled: root.config.data.lockScreen?.monitorSleep?.enabled ?? false
        sleepSeconds: root.config.data.lockScreen?.monitorSleep?.seconds ?? 600
        allowed: root.displaySleepAllowed
        onBattery: companion.power === "battery"
    }
    readonly property bool displaySleepAllowed: lockContext.displaySleepAllowed
        && !root.unlockInProgress && !lockContext.power.interactionActive
    function requestDisplaySleep() {
        if (root.displaySleepAllowed)
            monitorSleep.requestSleep()
    }

    Binding { target: lockContext.auth; property: "status"; value: root.statusMessage }
    Binding { target: lockContext.auth; property: "inProgress"; value: root.unlockInProgress }
    Binding { target: lockContext.auth; property: "isError"; value: root.authIsError }
    Binding {
        target: lockContext.auth
        property: "awaitingResponse"
        value: root.authState === root.authPrompting
            && root.pamEndpoint.active && root.pamEndpoint.responseRequired
    }
    // PAM retains the previous echo mode after completion/abort. It is
    // meaningful only for a response requested by the active conversation.
    Binding { target: lockContext.auth; property: "responseVisible"; value: root.pamEndpoint.active && root.pamEndpoint.responseRequired && root.pamEndpoint.responseVisible }
    Binding { target: lockContext.auth; property: "maxResponseSize"; value: config.pamLimits.maxResponseSize }
    Binding { target: lockContext.auth; property: "dismissAvailable"; value: config.buildFlags.debugAllowDismiss }

    PowerActions { id: powerActions }
    Binding { target: root.powerEndpoint; property: "enabled"; value: root.powerEnabled }
    Binding { target: root.powerEndpoint; property: "secure"; value: root.locked && root.secure && !root.tearingDown }
    Binding { target: lockContext.power; property: "enabled"; value: root.powerEnabled }
    Binding { target: lockContext.power; property: "canSuspend"; value: root.powerEndpoint.canSuspend }
    Binding { target: lockContext.power; property: "canHibernate"; value: root.powerEndpoint.canHibernate }
    Binding { target: lockContext.power; property: "canReboot"; value: root.powerEndpoint.canReboot }
    Binding { target: lockContext.power; property: "canPowerOff"; value: root.powerEndpoint.canPowerOff }
    Binding { target: lockContext.power; property: "suspendReason"; value: root.powerReason(root.powerEndpoint.suspendReason) }
    Binding { target: lockContext.power; property: "hibernateReason"; value: root.powerReason(root.powerEndpoint.hibernateReason) }
    Binding { target: lockContext.power; property: "rebootReason"; value: root.powerReason(root.powerEndpoint.rebootReason) }
    Binding { target: lockContext.power; property: "powerOffReason"; value: root.powerReason(root.powerEndpoint.powerOffReason) }
    Binding { target: lockContext.power; property: "state"; value: root.powerEndpoint.state }
    Binding { target: lockContext.power; property: "pendingAction"; value: root.powerEndpoint.pendingAction }
    Binding { target: lockContext.power; property: "activeAction"; value: root.powerEndpoint.activeAction }
    Binding { target: lockContext.power; property: "blockerWho"; value: root.powerEndpoint.blockerWho }
    Binding { target: lockContext.power; property: "blockerWhy"; value: root.powerEndpoint.blockerWhy }
    Binding { target: lockContext.power; property: "confirmationRequired"; value: root.powerEndpoint.confirmationRequired }
    Binding { target: lockContext.power; property: "busy"; value: root.powerEndpoint.busy }
    Binding { target: lockContext.power; property: "error"; value: {
            if (root.powerEndpoint.errorCode === "inhibited") {
                const who = root.powerEndpoint.blockerWho
                const why = root.powerEndpoint.blockerWhy
                const pattern = !who ? lockContext.labels.powerBlockedByApplication
                        : why ? lockContext.labels.powerBlockedBy : lockContext.labels.powerBlockedByName
                const values = [root.powerActionLabel(root.powerEndpoint.activeAction), who, why]
                return pattern.replace(/%([123])/g, function(match, number) { return values[Number(number) - 1] })
            }
            if (root.powerEndpoint.errorCode === "failed") {
                switch (root.powerEndpoint.activeAction) {
                case "reboot": return lockContext.labels.powerRestartFailed
                case "powerOff": return lockContext.labels.powerOffFailed
                case "suspend": return lockContext.labels.powerSuspendFailed
                case "hibernate": return lockContext.labels.powerHibernateFailed
                }
            }
            return root.powerReason(root.powerEndpoint.errorCode)
        } }
    Binding { target: lockContext.power; property: "status"; value: {
            if (root.powerEndpoint.state === "checking") return lockContext.labels.powerChecking
            if (root.powerEndpoint.state === "executing" || root.powerEndpoint.state === "waiting") {
                switch (root.powerEndpoint.pendingAction) {
                case "reboot": return lockContext.labels.powerRestarting
                case "powerOff": return lockContext.labels.powerShuttingDown
                case "suspend": return lockContext.labels.powerSuspending
                case "hibernate": return lockContext.labels.powerHibernating
                }
            }
            return ""
        } }

    function powerActionLabel(action) {
        switch (action) {
        case "suspend": return lockContext.labels.powerSuspend
        case "hibernate": return lockContext.labels.powerHibernate
        case "reboot": return lockContext.labels.powerReboot
        case "powerOff": return lockContext.labels.powerOff
        }
        return ""
    }

    function powerReason(reason) {
        switch (reason) {
        case "": return ""
        case "unknown": return lockContext.labels.powerChecking
        case "unsupported": return lockContext.labels.powerNotSupported
        case "authorization": return lockContext.labels.powerAuthorizationRequired
        case "denied": return lockContext.labels.powerDenied
        case "inhibited": return lockContext.labels.powerInhibited
        case "service": return lockContext.labels.powerServiceUnavailable
        case "uncertain": return lockContext.labels.powerUncertain
        case "cancelled": return lockContext.labels.powerCancelled
        case "in-progress": return lockContext.labels.powerAlreadyInProgress
        case "failed": return lockContext.labels.powerFailed
        }
        return lockContext.labels.powerUnavailable
    }

    function requestPower(action) {
        if (!root.powerEnabled || !root.locked || !root.secure || root.tearingDown
                || lockContext.power.interactionActive)
            return
        var available = action === "suspend" ? root.powerEndpoint.canSuspend
                : action === "hibernate" ? root.powerEndpoint.canHibernate
                : action === "reboot" ? root.powerEndpoint.canReboot
                : action === "powerOff" ? root.powerEndpoint.canPowerOff : false
        if (available) {
            root.attemptCancelled = true
            root.acceptedResponse = null
            root.pamEndpoint.abort()
            root.enterPrompting("", "power-interaction")
        }
        root.powerEndpoint.request(action)
    }

    Connections {
        target: lockContext.power
        function onInteractionActiveChanged() {
            if (!lockContext.power.interactionActive && root.locked)
                Qt.callLater(themeHost.focusInput)
        }
    }

    // A hint overlays the current auth status only until the next content
    // change. Every PAM status update replaces it, even an identical prompt.
    function setAuthStatus(message) {
        root.responseLimitHint = false
        root.authStatusMessage = message
    }

    Connections {
        target: lockContext.auth.input
        function onResponseLimitRejected() {
            if (lockContext.auth.maxResponseSize > 0 && !root.unlockInProgress)
                root.responseLimitHint = true
        }
        function onTextChanged() { root.responseLimitHint = false }
    }

    Connections {
        target: lockContext.auth
        function onMaxResponseSizeChanged() { root.responseLimitHint = false }
    }

    Binding { target: lockContext.session; property: "outputName"; value: root.panelScreenName }
    Binding { target: lockContext.session; property: "loginName"; value: root.pamEndpoint.user }
    Binding { target: lockContext.session; property: "avatarPath"; value: {
            var home = Quickshell.env("HOME")
            return home && home.length > 0 ? home + "/.face" : ""
        } }

    // d40 presentation projections: the panel and themes read metrics,
    // colors and labels from the context alone — neither ConfigStore nor
    // Logger crosses into theme code. Labels carry the shipped English
    // fallback so a theme never renders an empty prompt.
    Binding { target: lockContext.panel; property: "widthMax"; value: config.data.panel.widthMax }
    Binding { target: lockContext.panel; property: "fieldHeight"; value: config.data.panel.fieldHeight }
    Binding { target: lockContext.panel; property: "radius"; value: config.data.panel.radius }
    Binding { target: lockContext.panel; property: "fieldRadius"; value: config.data.panel.fieldRadius }
    Binding { target: lockContext.panel; property: "outerMargin"; value: config.data.panel.outerMargin }
    Binding { target: lockContext.panel; property: "spacing"; value: config.data.panel.spacing }
    Binding { target: lockContext.panel; property: "fontSize"; value: config.data.panel.fontSize }

    Binding { target: lockContext.colors; property: "text"; value: config.data.colors.text }
    Binding { target: lockContext.colors; property: "textError"; value: config.data.colors.textError }
    Binding { target: lockContext.colors; property: "input"; value: config.data.colors.input }
    Binding { target: lockContext.colors; property: "panelFill"; value: config.data.colors.panelFill }
    Binding { target: lockContext.colors; property: "panelBorder"; value: config.data.colors.panelBorder }
    Binding { target: lockContext.colors; property: "fieldFill"; value: config.data.colors.fieldFill }
    Binding { target: lockContext.colors; property: "fieldBorderFocused"; value: config.data.colors.fieldBorderFocused }
    Binding { target: lockContext.colors; property: "fieldBorder"; value: config.data.colors.fieldBorder }

    Binding { target: lockContext.labels; property: "prompt"; value: i18n.prompt || "Enter password" }
    Binding { target: lockContext.labels; property: "authenticating"; value: i18n.authenticating || "Authenticating..." }
    Binding { target: lockContext.labels; property: "authFailed"; value: i18n.authFailed || "Authentication failed" }
    Binding { target: lockContext.labels; property: "maxTries"; value: i18n.maxTries || "Too many attempts" }
    Binding { target: lockContext.labels; property: "authError"; value: i18n.authError || "Authentication error" }
    Binding { target: lockContext.labels; property: "timedOut"; value: i18n.timedOut || "Authentication timed out — try again" }
    Binding { target: lockContext.labels; property: "dismissDebug"; value: i18n.dismissDebug || "Dismiss (debug)" }
    Binding { target: lockContext.labels; property: "unlocked"; value: i18n.unlocked || "Unlocked" }
    Binding { target: lockContext.labels; property: "powerSuspend"; value: i18n.powerSuspend || "Suspend" }
    Binding { target: lockContext.labels; property: "powerHibernate"; value: i18n.powerHibernate || "Hibernate" }
    Binding { target: lockContext.labels; property: "powerReboot"; value: i18n.powerReboot || "Restart" }
    Binding { target: lockContext.labels; property: "powerOff"; value: i18n.powerOff || "Shut down" }
    Binding { target: lockContext.labels; property: "powerTitlePower"; value: i18n.powerTitlePower || "Power" }
    Binding { target: lockContext.labels; property: "powerTitleReboot"; value: i18n.powerTitleReboot || "Reboot" }
    Binding { target: lockContext.labels; property: "powerTitleSleep"; value: i18n.powerTitleSleep || "Sleep" }
    Binding { target: lockContext.labels; property: "powerTitleShutDown"; value: i18n.powerTitleShutDown || "Shut Down" }
    Binding { target: lockContext.labels; property: "powerTitleShutdown"; value: i18n.powerTitleShutdown || "Shutdown" }
    Binding { target: lockContext.labels; property: "powerConfirmQuestion"; value: i18n.powerConfirmQuestion || "Are you sure?" }
    Binding { target: lockContext.labels; property: "powerCancel"; value: i18n.powerCancel || "Cancel" }
    Binding { target: lockContext.labels; property: "powerDismiss"; value: i18n.powerDismiss || "Dismiss" }
    Binding { target: lockContext.labels; property: "powerChecking"; value: i18n.powerChecking || "Checking availability..." }
    Binding { target: lockContext.labels; property: "powerRequesting"; value: i18n.powerRequesting || "Requesting %1..." }
    Binding { target: lockContext.labels; property: "powerRestarting"; value: i18n.powerRestarting || "Restarting..." }
    Binding { target: lockContext.labels; property: "powerShuttingDown"; value: i18n.powerShuttingDown || "Shutting down..." }
    Binding { target: lockContext.labels; property: "powerSuspending"; value: i18n.powerSuspending || "Suspending..." }
    Binding { target: lockContext.labels; property: "powerHibernating"; value: i18n.powerHibernating || "Hibernating..." }
    Binding { target: lockContext.labels; property: "powerRestartFailed"; value: i18n.powerRestartFailed || "The system could not restart." }
    Binding { target: lockContext.labels; property: "powerOffFailed"; value: i18n.powerOffFailed || "The system could not shut down." }
    Binding { target: lockContext.labels; property: "powerSuspendFailed"; value: i18n.powerSuspendFailed || "The system could not suspend." }
    Binding { target: lockContext.labels; property: "powerHibernateFailed"; value: i18n.powerHibernateFailed || "The system could not hibernate." }
    Binding { target: lockContext.labels; property: "powerBlockedBy"; value: i18n.powerBlockedBy || "%1 is blocked by %2: %3" }
    Binding { target: lockContext.labels; property: "powerBlockedByName"; value: i18n.powerBlockedByName || "%1 is blocked by %2." }
    Binding { target: lockContext.labels; property: "powerBlockedByApplication"; value: i18n.powerBlockedByApplication || "%1 is blocked by an application." }
    Binding { target: lockContext.labels; property: "powerUnavailable"; value: i18n.powerUnavailable || "This action is not available." }
    Binding { target: lockContext.labels; property: "powerNotSupported"; value: i18n.powerNotSupported || "This system does not support this action." }
    Binding { target: lockContext.labels; property: "powerAuthorizationRequired"; value: i18n.powerAuthorizationRequired || "This action needs additional authorization and is unavailable while locked." }
    Binding { target: lockContext.labels; property: "powerDenied"; value: i18n.powerDenied || "The system did not allow this action." }
    Binding { target: lockContext.labels; property: "powerInhibited"; value: i18n.powerInhibited || "An application is preventing this action. Try again after it finishes." }
    Binding { target: lockContext.labels; property: "powerServiceUnavailable"; value: i18n.powerServiceUnavailable || "System power controls are unavailable. Try again later." }
    Binding { target: lockContext.labels; property: "powerFailed"; value: i18n.powerFailed || "The system could not complete this action." }
    Binding { target: lockContext.labels; property: "powerUncertain"; value: i18n.powerUncertain || "The system did not confirm the request. It may still happen." }
    Binding { target: lockContext.labels; property: "powerCancelled"; value: i18n.powerCancelled || "The system cancelled this action." }
    Binding { target: lockContext.labels; property: "powerAlreadyInProgress"; value: i18n.powerAlreadyInProgress || "A system action is already in progress." }

    // Theme consumers use hasVideo to mean a frame is on screen, including
    // a committed slideshow still. A pending extraction is not visible yet.
    Binding { target: lockContext.video; property: "position"; value: root.stillDetails?.captionAt ?? root.selectedBackground?.position ?? 0 }
    Binding { target: lockContext.video; property: "duration"; value: root.stillDetails?.duration ?? root.selectedBackground?.duration ?? 0 }
    Binding { target: lockContext.video; property: "hasVideo"; value: !!root.stillDetails || (root.selectedBackground?.hasVideo ?? false) }
    Binding { target: lockContext.video; property: "path"; value: root.stillDetails?.path ?? root.selectedBackground?.currentFilename ?? "" }
    Binding { target: lockContext.video; property: "accent"; value: root.stillDetails ? stillSlideshow.accentColor
            : root.selectedBackground ? root.selectedBackground.accentColor : "transparent" }

    function dismissRequested() {
        logger.d("Lock", "dismissRequested received")
        if (root.config.buildFlags.debugAllowDismiss) {
            root.attemptCancelled = true
            root.pamEndpoint.abort()
            logger.d("Lock", "dismiss: setting root.locked = false")
            root.requestUnlock("dev-dismiss")
        }
    }

    // Explicit external release uses the same WlSessionLock/teardown path as
    // PAM success. Cancel first: abort may synchronously complete the attempt.
    function release() {
        if (!root.locked)
            return
        root.attemptCancelled = true
        root.acceptedResponse = null
        root.unlockInProgress = false
        root.pamEndpoint.abort()
        root.requestUnlock("external-release")
    }

    function updateVideoInfo(path) {
        var info = sourceCache.lookup(path)
        lockContext.video.id = (info && info.id) ? info.id : ""
        lockContext.video.name = (info && info.name) ? info.name : ""
        lockContext.video.secondaryName = (info && info.secondaryName) ? info.secondaryName : ""
        lockContext.video.scene = (info && info.scene) ? info.scene : ""
        lockContext.video.timeOfDay = (info && info.timeOfDay) ? info.timeOfDay : ""
        lockContext.video.sourceName = (info && info.sourceName) ? info.sourceName : ""
        lockContext.poi.map = (info && info.poi) ? info.poi : ({})
        logger.d("LockContext", "video: id=" + lockContext.video.id
                 + " name=" + lockContext.video.name
                 + " source=" + lockContext.video.sourceName)
        updatePoi(root.videoDetailsPosition)
    }

    function updatePoi(position) {
        const frame = root.stillDetails
        if (frame && (lockContext.poi.text !== frame.caption || lockContext.poi.at !== frame.captionAt)) {
            lockContext.poi.text = frame.caption
            lockContext.poi.at = frame.captionAt
        } else if (!frame && ClipCaptions.updatePoi(lockContext.poi, position)) {
            logger.d("LockContext", "poi: text=\"" + lockContext.poi.text + "\" at=" + lockContext.poi.at
                     + " position=" + position.toFixed(1))
        }
    }

    LocalContent { id: episodeContent }
    QtObject {
        id: episodeTheme
        property bool chosen: false
        property string name: ""
    }
    readonly property string effectiveTheme: episodeTheme.name

    function chooseTheme(): void {
        if (!root.locked || episodeTheme.chosen)
            return
        if (root.config.data.randomTheme === true) {
            const stored = episodeContent.storedEpisodeTheme()
            const candidates = episodeContent.episodeThemeCandidates(Quickshell.shellDir, root.config.configDir)
            episodeTheme.name = ThemeSelection.chooseEpisodeTheme(candidates, stored,
                count => episodeContent.playbackStartIndex(count))
            if (episodeTheme.name !== stored)
                episodeContent.saveEpisodeTheme(episodeTheme.name)
        } else {
            episodeTheme.name = root.config.data.theme ?? ""
        }
        episodeTheme.chosen = true
    }

    // d40: the episode's whole-surface theme (or the built-in panel as
    // ThemeHost's fallback). Untrusted QML is never the surface component:
    // the host is owned by this Scope (QObject parent) and only its visual
    // parent moves, through attachTo(), into the selected trusted surface.
    // One theme/editor instance for the whole lock, so moving outputs keeps
    // the draft, selection, composition and PAM conversation.
    ThemeHost {
        id: themeHost
        parent: null
        anchors.fill: parent
        visible: parent !== null
        enabled: visible
        focus: visible && themeHost.editorActive
        context: lockContext
        configDir: root.config.configDir
        logger: root.logger
        effectiveTheme: root.effectiveTheme
        localFileUrl: path => episodeContent.localFileUrl(path)
        allowLoading: episodeTheme.chosen && sessionLock.secure && root.locked
        fallbackPinned: root.themeFallbackPinned
        onFallbackRequested: root.themeFallbackPinned = true
        onReady: root.publishThemeTopics()
    }

    onSelectedSurfaceChanged: attachPanel()
    onSelectedBackgroundChanged: attachPanel()

    // Scenery-only backdrop for themes that declare a `backdrop` property:
    // the selected surface's background, null when the video background is
    // inactive — themes must tolerate that.
    function attachPanel() {
        if (root.tearingDown)
            return
        var selected = root.panelPresented ? root.selectedSurface : null
        themeHost.attachTo(selected ? selected.attachment : null, selected ? root.selectedBackground : null)
        root.publishThemeTopics()
    }

    function reconcilePresentation() {
        if (root.tearingDown || root.panelPresented === root.panelWanted)
            return
        // Updates the clock and the input sink before the panel moves.
        root.panelPresented = root.panelWanted
        root.attachPanel()
        // The window is already active: focus the field in this same turn,
        // so no key can arrive between the draft's transfer and its focus.
        themeHost.focusInput()
    }

    // d40: the theme's topic preference is known once its content is loaded
    // (fallback panel: none). Start the inventory then — its snapshot is
    // frozen per lock and gates the background.
    function publishThemeTopics() {
        if (!sessionLock.secure || !themeHost.settled || root.themeTopicsSet)
            return
        root.themeTopicsSet = true
        sourceCache.topics = themeHost.preferredTopics
        sourceCache.begin()
        // The supervisor's episode snapshot and the local reader pin precede
        // this optional hint. It never waits for inventory or acquisition.
        var height = 0
        var screens = Quickshell.screens || []
        for (let i = 0; i < screens.length; i++)
            height = Math.max(height, screens[i].height)
        companion.ensureContent(Quickshell.shellDir, root.config.profile, height, sourceCache.topics)
    }

    Compositor {
        id: compositor
    }

    function usableSurfaces() {
        var result = []
        var screens = Quickshell.screens || []
        for (let i = 0; i < root.surfaceRecords.length; i++) {
            const record = root.surfaceRecords[i]
            if (!record.screen || !record.attachment)
                continue
            for (let j = 0; j < screens.length; j++) {
                if (screens[j] === record.screen) {
                    result.push(record)
                    break
                }
            }
        }
        return result
    }

    function registerSurface(surface, screen, attachment, background, observer) {
        if (root.tearingDown)
            return
        var records = root.surfaceRecords.filter(function (record) { return record.surface !== surface })
        records.push({ surface: surface, screen: screen, attachment: attachment, background: background, observer: observer })
        root.surfaceRecords = records
        root.tryResolvePanel()
        Qt.callLater(root.checkStillReadiness)
    }

    function unregisterSurface(surface) {
        if (root.tearingDown)
            return
        root.surfaceRecords = root.surfaceRecords.filter(function (record) { return record.surface !== surface })
        root.reconcilePanel(true)
        Qt.callLater(root.checkStillReadiness)
    }

    // The compositor's focused output when it is a usable surface, else the
    // first usable surface — never a screen without a lock surface. "" parks
    // the editor until a surface registers.
    function resolvePanelScreen() {
        var records = root.usableSurfaces()
        var focused = compositor.focusedOutputName
        for (let i = 0; i < records.length; i++) {
            if (records[i].screen.name === focused)
                return focused
        }
        if (focused && focused.length > 0 && records.length > 0)
            logger.w("aerial-lock", "focused output \"" + focused
                     + "\" has no usable lock surface; using " + records[0].screen.name)
        return records.length ? records[0].screen.name : ""
    }

    function reconcilePanel(immediate) {
        if (root.tearingDown)
            return
        var records = root.usableSurfaces()
        for (let i = 0; i < records.length; i++) {
            if (records[i].screen.name === root.panelScreenName)
                return // keep the selected usable surface pinned
        }
        var hadSelection = root.panelScreenName !== ""
        if (hadSelection || immediate || compositor.focusedOutputName !== "" || compositor.backendName === "none") {
            resolveGrace.stop()
            root.panelScreenName = root.resolvePanelScreen()
        } else if (compositor.backendReady) {
            // Give the compositor backend a moment to report focus.
            resolveGrace.restart()
        }
        root.attachPanel()
    }

    function tryResolvePanel() { root.reconcilePanel(false) }

    Connections {
        target: Quickshell
        function onScreensChanged() { root.reconcilePanel(true) }
    }

    Timer {
        id: resolveGrace
        interval: 50
        repeat: false
        onTriggered: {
            root.panelScreenName = root.resolvePanelScreen()
            root.attachPanel()
        }
    }

    Component.onCompleted: {
        logger.d("Lock", "Component.onCompleted")
        if (root.locked)
            logger.i("lock-state", "lock idle -> requested reason=startup")
        if (sessionLock.secure)
            root.chooseTheme()
        root.tryResolvePanel()
        root.enterPrompting("", "initial-prompt")
        root.refreshStillImages()
        companion.observePower()
    }

    Connections {
        target: compositor
        function onBackendReadyChanged() {
            root.tryResolvePanel()
        }
        function onFocusedOutputNameChanged() {
            root.tryResolvePanel()
        }
    }

    component SlideshowImage: Image {
        required property StillSlideshow slideshow
        required property int slot
        readonly property var frame: slideshow.frameInSlot(slot)
        readonly property bool front: slideshow.currentFrame?.slot === slot
        anchors.fill: parent
        source: frame?.url ?? ""
        asynchronous: true
        cache: false
        fillMode: Image.PreserveAspectCrop
        z: front ? 1 : 0
        opacity: front ? slideshow.blend : slideshow.previousFrame?.slot === slot ? 1 : 0
    }

    WlSessionLock {
        id: sessionLock
        locked: root.sessionLockOverride === null && root.locked

        WlSessionLockSurface {
            id: lockSurface
            readonly property color configuredColor: root.config.data.backgroundColor
            color: Qt.rgba(configuredColor.r, configuredColor.g, configuredColor.b, 1)
            readonly property string pictureKind: root.pictureKindForScreen(screen)
            onPictureKindChanged: reportPictureKind(screen)

            property bool complete: false
            function register() {
                if (complete)
                    root.registerSurface(lockSurface, lockSurface.screen, lockKeys, bgLoader.background, outputPower)
            }
            function reportPictureKind(targetScreen: var): void {
                if (complete && targetScreen)
                    root.logger.i("background", "step=" + pictureKind + " output=" + targetScreen.name)
            }
            Component.onCompleted: { complete = true; register(); reportPictureKind(screen) }
            onScreenChanged: { register(); reportPictureKind(screen) }
            Component.onDestruction: root.unregisterSurface(lockSurface)

            // Only these native windows are eligible for pre-focus key
            // retention. Settings, themes' auxiliary windows and popups are not.
            readonly property var inputWindow: surfaceInput.surfaceWindow
            Binding {
                target: lockSurface.inputWindow
                property: "objectName"
                value: "aerial-lock-surface"
                when: lockSurface.inputWindow !== null
            }

            // Scene order: solid window, still/cover, presented video, theme, details.
            // The cover stays above the initializing player without hiding
            // its render item. It also exists when the Loader is inactive.
            Rectangle {
                anchors.fill: parent
                z: -1
                color: lockSurface.color
                Image {
                    anchors.fill: parent
                    clip: true
                    source: root.stillSourceForScreen(lockSurface.screen)
                    asynchronous: true
                    fillMode: Image.PreserveAspectCrop
                    sourceSize: Qt.size(4096, 4096)
                }
            }

            readonly property int stillStatus: {
                const pending = stillSlideshow.candidateFrame
                if (!pending)
                    return Image.Null
                const slot = pending.slot === 0 ? stillA : stillB
                return slot.frame?.token === pending.token ? slot.status : Image.Loading
            }
            onStillStatusChanged: Qt.callLater(root.checkStillReadiness)
            Item {
                anchors.fill: parent
                clip: true
                z: -0.5
                SlideshowImage { id: stillA; slideshow: stillSlideshow; slot: 0 }
                SlideshowImage { id: stillB; slideshow: stillSlideshow; slot: 1 }
            }

            OutputPower {
                id: outputPower
                window: lockSurface.inputWindow
                onWindowChanged: bgLoader.reportPowerSource(lockSurface.screen)
                onUserInput: monitorSleep.inputObserved()
            }

            // Never eager: active stays false when
            // no source is configured, so libmpv is not started for
            // nothing. This is resource isolation, not plugin-optionality:
            // qt6-mpvqml is required.
            Loader {
                id: bgLoader
                anchors.fill: parent
                z: background && background.presented ? 0 : -2
                readonly property string demand: PlaybackDemand.playbackDemand({released: !root.locked,
                    terminalFailure: false, power: outputPower.power, videoState: root.videoState})
                readonly property bool waitingForStill: !!root.stillPath && stillImages.pending
                property bool admitted: false
                active: bgLoader.admitted
                source: "LockBackground.qml"
                readonly property LockBackground background: item as LockBackground
                property string reportedTrack: ""
                property bool powerSourceLogged: false

                function reconcileAdmission(): void {
                    // The admission decision cannot depend on Loader.item:
                    // changing active creates or destroys that item inline.
                    admitted = PlaybackDemand.playerActive(demand, admitted, waitingForStill)
                }
                onDemandChanged: reconcileAdmission()
                onWaitingForStillChanged: reconcileAdmission()
                Component.onCompleted: reconcileAdmission()

                function reportPowerSource(screen: var): void {
                    if (powerSourceLogged || !background || !outputPower.window || !screen)
                        return
                    powerSourceLogged = true
                    root.logger.i("playback", "output=" + screen.name + " power-source=" + outputPower.source)
                }

                Connections {
                    target: bgLoader.background
                    function onPositionChanged() { bgLoader.reportDecodedTrack(lockSurface.screen) }
                }

                function reportDecodedTrack(screen) {
                    const video = bgLoader.background
                    if (!root.logger.verbose || !video || !screen || !video.hasVideo || video.position <= 0
                            || !video.currentFilename || video.currentFilename === bgLoader.reportedTrack)
                        return
                    bgLoader.reportedTrack = video.currentFilename
                    root.logger.d("LockBackground", "decoded " + JSON.stringify({output: screen.name, path: video.currentFilename}))
                }

                onLoaded: {
                    const player = background
                    player.playbackDemand = Qt.binding(function () {
                        return PlaybackDemand.playbackDemand({released: !root.locked || player.stopped,
                            terminalFailure: player.mediaFailed, power: outputPower.power, videoState: root.videoState})
                    })
                    bgLoader.reportPowerSource(lockSurface.screen)
                    // LockBackground.applySource() runs on the items change;
                    // the list is final by the time the Loader activates.
                    const resume = root.videoResume
                    background.initialStill = resume.clip ? resume
                        : lockSurface.pictureKind === "still" ? root.stillClip : ({})
                    background.items = Qt.binding(function () { return root.rotateForVideoResume(root.bgItems, resume.clip ?? "") })
                    background.playbackFailed.connect(function (path) {
                        sourceCache.playbackFailed(path)
                    })
                    background.loadFailed.connect(function (message) {
                        root.logger.w("aerial-lock", "video background failed: " + message)
                    })
                    background.decoderObserved.connect(function (codec, decoder, option) {
                        // The guarded runner pins the locker's scene graph to OpenGL.
                        episodeContent.reportDecoder(sourceCache.stateBase, codec, decoder, option, "opengl")
                    })
                    background.frameObserved.connect(root.reportPlayedClip)
                    // Only the consumed (selected) background samples accents.
                    background.frameDirectory = root.frameDirectory
                    background.samplingActive = Qt.binding(function () {
                        return bgLoader.background !== null && root.selectedBackground === bgLoader.background
                    })
                    lockSurface.register()
                }
                onStatusChanged: {
                    if (status === Loader.Error)
                        root.logger.w("aerial-lock", "video background unavailable — using fallback background")
                    lockSurface.register()
                }
            }

            LockEscapeHandler {
                id: lockKeys
                anchors.fill: parent
                input: lockContext.auth.input
                confirming: lockContext.power.confirmationRequired
                composing: lockContext.auth.input.compositionActive
                busy: lockContext.auth.inProgress || lockContext.power.busy
                available: lockContext.displaySleepAllowed && Window.active
                focusOwner: Window.window ? Window.window.activeFocusItem : null
                onDisplaySleepRequested: lockContext.displaySleepRequested()

                // A window can receive its first key before Qt's activation-time
                // focus resolution. Keep this editor directly in the window's
                // focus scope, with no Loader or extra FocusScope in between.
                AuthInputSink {
                    id: surfaceInput
                    panelAttached: root.panelPresented && themeHost.settled && root.selectedSurface !== null
                                   && root.selectedSurface.surface === lockSurface
                    input: lockContext.auth.input
                    inputBusy: lockContext.auth.inProgress || lockContext.power.interactionActive
                    powerConfirmation: lockContext.power.confirmationRequired
                    displaySleepAllowed: lockContext.displaySleepAllowed
                    responseVisible: lockContext.auth.responseVisible
                    maxResponseSize: lockContext.auth.maxResponseSize
                    onSubmitRequested: lockContext.auth.submit()
                    onDisplaySleepRequested: lockContext.displaySleepRequested()
                }
            }

            DetailsLayer {
                anchors.fill: parent
                z: 1
                context: lockContext
                showingVideoOrStill: bgLoader.background?.presented || !!stillSlideshow.currentFrame || lockSurface.pictureKind === "still"
                theme: root.panelPresented && root.selectedSurface?.surface === lockSurface ? themeHost.detailsTheme : null
            }

            // Stop playback before shell.qml tears the lock tree down on
            // unlock (mpv render context out of the destruction path).
            Connections {
                target: root
                function onLockedChanged() {
                    if (!root.locked && bgLoader.background)
                        bgLoader.background.shutdown()
                }
            }
        }
    }

    // Every auth state is entered through these two, so a state set before
    // a (possibly synchronous) PAM call can never overwrite the state that
    // call's own message/completion produced.
    function enterPrompting(message, reason) {
        root.unlockInProgress = false       // waiting on USER, not PAM
        root.setAuthState(root.authPrompting, reason || "pam-prompt")
        root.setAuthStatus(message && message.length > 0 ? message : (i18n.prompt || "Enter password"))
    }

    function enterAuthenticating() {
        root.unlockInProgress = true
        root.setAuthState(root.authAuthenticating, "submit")
        root.setAuthStatus(i18n.authenticating || "Authenticating...")
        watchdog.restart() // a new PAM call, even if one was already in flight
    }

    AuthContext {
        id: pam
        config: root.config.pamService
        configDirectory: "/etc/pam.d"
        user: Quickshell.env("USER") || Quickshell.env("LOGNAME") || ""
    }

    Connections {
        target: root.pamEndpoint

        // Conversation is keyed on pamMessage, emitted per message; the
        // change-gated responseRequiredChanged fires only once per
        // conversation on quickshell 0.3.1, so it never sees prompt 2+.
        function onPamMessage() {
            var endpoint = root.pamEndpoint
            logger.d("Lock", "PAM message: " + endpoint.message + " (error=" + endpoint.messageIsError + ")")
            if (endpoint.responseRequired) {
                // PAM is asking for input.
                if (root.acceptedResponse !== null && !(root.ignoreLeadingSpaces && endpoint.responseVisible)) {
                    // Phase 1: the just-submitted response answers this
                    // prompt. Clear before respond so the property holds a
                    // value only across the async gap; the state is set
                    // before respond, which may answer synchronously.
                    const response = root.acceptedResponse.text
                    root.acceptedResponse = null
                    root.enterAuthenticating()
                    endpoint.respond(response)
                } else {
                    // Let the user answer explicitly. If an echo-on prompt
                    // preceded the password prompt, keep the password queued.
                    root.enterPrompting(endpoint.message)
                }
            } else if (endpoint.message && endpoint.message.length > 0) {
                // Informational (fingerprint "touch the sensor", etc.) —
                // PAM is still working; field stays disabled. Traffic during
                // an in-flight call restarts the inactivity watchdog.
                root.setAuthStatus(endpoint.message)
                if (root.unlockInProgress)
                    watchdog.restart()
            }
        }

        function onCompleted(result) {
            watchdog.stop()
            if (root.attemptCancelled) {
                logger.d("Lock", "AuthContext.onCompleted ignored: attempt cancelled")
                return
            }
            logger.d("Lock", "AuthContext.onCompleted: result=" + result +
                " (Success=" + AuthContext.Success + ")")
            root.unlockInProgress = false
            root.acceptedResponse = null
            if (result === AuthContext.Success) {
                root.setAuthState(root.authSuccess, "pam-success")
                root.setAuthStatus(i18n.unlocked || "Unlocked")
                logger.d("Lock", "PAM Success: setting root.locked = false")
                root.requestUnlock("pam-success")
            } else if (result === AuthContext.MaxTries) {
                root.setAuthState(root.authMaxTries, "pam-max-tries")
                root.setAuthStatus(i18n.maxTries || "Too many attempts")
            } else {
                root.setAuthState(root.authFailed, "pam-failed")
                root.setAuthStatus(i18n.authFailed || "Authentication failed")
            }
        }

        function onError(error) {
            watchdog.stop()
            if (root.attemptCancelled) {
                logger.d("Lock", "AuthContext.onError ignored: attempt cancelled")
                return
            }
            root.unlockInProgress = false
            root.acceptedResponse = null
            root.setAuthState(root.authError, "pam-error")
            root.setAuthStatus(i18n.authError || "Authentication error")
        }
    }

    // Watchdog: a PAM transaction can hang without ever asking anything
    // (slow module, hardware-key touch nobody makes, offline pam_sss). This
    // is an inactivity timer, not a wall-clock deadline — any PAM traffic
    // restarts it, so chatty stacks run as long as they need. It runs only
    // while a PAM call is in flight (unlockInProgress); a prompt waiting for
    // the user is never timed out. On fire the abort returns to a fresh
    // prompt; it never unlocks.
    Timer {
        id: watchdog
        interval: config.data.pamWatchdogTimeoutMs
        repeat: false
        running: false
        onTriggered: {
            logger.d("Lock", "PAM watchdog: no PAM traffic for " + interval + "ms — aborting stuck transaction")
            root.attemptCancelled = true
            root.pamEndpoint.abort()
            root.unlockInProgress = false
            root.acceptedResponse = null
            root.setAuthState(root.authError, "timed-out")
            root.setAuthStatus(i18n.timedOut || "Authentication timed out — try again")
        }
    }

    Component.onDestruction: {
        // Surfaces unregister while the tree is torn down; never migrate then.
        root.tearingDown = true
        root.attemptCancelled = true
        root.pamEndpoint.abort()
    }

    Connections {
        target: root.lockEndpoint
        function onSecureStateChanged() {
            logger.d("Lock", "sessionLock.secure changed: secure=" + root.lockEndpoint.secure)
            // Coverage confirmation starts optional theme work; window
            // activation remains the separate keyboard-focus backstop.
            if (root.lockEndpoint.secure) {
                logger.i("lock-state", "lock requested -> engaged reason=compositor-confirmed")
                root.chooseTheme()
                root.publishThemeTopics()
                Qt.callLater(themeHost.focusInput)
            }
            Qt.callLater(root.observeRelease)
            root.observeRelease()
        }
        function onLockStateChanged() {
            logger.d("Lock", "sessionLock.locked changed: locked=" + root.lockEndpoint.locked +
                " secure=" + root.lockEndpoint.secure +
                " ourIntent=" + root.locked +
                " unlockHandled=" + root.unlockHandled)

            Qt.callLater(root.observeRelease)
            root.observeRelease()
        }
    }

    function normalizePasswordDraft(draft: string): string {
        // Only the initial password draft is filtered, not answers to PAM's
        // interactive prompts. Match literal Space, not other whitespace.
        return root.ignoreLeadingSpaces && !root.pamEndpoint.active ? draft.replace(/^ +/, "") : draft
    }

    function tryUnlock(writer, generation) {
        if (lockContext.power.interactionActive)
            return
        logger.d("Lock", "tryUnlock: unlockInProgress=" + unlockInProgress +
            " pam.responseRequired=" + root.pamEndpoint.responseRequired)
        if (unlockInProgress) {
            return
        }

        // Check after the editor's authority-checked flush, before consumption
        // changes response-scoped input state or status.
        const answeringPrompt = root.pamEndpoint.responseRequired
        if (!answeringPrompt && root.normalizePasswordDraft(lockContext.auth.input.text).length === 0)
            return

        // Snapshot and consume the shared draft exactly once; the consume
        // invalidates stale view publications (all mirrors clear).
        var submission = lockContext.auth.input.consumeSubmission(writer, generation)
        if (submission === null)
            return
        var draft = answeringPrompt ? submission.text : root.normalizePasswordDraft(submission.text)

        if (answeringPrompt) {
            logger.d("Lock", "tryUnlock: calling pam.respond")
            root.enterAuthenticating()
            root.pamEndpoint.respond(draft) // an empty answer to an active prompt is valid
        } else {
            logger.d("Lock", "tryUnlock: calling pam.start")
            root.attemptCancelled = false
            // Reserve the response before the (possibly synchronous) first
            // password prompt so it never becomes feedback on this attempt.
            root.acceptedResponse = ({ "text": draft })
            root.enterAuthenticating()
            if (!root.pamEndpoint.start()) {
                watchdog.stop()
                root.acceptedResponse = null
                root.unlockInProgress = false
                root.setAuthState(root.authError, "pam-start-failed")
                root.setAuthStatus(i18n.authError || "Authentication error")
                logger.w("aerial-lock", "pam.start() failed for service " + root.pamEndpoint.config)
            }
        }
    }
}
