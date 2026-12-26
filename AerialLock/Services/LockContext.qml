import QtQuick

// LockContext (d38/d40) — the one contract between the lock and its panel,
// and the exact same object themes (ours or the user's) receive. Data +
// callbacks only: no pixels, no PAM, no video-plugin imports. Lock.qml
// (the assembler) owns the bindings; submit/dismiss are signals so this
// type never imports its consumers.
//
// All strings are "" and numbers 0/-1 when unknown. Presentation
// projections (panel/colors/labels) mirror the shipped defaults so the
// context is sane even before Lock.qml binds them.
QtObject {
    id: root

    // The only unlock path a theme ever calls; Lock.qml connects it to
    // the same function the built-in panel used (tryUnlock). The public
    // submit callback remains zero-argument; only authority identity crosses
    // this signal, never a password supplied by a widget.
    signal submitRequested(int writer, int generation)
    // Debug dismiss — Lock.qml no-ops it unless debugAllowDismiss.
    signal dismissRequested()

    property bool displaySleepAllowed: true
    signal displaySleepRequested()

    signal powerRequested(string action)
    signal powerConfirmRequested()
    signal powerCancelRequested()
    signal powerErrorDismissRequested()

    property alias power: powerObj
    property QtObject _powerObj: QtObject {
        id: powerObj
        property bool enabled: false
        property bool canSuspend: false
        property bool canHibernate: false
        property bool canReboot: false
        property bool canPowerOff: false
        property string suspendReason: ""
        property string hibernateReason: ""
        property string rebootReason: ""
        property string powerOffReason: ""
        property string state: "idle"
        property string pendingAction: ""
        property string activeAction: ""
        property string blockerWho: ""
        property string blockerWhy: ""
        property bool confirmationRequired: false
        property bool busy: false
        readonly property bool interactionActive: confirmationRequired || busy
        property string error: ""
        property string status: ""
        function requestSuspend() { root.powerRequested("suspend") }
        function requestHibernate() { root.powerRequested("hibernate") }
        function requestReboot() { root.powerRequested("reboot") }
        function requestPowerOff() { root.powerRequested("powerOff") }
        function confirm() { root.powerConfirmRequested() }
        function cancel() { root.powerCancelRequested() }
        function clearError() { root.powerErrorDismissRequested() }
    }

    // The root:/Services context supplies its own subtype here, so a theme can
    // declare the draft with the AuthInputState of either import.
    property AuthInputState _authInput: AuthInputState {}

    property alias auth: authObj
    property QtObject _authObj: QtObject {
        id: authObj
        property string status: ""
        property bool inProgress: false
        property bool isError: false
        property bool passwordRejected: false
        property bool awaitingResponse: false
        property bool responseVisible: false
        property int maxResponseSize: 0
        // Build-gated debug dismiss availability (d40 projection) —
        // themes render no dismiss affordance when false.
        property bool dismissAvailable: false

        // d43: the one authoritative editable-response record (draft,
        // selection, tuning profile/progress, writer handoff). The shared
        // AuthField core edits and renders this; submission consumes it.
        property alias input: root._authInput

        function submit() {
            var request = root._authInput.prepareSubmission()
            if (request !== null)
                root.submitRequested(request.writer, request.generation)
        }
        function dismiss() { root.dismissRequested() }
    }

    property alias clock: clockObj
    property QtObject _clockObj: QtObject {
        id: clockObj
        property string time: now.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
        property string date: now.toLocaleDateString(Qt.locale(), Locale.ShortFormat)
        property string timezone: Qt.formatTime(now, "t")
        property bool use12Hour: false
        property string hours: Qt.formatTime(now, "HH")
        property string minutes: Qt.formatTime(now, "mm")
        property string meridiem: ""
        property string timeText: hours + ":" + minutes
        property string longDate: Qt.formatDate(now, "dddd, MMMM d")
        property string monthDay: Qt.formatDate(now, "MMMM d")
        property string weekday: Qt.formatDate(now, "dddd")
        property string fontFamily: ""
        property string fontChoice: fontFamily
        property var fontCatalogue: []
        // Preview samples are still scenes; normal lock surfaces animate.
        property bool animate: true
        // d40: the wall clock itself. Themes format long dates, split
        // hours/minutes, and compute ring targets from `now` — never by
        // parsing the locale-short strings or running their own timers.
        property date now: new Date(0)
    }

    property alias details: detailsObj
    property QtObject _detailsObj: QtObject {
        id: detailsObj
        property bool enabled: true
        property bool showName: true
        property bool showCaptions: true
        property bool showSource: false
        property string namePosition: "bottom-left"
        property string captionPosition: "bottom-left"
    }

    property alias message: messageObj
    property QtObject _messageObj: QtObject {
        id: messageObj
        property string text: ""
        property string show: "always"
    }

    property alias video: videoObj
    property QtObject _videoObj: QtObject {
        id: videoObj
        property string id: ""             // asset id (cache filename stem)
        property string name: ""           // resolved title or file name
        property string secondaryName: ""
        property string scene: ""
        property string timeOfDay: ""
        property string sourceName: ""     // sources[].name it came from
        property string path: ""           // current filename / source path
        property real position: 0          // seconds
        property real duration: 0
        property bool hasVideo: false
        // d45: the frame's sensed prominent color (transparent when
        // unsensed). Data only — the context never touches pixels; the
        // sampler lives in LockBackground and Lock.qml owns the binding.
        property color accent: "transparent"
    }

    property alias poi: poiObj
    property QtObject _poiObj: QtObject {
        id: poiObj
        property string text: ""           // caption at position, or ""
        property real at: -1               // that caption's timestamp
        // {seconds-as-string: caption} for the current video; set by
        // Lock.qml from SourceCache's lookup. Values are captions, not keys
        // into a remote catalogue.
        property var map: ({})
    }

    property alias session: sessionObj
    property QtObject _sessionObj: QtObject {
        id: sessionObj
        // No documented Qt/compositor QML API exposes the keyboard layout
        // name (checked Qt + Quickshell niri/Hyprland services, d38) — ""
        // until one exists. No setxkbmap//proc scraping.
        property string layout: ""
        property string outputName: ""     // focused output
        // d40: the selected session login (the PAM user) and the local
        // avatar file path. No AccountsService/NSS/network identity
        // lookup; missing imagery falls back to drawn initials.
        property string loginName: ""
        property string avatarPath: ""
    }

    // d40 presentation projections: the shipped panel metrics, colors and
    // translated labels, so themes and the reusable panel need neither
    // ConfigStore nor Logger. Read-only data — no new actions.
    property alias panel: panelObj
    property QtObject _panelObj: QtObject {
        id: panelObj
        property int widthMax: 360
        property int fieldHeight: 40
        property int radius: 12
        property int fieldRadius: 8
        property int outerMargin: 20
        property int spacing: 12
        property int fontSize: 16
    }

    property alias colors: colorsObj
    property QtObject _colorsObj: QtObject {
        id: colorsObj
        property string text: "#dddddd"
        property string textError: "#ff5555"
        property string input: "#ffffff"
        property string panelFill: "#14ffffff"
        property string panelBorder: "#1fffffff"
        property string fieldFill: "#0fffffff"
        property string fieldBorderFocused: "#40ffffff"
        property string fieldBorder: "#1affffff"
    }

    property alias labels: labelsObj
    property QtObject _labelsObj: QtObject {
        id: labelsObj
        property string prompt: "Enter password"
        property string authenticating: "Authenticating..."
        property string authFailed: "Authentication failed"
        property string maxTries: "Too many attempts"
        property string authError: "Authentication error"
        property string timedOut: "Authentication timed out — try again"
        property string dismissDebug: "Dismiss (debug)"
        property string unlocked: "Unlocked"
        property string powerSuspend: "Suspend"
        property string powerHibernate: "Hibernate"
        property string powerReboot: "Restart"
        property string powerOff: "Shut down"
        property string powerTitlePower: "Power"
        property string powerTitleReboot: "Reboot"
        property string powerTitleSleep: "Sleep"
        property string powerTitleShutDown: "Shut Down"
        property string powerTitleShutdown: "Shutdown"
        property string powerConfirmQuestion: "Are you sure?"
        property string powerCancel: "Cancel"
        property string powerDismiss: "Dismiss"
        property string powerChecking: "Checking availability..."
        property string powerRequesting: "Requesting %1..."
        property string powerRestarting: "Restarting..."
        property string powerShuttingDown: "Shutting down..."
        property string powerSuspending: "Suspending..."
        property string powerHibernating: "Hibernating..."
        property string powerRestartFailed: "The system could not restart."
        property string powerOffFailed: "The system could not shut down."
        property string powerSuspendFailed: "The system could not suspend."
        property string powerHibernateFailed: "The system could not hibernate."
        property string powerBlockedBy: "%1 is blocked by %2: %3"
        property string powerBlockedByName: "%1 is blocked by %2."
        property string powerBlockedByApplication: "%1 is blocked by an application."
        property string powerUnavailable: "This action is not available."
        property string powerNotSupported: "This system does not support this action."
        property string powerAuthorizationRequired: "This action needs additional authorization and is unavailable while locked."
        property string powerDenied: "The system did not allow this action."
        property string powerInhibited: "An application is preventing this action. Try again after it finishes."
        property string powerServiceUnavailable: "System power controls are unavailable. Try again later."
        property string powerFailed: "The system could not complete this action."
        property string powerUncertain: "The system did not confirm the request. It may still happen."
        property string powerCancelled: "The system cancelled this action."
        property string powerAlreadyInProgress: "A system action is already in progress."
    }

    function updateClock() {
        clock.now = new Date()
    }

    // The lock stops the clock while nobody can see it.
    property bool clockActive: true
    onClockActiveChanged: if (clockActive) updateClock()

    property Timer _clockTimer: Timer {
        interval: 1000
        running: root.clockActive
        repeat: true
        onTriggered: root.updateClock()
    }

    Component.onCompleted: if (_clockTimer.running) updateClock()
}
