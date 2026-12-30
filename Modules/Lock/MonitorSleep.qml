import QtQuick
import Quickshell
import Quickshell.Wayland
import AerialLock.Native
import "../../Services"
import "MonitorSleepLogic.js" as MonitorSleepLogic

Scope {
    id: root

    required property bool secure
    required property var powers
    required property Logger logger
    property bool sleepEnabled: false
    property int sleepSeconds: 600
    property bool allowed: false
    property bool onBattery: false
    readonly property bool timerIdle: sleepMonitor.isIdle
    readonly property bool ready: MonitorSleepLogic.timerReady(root)
    property bool timerAttempted: false
    property int idleGeneration: 0
    property int scanGeneration: -1
    property bool scanOnBattery: false
    readonly property bool asleep: displaySleep.asleep
    readonly property bool pending: displaySleep.pending
    property bool adoptionChecked: false
    property bool wasIdle: false
    property bool arming: false

    function startTimerCheck(): void {
        if (!root.ready || root.timerAttempted || systemSleep.checking)
            return
        root.timerAttempted = true
        root.scanGeneration = root.idleGeneration
        root.scanOnBattery = root.onBattery
        systemSleep.check(root.scanOnBattery)
    }

    function handleTimerIdleChange(): void {
        if (!root.timerIdle) {
            root.idleGeneration += 1
            root.timerAttempted = false
        }
    }

    function finishTimerCheck(tool: string): void {
        if (!MonitorSleepLogic.acceptTimerScan(root)) {
            root.timerAttempted = false
            root.startTimerCheck()
            return
        }
        if (tool.length > 0) {
            root.logger.i("monitor-sleep", "stepping aside for " + tool)
        } else {
            root.logger.i("monitor-sleep", "turning off monitors while locked")
            root.requestSleep()
        }
    }

    function requestSleep(): void {
        if (!MonitorSleepLogic.shouldArmSleep(root))
            return
        root.wasIdle = false
        root.arming = true
        root.sendSleep(false)
    }

    function sendSleep(fallback: bool): void {
        if (!MonitorSleepLogic.shouldSendSleep({
            secure: root.secure, arming: root.arming, isIdle: wakeMonitor.isIdle, fallback
        }))
            return
        // Keep observation enabled until native pending/asleep has taken over,
        // including synchronous refusal and cooldown paths.
        displaySleep.requestSleep()
        root.arming = false
    }

    function handleSecureChange(): void {
        if (!root.secure) {
            root.arming = false
            displaySleep.releaseSleep()
        }
        root.checkAdoption()
    }

    function checkAdoption(): void {
        if (!MonitorSleepLogic.canCheckAdoption(root.secure, root.powers) || root.adoptionChecked)
            return
        if (MonitorSleepLogic.shouldAdoptSleep({
            secure: root.secure, checked: root.adoptionChecked, powers: root.powers
        }))
            displaySleep.adoptSleep()
        root.adoptionChecked = true
    }

    // Per-event notification, not inputSinceOff's cached value. The input
    // still reaches the auth editor even before the sleep command completes.
    function inputObserved(): void {
        root.arming = false
        if (MonitorSleepLogic.wakeForInput(root))
            displaySleep.requestWake()
    }

    function idleChanged(): void {
        const isIdle = wakeMonitor.isIdle
        const wake = MonitorSleepLogic.wakeForResume({
            asleep: root.asleep, pending: root.pending, wasIdle: root.wasIdle, isIdle
        })
        root.wasIdle = isIdle
        if (wake)
            displaySleep.requestWake()
        root.sendSleep(false)
    }

    onSecureChanged: root.handleSecureChange()
    onReadyChanged: if (root.ready) root.startTimerCheck()
    onTimerIdleChanged: root.handleTimerIdleChange()
    onPowersChanged: checkAdoption()
    Component.onCompleted: checkAdoption()

    DisplaySleep { id: displaySleep }
    SystemMonitorSleepReader {
        id: systemSleep
        onChecked: tool => root.finishTimerCheck(tool)
    }
    IdleMonitor {
        id: sleepMonitor
        enabled: root.secure && root.sleepEnabled
        timeout: root.sleepSeconds
        respectInhibitors: false
    }
    Timer {
        interval: 250
        running: root.arming
        onTriggered: root.sendSleep(true)
    }
    IdleMonitor {
        id: wakeMonitor
        enabled: MonitorSleepLogic.observationEnabled(root)
        // Zero never resumes on Hyprland; 1ms is the smallest native timeout
        // proven on niri, Hyprland and Sway. Ignore idle inhibitors where v2 exists.
        timeout: 0.001
        respectInhibitors: false
        onIsIdleChanged: root.idleChanged()
    }
}
