import QtQuick
import Quickshell
import Quickshell.Wayland
import AerialLock.Native
import "MonitorSleepLogic.js" as MonitorSleepLogic

Scope {
    id: root

    required property bool secure
    required property var powers
    readonly property bool asleep: displaySleep.asleep
    readonly property bool pending: displaySleep.pending
    property bool adoptionChecked: false
    property bool wasIdle: false
    property bool arming: false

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
    onPowersChanged: checkAdoption()
    Component.onCompleted: checkAdoption()

    DisplaySleep { id: displaySleep }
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
