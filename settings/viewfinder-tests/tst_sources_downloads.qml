import QtQuick
import QtQuick.Layouts
import QtTest
import AerialLock.SettingsTest
import "../qml" as UI
import "../qml/Controls" as VF

Item {
    id: root
    width: 816
    height: 760
    property bool showingDownloads: false
    UI.ViewSources { id: sources; anchors.fill: parent; controller: Harness; visible: !root.showingDownloads }
    UI.ViewDownloads { id: downloads; anchors.fill: parent; anchors.leftMargin: root.railInset; controller: Harness; visible: root.showingDownloads }
    property int railInset: 0
    VF.Drawer {
        id: overflowingDrawer
        title: "Long list"
        Item { Layout.preferredHeight: 900 }
        footer: [VF.Button { objectName: "longListDone"; text: "Done"; onClicked: overflowingDrawer.close() }]
    }
    TestCase {
        name: "ViewfinderSourcesDownloads"
        when: windowShown

        function test_drawer_disables_gestures_while_pending() {
            verify(overflowingDrawer.interactive)
            try {
                overflowingDrawer.dismissible = false
                compare(overflowingDrawer.interactive, false)
            } finally {
                overflowingDrawer.dismissible = true
            }
            compare(overflowingDrawer.interactive, true)
        }

        function test_storage_selection_follows_cli() {
            const key = "cache.maxBytes"
            root.showingDownloads = true
            const ruler = findChild(downloads, "viewStorageLimit")
            const drawer = findChild(downloads, "viewStorageDrawer")
            const custom = findChild(downloads, "viewCustomStorage")
            const flick = downloads.contentItem as Flickable
            verify(flick)
            Harness.externalEdit(key, "1000000000000")
            tryCompare(ruler, "value", 8)
            verify(waitForPolish(root.Window.window))
            flick.contentY = flick.contentHeight - flick.height
            verify(waitForPolish(root.Window.window))
            compare(Harness.saved(key), 1000000000000)
            const point = custom.mapToItem(flick, custom.width / 2, custom.height / 2)
            verify(point.y >= 0 && point.y < flick.height, "visible Custom button to click")
            mouseClick(custom)
            tryCompare(drawer, "opened", true)
            keyClick(Qt.Key_Escape)
            tryCompare(drawer, "visible", false)
            compare(ruler.value, 8)
            ruler.forceActiveFocus(Qt.TabFocusReason)
            keyPress(Qt.Key_Right)
            tryCompare(drawer, "opened", true)
            keyRelease(Qt.Key_Right)
            keyClick(Qt.Key_Escape)
            tryCompare(drawer, "visible", false)
            compare(ruler.value, 8)
            Harness.externalEdit(key, "300000000000")
            compare(Harness.saved(key), 300000000000)
            tryCompare(ruler, "value", 9)
            tryCompare(findChild(downloads, "viewStorageCustom"), "visible", true)
            Harness.externalEdit(key, "1000000000000")
            tryCompare(ruler, "value", 8)
            tryCompare(findChild(downloads, "viewStorageCustom"), "visible", false)
        }

        function test_accessible_ruler_steps_are_saved_data() {
            return [{tag: "speed", ruler: "viewSpeedLimit", name: "Download speed limit",
                        key: "acquisition.downloadSpeedLimit", start: 5, startStop: 1, next: 10},
                    {tag: "storage", ruler: "viewStorageLimit", name: "Storage limit",
                        key: "cache.maxBytes", start: 10000000000, startStop: 2, next: 20000000000}]
        }

        function test_accessible_ruler_steps_are_saved(row) {
            root.showingDownloads = true
            const ruler = findChild(downloads, row.ruler)
            // The start is also the default. Leave it first, so that seeing it
            // again proves the outside edit arrived and the step is no conflict.
            Harness.externalEdit(row.key, String(row.next))
            tryCompare(ruler, "value", row.startStop + 1)
            Harness.externalEdit(row.key, String(row.start))
            tryCompare(ruler, "value", row.startStop)
            compare(Harness.accessibleName(ruler), row.name)
            for (const step of [{up: true, stop: row.startStop + 1, saved: row.next},
                                {up: false, stop: row.startStop, saved: row.start}]) {
                verify(Harness.accessibleStep(ruler, step.up))
                tryVerify(() => Harness.saved(row.key) === step.saved, 5000, "accessible step was saved")
                tryVerify(() => !Harness.controls[row.key].pending)
                tryCompare(ruler, "value", step.stop)
            }
        }

        function test_accessible_step_to_custom_opens_the_drawer() {
            const key = "cache.maxBytes"
            root.showingDownloads = true
            const ruler = findChild(downloads, "viewStorageLimit")
            const drawer = findChild(downloads, "viewStorageDrawer")
            Harness.externalEdit(key, "1000000000000")
            tryCompare(ruler, "value", 8)
            verify(Harness.accessibleStep(ruler, true))
            tryCompare(drawer, "opened", true)
            compare(ruler.value, 8)
            keyClick(Qt.Key_Escape)
            tryCompare(drawer, "visible", false)
            compare(ruler.value, 8)
            compare(Harness.saved(key), 1000000000000)
        }

        function test_storageSaveErrorStaysVisibleOnPage() {
            const key = "cache.maxBytes"
            root.showingDownloads = true
            Harness.externalEdit(key, "10000000000")
            tryVerify(() => Harness.controls[key].value === 10000000000)
            Harness.edit(key, -1)
            tryVerify(() => Harness.controls[key].error.length > 0)
            const feedback = findChild(downloads, "storageLimitSaveError")
            verify(feedback && feedback.visible)
            compare(feedback.text, Harness.controls[key].error)
            compare(Harness.saved(key), 10000000000)
            Harness.edit(key, 10000000000)
            tryVerify(() => Harness.controls[key].error.length === 0)
        }

        function test_storage_labels_fit_data() {
            return [{tag: "compact", width: 640, height: 480, rail: 84, custom: true, last: 6, selected: 6},
                    {tag: "normal", width: 920, height: 760, rail: 104, custom: false, last: 9, selected: 8}]
        }

        function test_storage_labels_fit(row) {
            root.showingDownloads = true
            root.railInset = row.rail
            try {
                Harness.externalEdit("formats.region", '"en_US"')
                Harness.externalEdit("cache.maxBytes", "1000000000000")
                root.width = row.width
                root.height = row.height
                verify(Harness.resizeSurface(root, row.width, row.height))
                const ruler = findChild(downloads, "viewStorageLimit")
                tryCompare(ruler, "to", row.last)
                tryCompare(ruler, "value", row.selected)
                const selectedText = findChild(downloads, "viewStorageCustom")
                tryCompare(selectedText, "text", row.custom ? "Custom: 1 TB" : "")
                compare(Harness.saved("cache.maxBytes"), 1000000000000)
                compare(downloads.compact, row.tag === "compact")
                verify(waitForPolish(root.Window.window))
                const labels = ruler.background.children.filter(item => typeof item.text === "string")
                const expected = ["2.0 GB", "5.0 GB", "10.0 GB", "20.0 GB", "50.0 GB", "100.0 GB"]
                if (!row.custom) expected.push("200.0 GB", "500.0 GB", "1 TB")
                expected.push("Custom")
                compare(labels.map(label => label.text), expected)
                let right = 0
                for (const label of labels) {
                    verify(!label.truncated, label.text)
                    verify(label.width >= label.implicitWidth, label.text)
                    const origin = label.mapToItem(ruler, 0, 0)
                    verify(origin.x >= right && origin.x + label.width <= ruler.width + 0.1, label.text)
                    right = origin.x + label.width
                }
            } finally {
                root.railInset = 0
                root.width = 816
                root.height = 760
                verify(Harness.resizeSurface(root, 816, 760))
                Harness.releaseSurface(root)
            }
        }

        function verifyFooter(drawer, buttons) {
            const viewport = findChild(drawer.contentItem, "drawerViewport")
            const footer = findChild(drawer.contentItem, "drawerFooter")
            const footerTop = footer.mapToItem(drawer.contentItem, 0, 0).y
            verify(footer.visible && viewport.height > 0)
            verify(viewport.mapToItem(drawer.contentItem, 0, viewport.height).y <= footerTop)
            for (const button of buttons) {
                verify(button.visible && button.enabled && button.width > 0 && button.height > 0)
                const left = button.mapToItem(drawer.contentItem, 0, 0)
                verify(left.x >= VF.Viewfinder.inset - 1 && left.x + button.width <= drawer.width - VF.Viewfinder.inset + 1)
                verify(left.y >= footerTop && left.y + button.height <= drawer.height - VF.Viewfinder.inset + 1)
            }
        }

        function test_cleanup_compact_waits_for_dry_run() {
            root.showingDownloads = true
            const drawer = findChild(downloads, "viewCleanupDrawer")
            tryCompare(Harness.cache, "cleanupReason", "")
            try {
                verify(Harness.resizeSurface(root, 640, 480))
                Harness.cache.prepareCleanup()
                compare(Harness.cache.cleanup.state, "pending")
                const confirm = findChild(drawer.contentItem, "viewConfirmCleanup")
                const dismiss = findChild(drawer.contentItem, "viewDismissCleanup")
                verify(!confirm.visible && !confirm.enabled)
                tryCompare(drawer, "opened", true)
                compare(drawer.height, 480)
                verify(drawer.width > 0 && drawer.width <= 640)
                tryVerify(() => Harness.cache.cleanup.canConfirm)
                // The confirm button enters the footer layout on this reply.
                verify(waitForPolish(root.Window.window))
                const heading = findChild(drawer.contentItem, "viewCleanupHeading")
                const policy = findChild(drawer.contentItem, "viewCleanupPolicy")
                compare(heading.text, "0 videos, 0 bytes")
                verify(heading.visible && !heading.truncated && policy.visible && !policy.truncated)
                const viewport = findChild(drawer.contentItem, "drawerViewport")
                for (const item of [heading, policy]) {
                    const bounds = item.mapToItem(viewport, 0, 0)
                    verify(bounds.y >= 0 && bounds.y + item.height <= viewport.height)
                }
                verifyFooter(drawer, [dismiss, confirm])
                mouseClick(confirm)
                tryVerify(() => Harness.cache.cleanup.state === "result")
                compare(heading.text, "Removed 0 videos, 0 bytes")
                verify(!confirm.visible && !confirm.enabled)
                compare(dismiss.text, "Done")
                mouseClick(dismiss)
                tryCompare(drawer, "opened", false)
            } finally {
                Harness.cache.dismissCleanup()
                tryCompare(drawer, "visible", false)
                verify(Harness.resizeSurface(root, 816, 760))
                Harness.releaseSurface(root)
                verify(waitForPolish(root.Window.window))
            }
        }

        function test_drawer_footer_stays_accessible_when_body_scrolls() {
            try {
                verify(Harness.resizeSurface(root, 640, 480))
                overflowingDrawer.open()
                tryCompare(overflowingDrawer, "opened", true)
                const viewport = findChild(overflowingDrawer.contentItem, "drawerViewport")
                const flick = viewport.contentItem
                const done = findChild(overflowingDrawer.contentItem, "longListDone")
                tryVerify(() => flick.contentHeight > flick.height)
                verifyFooter(overflowingDrawer, [done])
                const before = done.mapToItem(overflowingDrawer.contentItem, 0, 0)
                flick.contentY = flick.contentHeight - flick.height
                tryCompare(flick, "atYEnd", true)
                compare(done.mapToItem(overflowingDrawer.contentItem, 0, 0), before)
                mouseClick(done)
                tryCompare(overflowingDrawer, "opened", false)
            } finally {
                overflowingDrawer.close()
                tryCompare(overflowingDrawer, "visible", false)
                verify(Harness.resizeSurface(root, 816, 760))
                Harness.releaseSurface(root)
                verify(waitForPolish(root.Window.window))
            }
        }

        function test_source_add_and_change_interval() {
            root.showingDownloads = false
            Harness.externalEdit("sources", "[]")
            tryCompare(Harness.sources.rows, "length", 0)
            const add = findChild(sources, "viewAddSource")
            verify(waitForPolish(root.Window.window))
            tryVerify(() => add.visible && add.enabled && add.width > 0 && add.height > 0)
            mouseClick(add)
            const drawer = findChild(sources, "viewSourceDrawer")
            tryCompare(drawer, "opened", true)
            verify(!findChild(drawer.contentItem, "drawerFooter").visible)
            // The page and drawer use the real transactional controller.
            Harness.sources.field("name", "Viewfinder fixture")
            Harness.sources.field("source", "https://example.invalid/fixture.json")
            tryCompare(findChild(drawer.contentItem, "viewSourceName"), "text", "Viewfinder fixture")
            Harness.sources.save()
            tryCompare(drawer, "opened", false)
            tryVerify(() => Harness.sources.rows.length === 1)
            compare(Harness.saved("sources")[0].name, "Viewfinder fixture")
            Harness.sources.begin(Harness.sources.rows[0].id)
            tryCompare(drawer, "opened", true)
            Harness.sources.removeDraft()
            tryCompare(drawer, "opened", false)
            tryVerify(() => Harness.sources.rows.length === 0)
            compare(Harness.saved("sources").length, 0)
            root.showingDownloads = true
            const interval = findChild(downloads, "acquisition.checkIntervalSeconds")
            Harness.externalEdit("acquisition.checkIntervalSeconds", "3600")
            // The default already selects index 0. Observe the explicit value
            // reaching the controller before sending an edit with its revision.
            tryVerify(() => !Harness.controls["acquisition.checkIntervalSeconds"].inherited)
            tryCompare(interval, "currentIndex", 0)
            interval.forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Right)
            tryCompare(interval, "currentIndex", 1)
            tryVerify(() => Harness.saved("acquisition.checkIntervalSeconds") === 21600)
        }
    }
}
