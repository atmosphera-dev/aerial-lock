import QtQml

QtObject {
    objectName: "monitorSleepReader"
    property bool checking: false
    property int checks: 0
    signal checked(string tool)
    function check(onBattery: bool): void {
        if (checking) return
        checks++
        checking = true
    }
    function complete(tool: string): void {
        checking = false
        checked(tool)
    }
}
