import QtQuick
import Quickshell
import AerialLock.Native
import "../Modules/Lock" as LockModule
import "../Services" as Services

ShellRoot {
    id: fixture
    settings.watchFiles: false
    property bool failed: false
    property int assertions: 0
    property int writer: -1
    property int phase: 0
    readonly property LockModule.Lock lock: lockLoader.item as LockModule.Lock
    function check(condition, name) {
        assertions++
        if (!condition) {
            failed = true
            console.error("LOCK_LIFECYCLE_ASSERTION_FAILED " + name)
        }
    }
    function draft(text) {
        var input = fixture.lock.context.auth.input
        if (writer < 0) {
            writer = input.registerWriter()
            check(input.claimWriter(writer), "fixture writer claim")
        }
        check(input.applyEdit(writer, input.revision, text, text.length, text.length), "fixture coherent synthetic draft")
    }
    function checkLeadingSpaces() {
        const input = lock.context.auth.input
        const initialStarts = endpoint.starts
        const initialResponses = endpoint.responses
        fixtureConfig.data = Object.assign({}, fixtureConfig.data, { ignoreLeadingSpaces: true })
        draft("   ")
        lock.context.auth.submit()
        check(input.text === "" && endpoint.starts === initialStarts, "spaces-only draft is an empty submission")

        endpoint.startMode = "visible-first"
        endpoint.respondMode = "complete"
        draft("  synthetic password ")
        check(input.text === "synthetic password ", "only the leading password spaces are discarded")
        lock.context.auth.submit()
        check(endpoint.responses === initialResponses && lock.context.auth.responseVisible, "echo-on first prompt gets no queued password")
        endpoint.respondMode = "prompt"
        draft("  synthetic name")
        check(input.text === "  synthetic name", "visible prompt draft retains leading spaces")
        // Reply to the username; its following hidden prompt gets the password.
        endpoint.nextPromptIsPassword = true
        lock.context.auth.submit()
        check(endpoint.visibleAnswer === "  synthetic name", "visible prompt answer reaches PAM verbatim")
        check(endpoint.responses === initialResponses + 2 && endpoint.lastResponse === "synthetic password ", "first hidden prompt gets the normalized password")
        endpoint.respondMode = "complete"
        draft("  synthetic OTP")
        lock.context.auth.submit()
        check(endpoint.lastResponse === "  synthetic OTP", "later hidden prompt answer reaches PAM verbatim")

        fixtureConfig.data = Object.assign({}, fixtureConfig.data, { ignoreLeadingSpaces: false })
        endpoint.startMode = "inline"
        draft("  synthetic password")
        lock.context.auth.submit()
        check(endpoint.lastResponse === "  synthetic password", "off preserves the leading password spaces")
    }
    function checkPasswordRejection() {
        check(!lock.context.auth.passwordRejected, "errors, start failures and timeouts never reject a password")
        for (const state of [lock.authIdle, lock.authPrompting, lock.authAuthenticating, lock.authError, lock.authSuccess])
            check(!lock.rejectsPassword(state), "non-rejection state " + state)
        check(lock.rejectsPassword(lock.authFailed) && lock.rejectsPassword(lock.authMaxTries), "only rejection states qualify")
        endpoint.completed(AuthContext.Failed)
        check(lock.context.auth.passwordRejected, "Failed sets the projected rejection flag")
        endpoint.prompt()
        check(lock.context.auth.passwordRejected, "rejection survives the next prompt")

        const fresh = controllerComponent.createObject(fixture) as LockModule.Lock
        check(fresh !== null, "fresh lock controller created")
        check(!fresh.context.auth.passwordRejected, "new lock starts with no rejection")
        endpoint.completed(AuthContext.MaxTries)
        check(fresh.context.auth.passwordRejected, "MaxTries sets the projected rejection flag")
        endpoint.prompt()
        check(fresh.context.auth.passwordRejected, "MaxTries survives the next prompt")
        fresh.destroy()
    }
    Services.ConfigStore { id: fixtureConfig }
    QtObject {
        id: endpoint
        property bool active: false
        property string message: ""
        property bool messageIsError: false
        property bool responseRequired: false
        property bool responseVisible: false
        property string user: "synthetic-fixture"
        property string config: "synthetic"
        property string startMode: "inline"
        property string respondMode: "prompt"
        property int starts: 0
        property int responses: 0
        property string lastResponse: ""
        property bool nextPromptIsPassword: false
        property string visibleAnswer: ""
        signal pamMessage()
        signal completed(int result)
        signal error(int error)
        function prompt() {
            responseVisible = false
            message = "Password:"
            responseRequired = true
            pamMessage()
        }
        function challenge() {
            message = ""
            responseRequired = true
            pamMessage()
        }
        function start() {
            starts++
            if (startMode === "reject") return false
            active = true
            if (startMode === "inline") prompt()
            else if (startMode === "visible-first") {
                message = "Username:"
                responseRequired = true
                responseVisible = true
                pamMessage()
            }
            else if (startMode === "error") error(1)
            else if (startMode === "complete") { active = false; completed(AuthContext.Success) }
            else if (startMode === "silent") {} // in flight, no PAM traffic at all
            else Qt.callLater(endpoint.prompt)
            return true
        }
        function abort() { active = false; responseRequired = false }
        function respond(answer) {
            responses++
            lastResponse = answer
            if (nextPromptIsPassword) {
                nextPromptIsPassword = false
                visibleAnswer = answer
                prompt()
            } else if (respondMode === "prompt") challenge()
            else if (respondMode === "async-prompt") Qt.callLater(endpoint.challenge)
            else if (respondMode === "error") { active = false; responseRequired = false; error(1) }
            else {
                active = false
                responseRequired = false
                completed(AuthContext.Success)
            }
        }
    }
    Loader {
        id: lockLoader
        active: fixtureConfig.ready
        sourceComponent: controllerComponent
        onLoaded: sequence.start()
    }
    Component {
        id: controllerComponent
        LockModule.Lock {
            config: fixtureConfig
            logger: Services.Logger
            locked: false // exercise the real controller without locking this startup fixture
            pamEndpoint: endpoint
        }
    }
    Loader {
        id: captionLoader
        active: fixture.lock !== null
        sourceComponent: LockModule.AuthStatusCaption {
            width: 420
            context: fixture.lock.context
            fieldFontPixelSize: 16
            idleText: ""
        }
    }
    Timer {
        id: sequence
        interval: 20
        onTriggered: {
            var lock = fixture.lock
            if (phase === 0) {
                check(Quickshell.env("AERIAL_LOCK_CONNECTION_GUARD_PID") === String(Quickshell.processId), "guard PID matches")
                const input = lock.context.auth.input
                const cap = lock.context.auth.maxResponseSize - 1
                check(cap >= 0, "fixture has a known build-time PAM limit")
                if (typeof input.responseLimitRejected === "function") {
                    const prompt = lock.statusMessage
                    input.responseLimitRejected()
                    check(lock.context.auth.status === "Password too long (maximum " + cap + " UTF-8 bytes)", "byte limit message reaches theme status")
                    const originalI18n = fixtureConfig.i18n
                    check(originalI18n.passwordTooLongBytes === "Password too long (maximum %1 UTF-8 bytes)", "shipped byte hint translation loaded")
                    fixtureConfig.i18n = ({ passwordTooLongBytes: "Synthetic limit: %1 UTF-8 bytes" })
                    check(lock.context.auth.status === "Synthetic limit: " + cap + " UTF-8 bytes", "translated hint substitutes actual cap")
                    fixtureConfig.i18n = ({ passwordTooLong: "Synthetic character limit: %1" })
                    check(lock.context.auth.status === "Password too long (maximum " + cap + " UTF-8 bytes)", "legacy character translation cannot label a byte count")
                    fixtureConfig.i18n = originalI18n
                    draft("synthetic")
                    check(lock.context.auth.status === prompt, "changed draft clears limit hint")
                    input.responseLimitRejected()
                    endpoint.message = "Real PAM prompt"
                    endpoint.responseRequired = true
                    endpoint.pamMessage()
                    check(lock.context.auth.status === endpoint.message, "PAM prompt replaces limit hint")
                    draft("next")
                    check(lock.context.auth.status === endpoint.message, "edit cannot erase replacement PAM prompt")
                    input.responseLimitRejected()
                    endpoint.error(1)
                    check(lock.context.auth.status === lock.context.labels.authError, "PAM error replaces limit hint")
                    draft("changed")
                    check(lock.context.auth.status === lock.context.labels.authError, "edit cannot erase replacement PAM error")
                    const knownLimit = fixtureConfig.pamLimits.maxResponseSize
                    fixtureConfig.pamLimits.maxResponseSize = 0
                    input.responseLimitRejected()
                    check(lock.context.auth.status === lock.context.labels.authError, "unknown limit never shows hint")
                    fixtureConfig.pamLimits.maxResponseSize = knownLimit
                    input.consume()
                    input.unregisterWriter(writer)
                    writer = -1
                    endpoint.abort()
                    lock.enterPrompting("")
                } else {
                    check(false, "editor rejection callback exists")
                }
                draft("")
                const caption = captionLoader.item as Text
                const idleStatus = lock.context.auth.status
                const revision = lock.context.auth.input.revision
                lock.context.auth.submit()
                check(caption.text === "" && caption.opacity === 0, "synthetic idle prompt is hidden")
                check(endpoint.starts === 0 && endpoint.responses === 0, "empty initial does not start PAM")
                check(lock.authState === lock.authPrompting && !lock.unlockInProgress, "empty initial leaves auth state unchanged")
                check(lock.context.auth.status === idleStatus && lock.context.auth.input.revision === revision,
                      "empty initial leaves status and draft revision unchanged")
                draft("synthetic-prefix")
                lock.context.auth.submit()
                check(endpoint.responses === 1 && endpoint.lastResponse === "synthetic-prefix", "queued answer existed before synchronous first prompt")
                check(lock.acceptedResponse === null, "queued answer removed before respond")
                check(lock.authState === lock.authPrompting && !lock.unlockInProgress, "synchronous next prompt not overwritten in queued respond")
                check(lock.statusMessage === lock.context.labels.prompt, "empty second PAM message uses translated fallback")
                check(caption.text === lock.context.labels.prompt && caption.opacity > 0,
                      "empty second PAM prompt is visible")
                check(lock.context.auth.input.text === "", "accepted draft consumed exactly once")
                lock.context.auth.submit() // active empty answer is meaningful
                check(endpoint.responses === 2 && endpoint.lastResponse === "", "active empty answer sent unchanged")
                check(lock.authState === lock.authPrompting && !lock.unlockInProgress, "direct respond prompt not overwritten")
                endpoint.respondMode = "complete"
                draft("synthetic-completion")
                lock.context.auth.submit()
                check(lock.authState === lock.authSuccess && !lock.unlockInProgress, "synchronous direct completion not overwritten")
                check(caption.text === lock.context.labels.unlocked, "completion replaces the active prompt")
                check(lock.context.auth.input.text === "", "completed consumed draft cannot reappear")
                endpoint.abort()
                endpoint.startMode = "inline"
                draft("synthetic-queued-completion")
                lock.context.auth.submit()
                check(lock.authState === lock.authSuccess && !lock.unlockInProgress, "synchronous queued-respond completion not overwritten")
                check(lock.acceptedResponse === null && lock.context.auth.input.text === "", "queued completion consumes only accepted draft")
                endpoint.startMode = "async"
                endpoint.respondMode = "prompt"
                draft("synthetic-async-start")
                lock.context.auth.submit()
                check(lock.authState === lock.authAuthenticating && lock.unlockInProgress, "async start awaits explicit prompt")
                phase = 1
                sequence.restart()
            } else if (phase === 1) {
                check(lock.authState === lock.authPrompting && !lock.unlockInProgress, "asynchronous explicit request visibly prompting")
                endpoint.abort()
                endpoint.startMode = "reject"
                draft("synthetic-rejected-start")
                lock.context.auth.submit()
                check(lock.authState === lock.authError && !lock.unlockInProgress && lock.acceptedResponse === null, "failed start cleanup settles once")
                check(lock.context.auth.input.text === "", "rejected accepted draft does not resurrect")
                endpoint.startMode = "error"
                draft("synthetic-start-error")
                lock.context.auth.submit()
                check(lock.authState === lock.authError && !lock.unlockInProgress && lock.acceptedResponse === null, "inline start error not overwritten")
                endpoint.abort()
                endpoint.startMode = "complete"
                draft("synthetic-start-complete")
                lock.context.auth.submit()
                check(lock.authState === lock.authSuccess && !lock.unlockInProgress, "inline start completion not overwritten")
                endpoint.abort()
                endpoint.startMode = "inline"
                endpoint.respondMode = "prompt"
                draft("synthetic-then-direct-error")
                lock.context.auth.submit()
                endpoint.respondMode = "error"
                draft("synthetic-direct-error")
                lock.context.auth.submit()
                check(lock.authState === lock.authError && !lock.unlockInProgress && lock.acceptedResponse === null, "inline direct respond error not overwritten")
                check(lock.context.auth.input.text === "", "direct error accepted draft remains consumed")
                endpoint.abort()
                draft("synthetic-queued-error")
                lock.context.auth.submit()
                check(lock.authState === lock.authError && !lock.unlockInProgress && lock.acceptedResponse === null, "inline queued respond error not overwritten")
                endpoint.abort()
                endpoint.respondMode = "prompt"
                draft("synthetic-then-async")
                lock.context.auth.submit()
                endpoint.respondMode = "async-prompt"
                draft("synthetic-async-direct")
                lock.context.auth.submit()
                check(lock.authState === lock.authAuthenticating && lock.unlockInProgress, "async direct respond awaits explicit prompt")
                phase = 2
                sequence.restart()
            } else if (phase === 2) {
                check(lock.authState === lock.authPrompting && !lock.unlockInProgress, "async direct respond request visibly prompting")
                endpoint.abort()
                draft("synthetic-async-queued")
                lock.context.auth.submit()
                check(lock.authState === lock.authAuthenticating && lock.unlockInProgress && lock.acceptedResponse === null, "async queued respond awaits explicit prompt without duplicate answer")
                phase = 3
                sequence.restart()
            } else if (phase === 3) {
                check(lock.authState === lock.authPrompting && !lock.unlockInProgress, "async queued respond request visibly prompting")
                check(lock.context.auth.input.text === "", "async queued accepted draft does not resurrect")
                // PAM now waits for the user. Outlast the inactivity watchdog.
                check(fixtureConfig.data.pamWatchdogTimeoutMs > 0 && fixtureConfig.data.pamWatchdogTimeoutMs <= 2000,
                      "fixture config uses a short PAM watchdog")
                phase = 4
                watchdogWait.restart()
            }
        }
    }
    Timer {
        id: watchdogWait
        interval: fixtureConfig.data.pamWatchdogTimeoutMs + 500
        onTriggered: {
            var lock = fixture.lock
            if (phase === 4) {
                check(lock.authState === lock.authPrompting && !lock.unlockInProgress
                      && lock.statusMessage !== lock.context.labels.timedOut,
                      "waiting for the user is never timed out")
                check(endpoint.active && !lock.attemptCancelled, "prompt awaiting the user is not aborted")
                endpoint.abort()
                endpoint.startMode = "silent"
                draft("synthetic-timeout")
                lock.context.auth.submit()
                check(lock.authState === lock.authAuthenticating && lock.unlockInProgress, "silent PAM call in flight")
                phase = 5
                watchdogWait.restart()
            } else {
                check(lock.authState === lock.authError && !lock.unlockInProgress
                      && lock.statusMessage === lock.context.labels.timedOut,
                      "in-flight PAM call without traffic times out")
                check(!endpoint.active && lock.attemptCancelled, "timed-out PAM call aborted")
                checkLeadingSpaces()
                checkPasswordRejection()
                console.log("LOCK_LIFECYCLE_OUTCOME assertions=" + assertions + " failed=" + failed)
                Qt.exit(failed ? 1 : 0)
            }
        }
    }
    Timer { interval: 20000; running: true; onTriggered: { console.error("LOCK_LIFECYCLE_NOT_EXERCISED"); Qt.exit(1) } }
}
