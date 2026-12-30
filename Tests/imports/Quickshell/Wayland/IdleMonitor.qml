import QtQml

QtObject {
    objectName: timeout === 0.001 ? "monitorSleepWakeIdle" : "monitorSleepTimerIdle"
    property bool enabled: false
    property real timeout: 0
    property bool respectInhibitors: true
    property bool isIdle: false
}
