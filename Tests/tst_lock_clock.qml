import QtQuick
import QtTest
import "../Services" as Services

Item {
    id: root
    width: 100
    height: 100

    Component { id: contextComponent; Services.LockContext {} }

    TestCase {
        name: "LockClock"
        when: windowShown

        function init() { failOnWarning(/.*/) }

        function test_inactive_clock_stops_and_resumes_at_the_current_time() {
            const context = createTemporaryObject(contextComponent, root) as Services.LockContext
            verify(context._clockTimer.running, "the clock runs unless its owner stops it")
            context.clockActive = false
            verify(!context._clockTimer.running)

            const stale = new Date(2000, 0, 1)
            context.clock.now = stale
            wait(1200) // longer than one tick
            compare(context.clock.now.getTime(), stale.getTime())

            const before = Date.now()
            context.clockActive = true
            // No event-loop turn: the panel is attached right after this.
            verify(context.clock.now.getTime() >= before)
            verify(context._clockTimer.running)
        }
    }
}
