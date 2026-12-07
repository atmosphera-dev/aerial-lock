import QtQuick
import QtTest
import QtQuick.Window
import AerialLock.SettingsTest
import "../qml" as UI

Item {
    id: root
    width: 816
    height: 760
    property bool activitySelected: false
    UI.ViewOverview { id: overview; anchors.fill: parent; controller: Harness; visible: !root.activitySelected; onOpenActivity: root.activitySelected = true }
    UI.ViewActivity { id: activity; anchors.fill: parent; controller: Harness; visible: root.activitySelected }
    SignalSpy { id: pages; target: Harness; signalName: "pageRequested" }
    TestCase {
        name: "ViewfinderPages"
        when: windowShown
        function cleanup() {
            Harness.restoreOverviewFixture()
            root.width = 816
            root.activitySelected = false
            activity.filter = ""
            pages.clear()
        }
        function test_activity_and_clear_round_trip() {
            Harness.seedHistory()
            tryVerify(() => Harness.activityAvailable && activity.feed.groups?.length === 1)
            compare(activity.feed.groups[0].label, "Today")
            compare(activity.feed.groups[0].rows[0].detail, "Catalogue updated")
            compare(overview.recent[0].title, "Checked Fixture source")
            const background = findChild(overview, "viewfinderHero")
            compare(background.source.toString(), "")
            const go = findChild(overview, "openViewActivity")
            verify(go.visible)
            mouseClick(go)
            compare(root.activitySelected, true)
            const filter = findChild(activity, "activityFilter")
            filter.forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Right)
            compare(activity.filter, "download")
            compare(activity.feed.groups.length, 0)
            keyClick(Qt.Key_Left)
            compare(activity.feed.groups.length, 1)
            const clear = findChild(activity, "clearViewActivity")
            mouseClick(clear)
            const confirmation = findChild(activity, "clearActivityConfirmation")
            tryCompare(confirmation, "opened", true)
            verify(!Harness.historyEmpty())
            const submit = findChild(confirmation.contentItem, "confirmClearActivity")
            mouseClick(submit)
            tryCompare(confirmation, "opened", false)
            // The modal overlay only releases pointer input after the exit transition.
            tryCompare(confirmation, "visible", false)
            tryVerify(() => !Harness.viewfinder.clearingActivity && activity.feed.groups.length === 0)
            verify(Harness.historyEmpty())
        }
        function test_compact_outcome_content_and_actions() {
            root.width = 550 // Page area once the 640 px window's rail is excluded.
            const at = Math.floor(Date.now() / 1000)
            Harness.publishOverviewFixture({ Outcome: "storage-off", OutcomeScope: ["cache"], DeferReason: "CacheOff" }, [], [
                { id: "fault", kind: "problem", outcome: "storage-off", reason: "CacheOff", scope: ["cache"], firstAt: at - 86400, lastAt: at, count: 38 },
                { id: "clip", kind: "download", outcome: "downloaded", firstAt: at, lastAt: at, count: 1, clips: [{ key: "missing", name: "Fixture film" }] }
            ], true)
            tryVerify(() => overview.recent.length === 2)
            const overviewRow = findChild(overview, "activity-fault")
            const overviewAction = findChild(overviewRow, "activityAction")
            verify(overviewAction.enabled)
            compare(overviewAction.text, "Open Downloads")
            verify(waitForPolish(root.Window.window))
            overviewRow.reveal(overviewAction)
            overviewAction.forceActiveFocus(Qt.TabFocusReason)
            verify(overviewAction.activeFocus)
            keyClick(Qt.Key_Space)
            tryCompare(pages, "count", 1)
            compare(pages.signalArguments[0][0], "downloads")

            root.activitySelected = true
            const row = findChild(activity, "activity-fault")
            const guidance = findChild(row, "activityGuidance")
            const action = findChild(row, "activityAction")
            verify(guidance.visible)
            verify(!guidance.truncated)
            verify(guidance.text.startsWith("Turn storage on"))
            verify(findChild(row, "activityGlyphPlate").visible)
            verify(!findChild(row, "activityPoster").visible)
            verify(waitForPolish(root.Window.window))
            row.reveal(action)
            mouseClick(action)
            tryCompare(pages, "count", 2)
            compare(pages.signalArguments[1][0], "downloads")
            const clip = findChild(activity, "activity-clip")
            const poster = findChild(clip, "activityPoster")
            verify(poster.visible && poster.showingFallback)
            verify(!findChild(clip, "activityGlyphPlate").visible)
        }
    }
}
