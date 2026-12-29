import QtQml

QtObject {
    objectName: "monitorSleepDisplay"
    property bool asleep: false
    property bool pending: false
    property int sleepRequests: 0
    function requestSleep(): void { sleepRequests++ }
    function requestWake(): void { asleep = false; pending = false }
    function releaseSleep(): void { asleep = false; pending = false }
    function adoptSleep(): void { asleep = true }
}
