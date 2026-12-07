import QtQuick
import QtQuick.Layouts
import QtTest
import AerialLock.Settings
import AerialLock.SettingsTest
import "../qml" as UI
import "../qml/Controls" as VF

TestCase {
    id: test
    name: "RevampSources"
    width: 920
    height: 760
    visible: true
    when: windowShown

    readonly property var originals: [
        { id: "one", name: "One <plain>", type: "folder", source: "/home/tester/Videos/one", enabled: false, future: { kept: 17 } },
        { id: "two", name: "Two", type: "file", source: "/home/tester/Videos/two.mp4" },
        { id: "three", name: "Three", type: "community", source: "http://127.0.0.1:1/pack.json", maxResolution: 1080 }
    ]
    readonly property var referenceSources: [
        { id: "apple", name: "Apple TV", type: "apple", source: "http://127.0.0.1:1/apple.json" },
        { id: "community", name: "Community 2026", type: "community", source: "http://127.0.0.1:1/community.json" },
        { id: "folder", name: "My videos", type: "folder", source: "/home/alex/Videos/Aerial footage/Iceland 2025" },
        { id: "drone", name: "Drone flights", type: "community", source: "http://127.0.0.1:1/drone.json" }
    ]
    property var drawer: null

    Rectangle {
        id: shell
        anchors.fill: parent
        color: VF.Viewfinder.bg
        RowLayout {
            anchors.fill: parent
            spacing: 0
            VF.Rail {
                id: rail
                Layout.fillHeight: true
                compact: shell.width < VF.Viewfinder.compactWidth
                currentPage: SettingsController.SourcesPage
                logo: Qt.resolvedUrl("../assets/icons/64.png")
                pages: [
                    { index: SettingsController.OverviewPage, key: "overview", title: "Overview", glyph: "house" },
                    { index: SettingsController.SourcesPage, key: "sources", title: "Sources", glyph: "layers" },
                    { index: SettingsController.DownloadsPage, key: "downloads", title: "Downloads", glyph: "download" },
                    { index: SettingsController.LockPage, key: "lock", title: "Lock screen", glyph: "lock" },
                    { index: SettingsController.ActivityPage, key: "activity", title: "Activity", glyph: "history" },
                    { index: SettingsController.AboutPage, key: "about", title: "About", glyph: "info" }
                ]
            }
            UI.ViewSources {
                id: page
                Layout.fillWidth: true
                Layout.fillHeight: true
                compact: rail.compact
                controller: Harness
            }
        }
    }

    UI.ViewSourceSwitch {
        id: isolatedSwitch
        x: 237; y: 350; z: 1
        applied: false
        visible: false
    }
    SignalSpy { id: toggleIntent; target: isolatedSwitch; signalName: "toggleRequested" }
    SignalSpy { id: chooseIntent; target: test.drawer; signalName: "choosePathRequested" }

    function resize(w, h) {
        test.width = w; test.height = h;
        verify(Harness.resizeSurface(shell, w, h));
    }
    function settled() { tryVerify(() => !Harness.sources.busy); verify(waitForPolish(test.Window.window)); }
    function row(id) { return findChild(page, id); }
    function action(id, name) { return findChild(row(id), name); }
    function grip(id) { return action(id, "viewSourceGrip_" + id); }
    function focusGrip(id) {
        const item = grip(id);
        item.forceActiveFocus(Qt.TabFocusReason);
        tryCompare(item, "activeFocus", true);
        return item;
    }
    function field(name) { return findChild(drawer.contentItem, name); }
    function drawerViewport(): Flickable {
        const scroll = findChild(drawer.contentItem, "drawerViewport");
        verify(scroll !== null, "shared Drawer viewport is present");
        const viewport = scroll.contentItem as Flickable;
        verify(viewport !== null, "shared Drawer viewport scrolls");
        return viewport;
    }
    function scrollDrawerToEnd() {
        verify(waitForPolish(test.Window.window));
        const viewport = drawerViewport();
        viewport.contentY = viewport.originY + Math.max(0, viewport.contentHeight - viewport.height);
        verify(waitForPolish(test.Window.window));
    }
    function edit(id) {
        mouseClick(action(id, "viewSourceTitle"));
        tryCompare(drawer, "opened", true);
    }
    function referenceRows() {
        Harness.externalEdit("sources", JSON.stringify(referenceSources));
        tryVerify(() => Harness.sources.rows.length === 4 && Harness.sources.rows[0].id === "apple");
        tryCompare(Harness.sources, "checkReason", "");
        // Exercise the real failure projection using a closed loopback port.
        // No public catalogue is contacted by these fixture rows.
        Harness.sources.retry("drone");
        tryVerify(() => row("drone").sourceRow.canRetry);
        settled();
    }

    function initTestCase() {
        drawer = findChild(page, "viewSourceDrawer");
        verify(drawer !== null);
    }
    function init() {
        resize(920, 760); verify(Harness.appearance(false));
        Harness.externalEdit("sources", JSON.stringify(originals));
        tryVerify(() => Harness.sources.rows.length === 3 && Harness.sources.rows[0].id === "one");
        settled();
        const viewport = page.contentItem as Flickable;
        verify(viewport !== null);
        viewport.contentY = viewport.originY;
    }
    function cleanup() {
        isolatedSwitch.visible = false;
        settled(); Harness.sources.dismiss();
        tryCompare(drawer, "visible", false);
        Harness.externalEdit("sources", "[]");
        tryVerify(() => Harness.sources.rows.length === 0);
    }
    function cleanupTestCase() { Harness.releaseSurface(shell); }

    function test_keyboardMovesKeepDelegateAndFocus() {
        const first = row("one"), handle = focusGrip("one");
        compare(first.sourceRow.canMoveUp, false);
        keyClick(Qt.Key_Up);
        compare(Harness.saved("sources")[0].id, "one");
        keyClick(Qt.Key_Down);
        settled(); tryVerify(() => Harness.sources.rows[1].id === "one");
        compare(Harness.saved("sources")[1].id, "one");
        compare(row("one"), first); tryCompare(handle, "activeFocus", true);
        compare(Harness.saved("sources")[1].future.kept, 17);
        compare(Harness.saved("sources")[1].enabled, false);
        keyClick(Qt.Key_Up);
        settled(); compare(Harness.saved("sources")[0].id, "one");
        compare(row("one"), first); tryCompare(handle, "activeFocus", true);
        focusGrip("three"); compare(row("three").sourceRow.canMoveDown, false);
        keyClick(Qt.Key_Down);
        compare(Harness.saved("sources")[2].id, "three");
    }
    function test_cliUpdatesKeepReorderFocusAndRejectStaleMove() {
        const second = row("two"), handle = focusGrip("two");
        Harness.externalEdit("sources", JSON.stringify([originals[2], originals[0], originals[1]]));
        tryVerify(() => Harness.sources.rows[0].id === "three");
        compare(row("two"), second); compare(handle.activeFocus, true);
        verify(second.sourceRow.canMoveUp);
        keyClick(Qt.Key_Up);
        settled(); tryVerify(() => action("two", "viewSourceEditStatus").text.includes("Changed elsewhere"));
        compare(Harness.saved("sources")[0].id, "three");
        compare(Harness.saved("sources")[2].id, "two");
    }
    function test_dragAndToggleRoundTrip() {
        const second = row("two"), first = row("one"), handle = grip("two");
        const drop = first.mapToItem(test, first.width - 24, first.height / 3);
        mousePress(handle, handle.width / 2, handle.height / 2);
        mouseMove(test, drop.x, drop.y);
        tryCompare(findChild(handle, "viewSourceDrag"), "active", true);
        mouseRelease(test, drop.x, drop.y);
        tryVerify(() => Harness.sources.rows[0].id === "two"); settled();
        compare(Harness.saved("sources")[0].id, "two"); compare(row("two"), second);
        const toggle = action("two", "viewSourceToggle");
        mouseClick(toggle);
        tryVerify(() => !Harness.sources.rows[0].enabled); settled();
        compare(Harness.saved("sources")[0].enabled, false);
        compare(toggle.checked, false);
        compare(drawer.visible, false);
    }
    function test_rejectedToggleStillShowsAppliedValue() {
        const toggle = isolatedSwitch;
        toggle.visible = true;
        verify(toggle.visible); verify(toggleIntent.valid); toggleIntent.clear();
        verify(waitForPolish(test.Window.window));
        mouseClick(toggle);
        compare(toggleIntent.count, 1); compare(toggleIntent.signalArguments[0][0], true);
        compare(toggle.checked, toggle.applied, "A rejected or pending intent is not an applied value");
    }
    function test_dragCancellationDoesNotWrite() {
        const second = row("two"), first = row("one"), handle = grip("two");
        const before = JSON.stringify(Harness.saved("sources"));
        const drag = findChild(handle, "viewSourceDrag");
        Harness.observeTouch(second);
        const sequence = touchEvent(test);
        sequence.press(0, handle, handle.width / 2, handle.height / 2).commit();
        sequence.move(0, handle, handle.width / 2, handle.height + 20).commit();
        sequence.move(0, first, first.width - 24, first.height / 3).commit();
        tryCompare(drag, "active", true);
        Harness.cancelTouch(second);
        sequence.release(0, first, first.width - 24, first.height / 3).commit();
        tryCompare(drag, "active", false);
        settled(); compare(JSON.stringify(Harness.saved("sources")), before);
    }
    function test_nativeSourceArtwork() {
        if (!Harness.nativeRendering(shell)) return;
        referenceRows();
        test.Window.window.update(); verify(waitForRendering(shell));
        for (const item of referenceSources) {
            tryVerify(() => Harness.inkPixels(Harness.iconIn(action(item.id, "viewSourceKind"))) > 8, 2000, item.id + " kind icon renders");
            tryVerify(() => Harness.inkPixels(Harness.iconIn(grip(item.id))) > 3, 2000, item.id + " grip renders");
        }
        tryVerify(() => Harness.inkPixels(Harness.iconIn(action("drone", "viewSourceRetry"))) > 3, 2000, "Retry icon renders");
        tryVerify(() => Harness.inkPixels(Harness.iconIn(findChild(page, "viewAddSource"))) > 4, 2000, "Add icon renders");
        edit("community"); scrollDrawerToEnd();
        tryVerify(() => Harness.inkPixels(Harness.iconIn(field("viewCheckSource"))) > 3, 2000, "Check now icon renders");
    }
    function test_sourceCopyIsNotElidedExceptPaths() {
        referenceRows();
        for (const size of [{ w: 920, h: 760 }, { w: 640, h: 480 }]) {
            resize(size.w, size.h); verify(waitForPolish(test.Window.window));
            for (const item of referenceSources) {
                const title = action(item.id, "viewSourceTitle"), detail = action(item.id, "viewSourceDetail");
                compare(title.truncated, false, `${item.id} name is complete at ${size.w}: label ${title.width}/${title.implicitWidth}, row ${row(item.id).width}`);
                compare(title.lineCount, 1);
                compare(detail.lineCount, 1);
                if (item.id !== "folder") compare(detail.truncated, false, item.id + " detail is complete");
            }
        }
    }
    function test_dialogCustomQualityValidationAndPending() {
        edit("three");
        Harness.sources.field("maxResolution", 1440);
        const quality = field("viewSourceQuality");
        compare(quality.currentValue, 1440); compare(quality.choices[quality.currentIndex], "1440p"); compare(quality.inherited, false);
        Harness.sources.field("name", "");
        scrollDrawerToEnd(); mouseClick(field("viewSaveSource"));
        verify(Harness.sources.sheetOpen); verify(drawer.visible); verify(Harness.sources.draft.error.length > 0);
        compare(field("viewSourceError").text, Harness.sources.draft.error);
        Harness.sources.field("name", "Edited <plain>");
        Harness.sources.field("maxResolution", 1080);
        scrollDrawerToEnd();
        mouseClick(field("viewSaveSource")); verify(Harness.sources.busy);
        verify(!drawer.enabled); keyClick(Qt.Key_Escape); verify(drawer.visible);
        settled(); tryCompare(drawer, "visible", false);
        compare(Harness.saved("sources")[2].name, "Edited <plain>");
        compare(Harness.saved("sources")[2].maxResolution, 1080);
        mouseClick(findChild(page, "viewAddSource")); tryCompare(drawer, "opened", true);
        compare(field("viewSourceQuality").inherited, true);
        compare(field("viewSourceQuality").enabled, true);
        compare(field("viewSaveSource").text, "Add source");
        compare(field("viewSaveSource").kind, "primary");
        compare(field("viewCancelSource").kind, "secondary");
        verify(field("viewSourceApple").visible);
        keyClick(Qt.Key_Escape); tryCompare(drawer, "visible", false);
    }
    function test_dialogChooserAndOwnerLossKeepDraft() {
        Harness.sources.begin(""); tryCompare(drawer, "opened", true);
        mouseClick(field("viewSourceTypeFolder"));
        chooseIntent.clear(); mouseClick(field("viewChooseSourcePath"));
        compare(chooseIntent.count, 1);
        tryVerify(() => Harness.portal.error.length > 0);
        Harness.sources.field("name", "Keep my draft");
        Harness.sources.field("source", Harness.fixtureDirectory);
        Harness.stopService();
        try {
            tryCompare(Harness, "reconnecting", true);
            compare(Harness.panel, "settings");
            compare(Harness.sources.draft.name, "Keep my draft"); compare(drawer.visible, true);
            Harness.sources.save();
            verify(Harness.sources.draft.pending); verify(drawer.visible);
            compare(field("viewSourceName").text, "Keep my draft");
        } finally { Harness.startService(); }
        tryCompare(Harness, "reconnecting", false);
        tryCompare(drawer, "visible", false);
        compare(Harness.saved("sources")[3].name, "Keep my draft");
        compare(Harness.saved("sources")[3].source, Harness.fixtureDirectory);
    }
    function test_conflictingSaveKeepsDraftAndGuardsMalformedConfig() {
        Harness.sources.begin(""); tryCompare(drawer, "opened", true);
        const name = field("viewSourceName");
        mouseClick(name); keyClick(Qt.Key_A); keyClick(Qt.Key_B); keyClick(Qt.Key_C);
        compare(Harness.sources.draft.name, "abc");
        compare(field("viewSourceFormat").Accessible.name, "Format");
        compare(field("viewSourceQuality").Accessible.name, "Highest quality");
        Harness.sources.field("source", "https://example.org/list.json");
        let broken = false;
        try {
            Harness.externalEdit("sources", JSON.stringify([originals[2], originals[1], originals[0]]));
            tryVerify(() => Harness.sources.rows[0].id === "three");
            Harness.sources.save();
            settled(); verify(drawer.visible && Harness.sources.draft.error.length > 0);
            compare(Harness.saved("sources")[0].id, "three");
            for (const item of ["viewSourceName", "viewSourceAddress", "viewSourceFormat", "viewSourceQuality"])
                verify(field(item).enabled, item);
            Harness.breakConfig(); broken = true;
            tryCompare(Harness, "panel", "diagnostic");
            compare(name.text, "abc"); verify(drawer.visible); verify(Harness.brokenBytesUnchanged());
        } finally {
            if (broken) Harness.repairConfig();
            tryCompare(Harness, "panel", "settings");
            keyClick(Qt.Key_Escape); tryCompare(drawer, "visible", false);
        }
    }

    function drawerGeometry() {
        verify(waitForPolish(test.Window.window));
        const inset = VF.Viewfinder.inset;
        const origin = drawer.contentItem.mapToItem(test, 0, 0);
        const frame = drawer.background;
        const outer = frame.mapToItem(test, 0, 0);
        verify(outer.x >= inset, "drawer leaves a leading gutter");
        fuzzyCompare(outer.x + frame.width, test.width, 0.1, "drawer docks at the right edge");
        fuzzyCompare(outer.y, 0, 0.1, "drawer starts at the top edge");
        fuzzyCompare(outer.y + frame.height, test.height, 0.1, "drawer fits the window height");
        const title = field("drawerTitle"), name = field("viewSourceName");
        verify(title !== null, "shared Drawer title is present");
        fuzzyCompare(title.mapToItem(test, 0, 0).x, origin.x + inset, 0.1);
        fuzzyCompare(title.mapToItem(test, 0, 0).x, name.mapToItem(test, 0, 0).x, 0.1);
        fuzzyCompare(name.mapToItem(test, name.width, 0).x, test.width - inset, 1);
    }
    function frame(name) {
        test.Window.window.update(); verify(waitForRendering(shell));
        verify(Harness.capture(shell, name));
        if (!drawer.visible) compare(Harness.viewfinderEdgeViolation(shell, rail.width, VF.Viewfinder.inset, true, true), "");
    }
    function test_visualMockFrames() {
        referenceRows();
        for (const dark of [false, true]) {
            verify(Harness.appearance(dark));
            for (const size of [{ w: 920, h: 760, name: "reference" }, { w: 640, h: 480, name: "minimum" }]) {
                resize(size.w, size.h); verify(waitForPolish(test.Window.window));
                const prefix = "sources-" + size.name + "-" + (dark ? "dark" : "light");
                frame(prefix);
                edit("community"); drawerGeometry(); frame(prefix + "-edit");
                keyClick(Qt.Key_Escape); tryCompare(drawer, "visible", false);
                mouseClick(findChild(page, "viewAddSource")); tryCompare(drawer, "opened", true);
                Harness.sources.field("name", "Drone flights");
                Harness.sources.field("source", "https://example.org/drones/manifest.json");
                drawerGeometry();
                const button = field("viewSaveSource");
                verify(button.width >= button.implicitWidth);
                frame(prefix + "-add");
                const viewport = drawerViewport();
                if (viewport.contentHeight > viewport.height) {
                    scrollDrawerToEnd();
                    tryCompare(viewport, "atYEnd", true);
                    frame(prefix + "-add-end");
                }
                mouseClick(field("viewCancelSource")); tryCompare(drawer, "visible", false);
            }
        }
    }
}
