import QtQuick
import Quickshell
import "Modules/Lock" as LockModule
import "Services" as Services

ShellRoot {
    id: root
    property int exitCode: 0
    property bool reportExitPending: false
    property bool exitFromBackstop: false
    // Construct-time test injection only, never sourced from configuration.
    property var sessionLockOverride: null

    function guardReady() {
        return Quickshell.env("AERIAL_LOCK_CONNECTION_GUARD_PID") === String(Quickshell.processId)
    }
    function inputReady() {
        return Quickshell.env("AERIAL_LOCK_SURFACE_INPUT_PID") === String(Quickshell.processId)
    }
    function startupFailure() {
        root.exitCode = 72
        deferredQuit.start()
    }
    function exitAfterReport(fromBackstop) {
        if (fromBackstop) {
            deferredQuit.stop()
            root.exitFromBackstop = true
        }
        if (engagementReport.settled) {
            root.finishExit()
        } else {
            root.reportExitPending = true
            reportQuitLimit.start()
        }
    }
    function finishExit() {
        root.reportExitPending = false
        reportQuitLimit.stop()
        if (root.exitFromBackstop) {
            Services.Logger.w("lock-state", "locker running -> exiting reason="
                              + (root.exitCode === 0 ? "release-confirmed-backstop" : "release-unconfirmed")
                              + " exit-code=" + root.exitCode)
        } else {
            // Retire the producer only after the native notification returns.
            lockLoader.active = false
            Services.Logger.i("lock-state", "locker running -> exiting reason=exit-code-" + root.exitCode)
        }
        Qt.exit(root.exitCode)
    }
    Component.onCompleted: {
        if (!root.guardReady() || !root.inputReady()) {
            root.startupFailure()
        }
    }

    // d40: never reload away an entered response. Quickshell's default
    // engine reload watches every QML dependency; a theme/config edit
    // mid-lock would tear down the surface and discard partial input.
    // Themes load once per lock (ThemeHost); explicit reload is not a
    // supported in-lock operation. (QuickshellSettings.watchFiles —
    // src/core/qmlglobal.hpp, default true.)
    settings.watchFiles: false

    Binding {
        target: Services.Logger
        property: "verbose"
        value: cfg.buildFlags.verbose
               || Quickshell.env("AERIAL_LOCK_VERBOSE") === "1"
    }

    Services.ConfigStore {
        id: cfg

        onReadyChanged: {
            Services.Logger.d("shell", "cfg.onReadyChanged: ready=" + ready)
            if (ready) {
                root.maybeLock()
            }
        }

        onFailedChanged: {
            Services.Logger.d("shell", "cfg.onFailedChanged: failed=" + failed
                              + " msg=" + errorMessage)
            if (failed) {
                Services.Logger.w("aerial-lock", errorMessage)
                root.startupFailure()
            }
        }
    }

    Services.PamProbe {
        id: pamProbe
        service: cfg.pamService
        configDirectory: cfg.pamConfigDirectory

        onCheckedChanged: {
            if (checked) {
                root.maybeLock()
            }
        }
    }

    // Deferred quit, two call sites. Startup: Qt.quit() emitted during the
    // startup cascade is a no-op ("no receivers connected") — the engine
    // wires it only once load completes. Unlock (d27): the teardown
    // contract exits here, on the unlock event.
    //
    // interval 0 cannot outrun the Wayland flush of unlock_and_destroy:
    // qtwayland connects the event dispatcher's aboutToBlock/awake signals
    // to QWaylandDisplay::flushRequests() → wl_display_flush (qtbase 6.11.2,
    // src/plugins/platforms/wayland/qwaylandintegration.cpp:217-218), and
    // both stock dispatchers emit at least one of the two between any event
    // dispatch and the next (qeventdispatcher_glib.cpp:389,409;
    // qeventdispatcher_unix.cpp:438,452) — so the marshal is on the wire
    // before this timer's Qt.quit() runs. Corroborated by the d27
    // WAYLAND_DEBUG=1 stress loop (20/20 traces: unlock_and_destroy
    // written before disconnect).
    Timer {
        id: deferredQuit
        interval: 0
        repeat: false
        onTriggered: root.exitAfterReport(false)
    }
    Timer {
        id: reportQuitLimit
        interval: 250
        onTriggered: root.finishExit()
    }

    function maybeLock() {
        if (!root.guardReady() || !root.inputReady()) {
            root.startupFailure()
            return
        }
        if (!cfg.ready || !pamProbe.checked) return
        if (!pamProbe.ok) {
            Services.Logger.w("aerial-lock", "refusing to lock — " + pamProbe.reason)
            Services.Logger.w("aerial-lock", "run 'sudo make install', or set "
                              + "AERIAL_LOCK_PAM_SERVICE=login for development")
            deferredQuit.start()
            return
        }
        lockLoader.active = true
    }

    Loader {
        id: lockLoader
        active: false
        sourceComponent: Component {
            LockModule.Lock {
                config: cfg
                logger: Services.Logger
                sessionLockOverride: root.sessionLockOverride
                onUnlockRequested: {
                    // Arm before native release. A missing completion event must
                    // fail abnormally, never strand an unlocked episode or lie
                    // to the supervisor that a still-held lock exited cleanly.
                    root.exitCode = 1
                    Services.Logger.i("lock-state", "exit-backstop idle -> armed reason=unlock-requested")
                    fallbackQuit.restart()
                }
                onUnlocked: {
                    Services.Logger.d("shell", "Lock.onUnlocked received")
                    root.exitCode = 0
                    deferredQuit.start()
                    Services.Logger.d("shell", "deferredQuit started after confirmed release")
                }
            }
        }
    }

    // The supervisor learns the actual lock state from this report, never
    // from the mere fact that this process runs.
    readonly property LockModule.Lock lock: lockLoader.item as LockModule.Lock
    Services.EngagementReport {
        id: engagementReport
        path: Quickshell.env("AERIAL_LOCK_ENGAGEMENT_SOCKET") || ""
        secure: root.lock !== null && root.lock.secure
        authenticatedUnlock: root.lock !== null && root.lock.authenticatedUnlock
        onSettledChanged: {
            if (settled && root.reportExitPending)
                root.finishExit()
        }
        onReleaseRequested: {
            if (root.lock !== null)
                root.lock.release()
        }
    }

    Timer {
        id: fallbackQuit
        interval: cfg.data && cfg.data.fallbackQuitMs ? cfg.data.fallbackQuitMs : 3000
        repeat: false
        onTriggered: {
            Services.Logger.d("shell", "fallbackQuit.onTriggered")
            // A final direct observation may confirm release without a signal.
            if (root.lock !== null)
                root.lock.observeRelease()
            root.exitAfterReport(true)
        }
    }

    // No lastWindowClosed-based exit. Qt emits lastWindowClosed only from
    // an accepted QEvent::Close; Quickshell destroys session-lock surfaces
    // via deleteLater(), never closes them (noctalia-qs
    // src/wayland/session_lock.cpp:144); and quitOnLastWindowClosed is
    // disabled at launch (noctalia-qs src/launch/launch.cpp:263). Exit is
    // therefore explicit and deferred-on-unlock — deferredQuit above.
}
