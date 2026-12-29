import QtQuick
import QtTest
import "../Services" as Services
import "../Modules/Lock" as Lock

Item {
    id: fixture
    Component {
        id: monitorComponent
        Lock.MonitorSleep {
            secure: true
            powers: ["on"]
            logger: Services.Logger
            sleepEnabled: true
            sleepSeconds: 60
            allowed: true
        }
    }
    TestCase {
        name: "MonitorSleepTransitions"
        when: windowShown
        property var monitor
        property var reader
        property var idle
        property var display
        function init() {
            failOnWarning(/.*/)
            monitor = createTemporaryObject(monitorComponent, fixture)
            verify(monitor !== null)
            reader = findChild(monitor, "monitorSleepReader")
            idle = findChild(monitor, "monitorSleepTimerIdle")
            display = findChild(monitor, "monitorSleepDisplay")
            verify(reader !== null && idle !== null && display !== null)
            // Native observation has settled before the scan completes.
            findChild(monitor, "monitorSleepWakeIdle").isIdle = true
        }
        function test_cancelAfterDeadline() {
            monitor.allowed = false
            idle.isIdle = true
            compare(reader.checks, 0)
            monitor.allowed = true
            compare(reader.checks, 1)
            reader.complete("")
            compare(display.sleepRequests, 1)
            monitor.startTimerCheck()
            compare(reader.checks, 1)
        }
        function test_inputAndNewIdleDuringScan() {
            idle.isIdle = true
            compare(reader.checks, 1)
            idle.isIdle = false
            idle.isIdle = true
            compare(reader.checks, 1)
            reader.complete("")
            compare(reader.checks, 2)
            compare(display.sleepRequests, 0)
            reader.complete("")
            compare(display.sleepRequests, 1)
        }
        function test_blockDuringScan() {
            idle.isIdle = true
            monitor.allowed = false
            reader.complete("")
            compare(reader.checks, 1)
            compare(display.sleepRequests, 0)
            monitor.allowed = true
            compare(reader.checks, 2)
            reader.complete("")
            compare(display.sleepRequests, 1)
        }
        function test_failedSleepAndSteppingAside_data() {
            return [{tag: "failed-sleep", tool: "", sleeps: 1},
                    {tag: "system-tool", tool: "swayidle", sleeps: 0}]
        }
        function test_failedSleepAndSteppingAside(data) {
            idle.isIdle = true
            reader.complete(data.tool)
            compare(display.sleepRequests, data.sleeps)
            monitor.startTimerCheck()
            compare(reader.checks, 1)
            idle.isIdle = false
            idle.isIdle = true
            compare(reader.checks, 2)
            reader.complete(data.tool)
            compare(display.sleepRequests, data.sleeps * 2)
        }
    }
}
