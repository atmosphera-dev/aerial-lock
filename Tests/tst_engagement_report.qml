import QtQuick
import QtTest
import "../Services" as Services

Item {
    id: root
    Component { id: reportComponent; Services.EngagementReport { path: ""; secure: false } }
    Component { id: spyComponent; SignalSpy {} }
    Component {
        id: transportComponent
        QtObject {
            property bool connected: false
            property var actions: []
            onConnectedChanged: actions.push(connected ? "connect" : "close")
            function write(data) { actions.push(data) }
            function flush() { actions.push("flush") }
        }
    }
    TestCase {
        name: "EngagementCommands"
        when: windowShown
        function test_exact_release_only_data() {
            return [
                { tag: "release", line: "release", releases: 1 },
                { tag: "space", line: " release", releases: 0 },
                { tag: "suffix", line: "release ", releases: 0 },
                { tag: "case", line: "Release", releases: 0 },
                { tag: "empty", line: "", releases: 0 },
                { tag: "carriage-return", line: "release\r", releases: 0 }
            ]
        }
        function test_exact_release_only(data) {
            failOnWarning(/.*/)
            var report = createTemporaryObject(reportComponent, root)
            var spy = createTemporaryObject(spyComponent, root, { target: report, signalName: "releaseRequested" })
            var parser = findChild(report, "engagementReportParser")
            verify(parser !== null)
            if (!data.releases)
                ignoreWarning(/EngagementReport: ignored an unknown supervisor command/)
            parser.read(data.line)
            compare(spy.count, data.releases)
        }
        function test_unknown_warns_once_then_release_still_delivered() {
            failOnWarning(/.*/)
            var report = createTemporaryObject(reportComponent, root)
            var spy = createTemporaryObject(spyComponent, root, { target: report, signalName: "releaseRequested" })
            var parser = findChild(report, "engagementReportParser")
            ignoreWarning(/EngagementReport: ignored an unknown supervisor command/)
            parser.read("unknown")
            parser.read("still unknown")
            compare(spy.count, 0)
            parser.read("release")
            compare(spy.count, 1)
        }

        function test_report_transport_data() {
            return [{tag: "authenticated", authenticated: true},
                    {tag: "unauthenticated", authenticated: false}]
        }

        function test_report_transport(data) {
            failOnWarning(/.*/)
            const transport = createTemporaryObject(transportComponent, root)
            const report = createTemporaryObject(reportComponent, root, {
                path: "fixture", transportOverride: transport
            })
            verify(report.settled)
            report.secure = true
            compare(transport.actions, ["connect", "locked\n", "flush"])
            report.authenticatedUnlock = data.authenticated
            report.secure = false
            if (data.authenticated)
                verify(!report.settled)
            tryCompare(report, "settled", true)
            const expected = data.authenticated
                ? ["connect", "locked\n", "flush", "unlocked\n", "flush", "close"]
                : ["connect", "locked\n", "flush", "close"]
            compare(transport.actions, expected)
            report.authenticatedUnlock = true
            report.secure = true
            report.secure = false
            compare(transport.actions, expected)
        }
    }
}
