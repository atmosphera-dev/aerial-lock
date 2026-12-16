import QtQuick
import QtQuick.Controls as C
import QtTest
import QtQuick.Window
import AerialLock.Settings
import AerialLock.SettingsTest
import "../qml" as UI
import "../qml/Controls" as VF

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
            verify(Harness.setDecodeFixture("", "", 0))
            Harness.restoreOverviewFixture()
            root.width = 816
            root.activitySelected = false
            activity.filter = ""
            pages.clear()
        }
        function test_decode_banner() {
            const banner = findChild(overview, "decoderWarningBanner")
            const hero = findChild(overview, "viewfinderHero")
            verify(Harness.setDecodeFixture("h264", "no", -1))
            compare(Harness.coldController().decoderWarning, false, "a stale software receipt is hidden")
            verify(Harness.setDecodeFixture("h264", "vaapi", 1))
            compare(Harness.coldController().decoderWarning, false)
            verify(Harness.setDecodeFixture("h264", "unknown", 2))
            compare(Harness.coldController().decoderWarning, false)
            verify(Harness.setDecodeFixture("h264", "no", 3))
            tryCompare(banner, "visible", true)
            for (const width of [816, 550]) {
                root.width = width
                tryCompare(banner, "width", hero.width)
                verify(waitForPolish(root.Window.window))
                verify(banner.y + banner.height <= hero.y)
                const detail = findChild(banner, "decoderWarningDetail")
                const action = findChild(banner, "dismissDecoderWarning")
                const title = findChild(banner, "decoderWarningTitle")
                verify(!detail.truncated && !title.truncated)
                verify(Math.ceil(detail.height) >= Math.ceil(detail.contentHeight),
                       "description height " + detail.height + " contains text " + detail.contentHeight)
                const end = action.mapToItem(banner, action.width, action.height)
                verify(end.x <= banner.width - 15 && end.y <= banner.height - 15)
                verify(detail.mapToItem(banner, 0, detail.height).y <= action.mapToItem(banner, 0, 0).y)
            }
            mouseClick(findChild(banner, "dismissDecoderWarning"))
            tryCompare(banner, "visible", false)
            verify(Harness.setDecodeFixture("h264", "no", 4))
            compare(Harness.coldController().decoderWarning, false, "same result remains dismissed after restart")
            verify(Harness.setDecodeFixture("hevc", "no", 5))
            tryCompare(banner, "visible", true)
            mouseClick(findChild(banner, "dismissDecoderWarning"))
            tryCompare(banner, "visible", false)
            verify(Harness.setDecodeFixture("hevc", "vaapi", 6))
            compare(Harness.coldController().decoderWarning, false)
            verify(Harness.setDecodeFixture("hevc", "no", 7))
            tryCompare(banner, "visible", true)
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

        function test_decode_dismissal_error_keeps_retry_available() {
            const banner = findChild(overview, "decoderWarningBanner")
            const action = findChild(banner, "dismissDecoderWarning")
            const error = findChild(banner, "decoderDismissalError")
            verify(Harness.setDecodeFixture("h264", "no", 1))
            tryCompare(banner, "visible", true)
            verify(Harness.blockDecodeDismissal(true))
            try {
                Harness.dismissDecodeWarning()
                verify(banner.visible && action.enabled)
                tryVerify(() => error?.visible && error.text.length > 0)
            } finally {
                verify(Harness.blockDecodeDismissal(false))
            }
            // Retry in the same turn, before the watcher sees the new receipt.
            verify(Harness.setDecodeFixture("hevc", "no", 2))
            Harness.dismissDecodeWarning()
            verify(banner.visible)
            compare(error.text, "", "a successful retry clears the error while the newer warning stays visible")
            const viewport = overview.contentItem as Flickable
            verify(viewport)
            viewport.contentY = 0
            verify(waitForPolish(root.Window.window))
            mouseClick(action)
            tryCompare(banner, "visible", false)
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

    Component {
        id: tooltipFixture
        VF.Button {
            text: "Tooltip test control"
            C.ToolTip.text: text
            C.ToolTip.visible: activeFocus
        }
    }
    Component {
        id: editorFixture
        C.TextField { x: 200; y: 100; text: "Focused field" }
    }
    Component {
        id: menuFixture
        C.Menu { popupType: C.Popup.Item; C.MenuItem { text: "Menu action" } }
    }
    Component {
        id: comboFixture
        C.ComboBox { x: 200; y: 100; model: ["First", "Second"] }
    }

    TestCase {
        id: closeTest
        name: "ViewfinderWindowClose"
        when: windowShown
        property var main: null
        SignalSpy { id: requests; target: Harness; signalName: "windowCloseRequested" }
        SignalSpy { id: accepted; target: closeTest.main; signalName: "closeAccepted" }
        SignalSpy { id: discardRequests; target: Harness; signalName: "discardConfirmationRequested" }

        function openWindow(controller) {
            const component = Qt.createComponent("qrc:/settings/qml/Main.qml")
            compare(component.status, Component.Ready, component.errorString())
            main = component.createObject(closeTest, {controller: controller})
            verify(main !== null)
            main.show()
            main.requestActivate()
            tryCompare(main, "active", true)
            verify(waitForPolish(main))
        }

        function cleanup() {
            if (main) {
                main.hide()
                main.destroy()
                main = null
            }
            if (Harness.sources.sheetOpen) Harness.sources.dismiss()
            Harness.restoreOverviewFixture()
            requests.clear()
            accepted.clear()
            discardRequests.clear()
            root.Window.window.requestActivate()
        }

        function test_close_route_data() {
            return [{tag: "rail-click"}, {tag: "ctrl-w"}, {tag: "escape"}, {tag: "escape-in-field"}, {tag: "escape-with-tooltip"}]
        }

        function test_close_route(row) {
            tryCompare(Harness, "panel", "settings")
            openWindow(Harness)
            const close = findChild(main.contentItem, "railClose")
            if (row.tag === "escape-in-field") {
                const editor = createTemporaryObject(editorFixture, main.contentItem)
                verify(editor !== null)
                editor.forceActiveFocus(Qt.TabFocusReason)
                tryCompare(editor, "activeFocus", true)
            }
            if (row.tag === "escape-with-tooltip") {
                const tooltipTarget = createTemporaryObject(tooltipFixture, main.contentItem)
                verify(tooltipTarget !== null)
                tooltipTarget.forceActiveFocus(Qt.TabFocusReason)
                tryCompare(tooltipTarget, "activeFocus", true)
                tryCompare(C.ToolTip.toolTip, "opened", true)
            }
            if (row.tag === "rail-click") mouseClick(close)
            else if (row.tag === "ctrl-w") keyClick(Qt.Key_W, Qt.ControlModifier)
            else keyClick(Qt.Key_Escape)
            tryCompare(main, "visible", false)
            compare(requests.count, 1)
            compare(accepted.count, 1)
            compare(discardRequests.count, 0)
        }

        function test_escape_closes_window_predicate() {
            openWindow(Harness)
            verify(main.escapeClosesWindow([]))
            const idle = findChild(main, "idleDialog")
            const discard = findChild(main, "discardDialog")
            verify(!main.escapeClosesWindow([idle]))
            verify(!main.escapeClosesWindow([idle, discard]))
        }

        function test_escape_closes_only_top_drawer() {
            tryCompare(Harness, "panel", "settings")
            openWindow(Harness)
            main.page = SettingsController.SourcesPage
            const page = findChild(main.contentItem, "sourcesPage")
            const add = findChild(page, "viewAddSource")
            const source = findChild(page, "viewSourceDrawer")
            const discard = findChild(main, "discardDialog")
            verify(waitForPolish(main))
            mouseClick(add)
            tryCompare(source, "opened", true)
            keyClick(Qt.Key_Escape)
            tryCompare(source, "visible", false)
            compare(requests.count, 0)
            verify(main.visible)

            mouseClick(add)
            tryCompare(source, "opened", true)
            keyClick(Qt.Key_W, Qt.ControlModifier)
            tryCompare(discard, "opened", true)
            compare(requests.count, 1)
            compare(discardRequests.count, 1)
            keyClick(Qt.Key_Escape)
            tryCompare(discard, "visible", false)
            verify(source.opened && main.visible)
            compare(requests.count, 1)
            compare(accepted.count, 0)
            keyClick(Qt.Key_Escape)
            tryCompare(source, "visible", false)
            compare(requests.count, 1)
            keyClick(Qt.Key_Escape)
            tryCompare(main, "visible", false)
            compare(requests.count, 2)
            compare(accepted.count, 1)
        }

        function test_escape_waits_for_menu_combo_and_idle() {
            openWindow(Harness)
            const idle = findChild(main, "idleDialog")
            const menu = createTemporaryObject(menuFixture, main.contentItem)
            const combo = createTemporaryObject(comboFixture, main.contentItem)
            verify(idle && menu && combo)
            menu.parent = main.contentItem
            combo.popup.popupType = C.Popup.Item
            for (const popup of [menu, combo.popup, idle]) {
                if (popup === combo.popup) combo.forceActiveFocus(Qt.TabFocusReason)
                popup.open()
                tryCompare(popup, "opened", true)
                keyClick(Qt.Key_Escape)
                tryCompare(popup, "visible", false)
                compare(requests.count, 0)
                verify(main.visible)
            }
            keyClick(Qt.Key_Escape)
            tryCompare(main, "visible", false)
            compare(requests.count, 1)
        }

        function test_present_on_every_panel() {
            const cold = Harness.coldController()
            compare(cold.panel, "connecting")
            openWindow(cold)
            const close = findChild(main.contentItem, "railClose")
            verify(main.connecting && close.visible && close.enabled)
            main.controller = Harness
            tryCompare(main, "connected", true)
            verify(close.visible && close.enabled)
            Harness.publishOverviewFixture({SettingsDiagnostics: [{severity: "error", code: "fixture"}]}, [], [], true)
            tryCompare(main, "configurationBlocked", true)
            verify(close.visible && close.enabled)
            main.page = SettingsController.AboutPage
            verify(findChild(main.contentItem, "aboutPage").visible && close.visible && close.enabled)
        }
    }
}
