import QtQuick
import QtTest
import AerialLock.SettingsTest
import "../qml" as UI
import "../qml/Controls" as VF

TestCase {
    id: test
    name: "SettingsComponentBoundaries"
    width: 920
    height: 760
    visible: true
    when: windowShown

    UI.ViewLockScreen {
        id: lock
        anchors.fill: parent
        visible: false
        live: false
        controller: Harness
    }
    VF.Drawer {
        id: dialog
        parent: test
        title: "Boundary probe"
        Item { implicitHeight: 100; implicitWidth: 300 }
    }
    UI.ViewAbout {
        id: about
        anchors.fill: parent
        visible: false
        controller: Harness
    }
    SignalSpy { id: trayIntent; target: Harness; signalName: "trayChangeRequested" }

    function test_livePreviewFileChangesAndErrors() {
        lock.visible = true;
        const hero = findChild(lock, "lockLivePreview")
        function tile(name) {
            const owner = findChild(lock, "viewTheme_" + name)
            return owner ? findChild(owner, "themeLiveThumbnail") : null
        }
        function matches(preview, color) {
            const theme = preview?.loadedScene?.loadedTheme
            return !!preview?.ready && theme?.objectName === "liveUserFixture" && Qt.colorEqual(theme.color, color)
        }
        try {
            verify(waitForPolish(test.Window.window));
            tryCompare(hero, "ready", true);
            Harness.writePreviewTheme("Macintosh.qml", "#ff0000")
            tryVerify(() => matches(hero, "#ff0000") && matches(tile("Macintosh.qml"), "#ff0000"))
            const frozen = lock.sampleTime.getTime()
            for (const mode of ["syntax", "runtime"]) {
                Harness.writePreviewTheme("Macintosh.qml", mode)
                tryVerify(() => hero.error.length > 0 && !hero.ready && tile("Macintosh.qml")?.error === hero.error)
                compare(findChild(hero, "themePreviewErrorTitle").text, "Macintosh")
                if (mode === "runtime") verify(hero.error.includes("Theme fixture runtime"))
                verify(tile("Clockwork.qml").ready)
                Harness.writePreviewTheme("Macintosh.qml", "#0000ff")
                tryVerify(() => matches(hero, "#0000ff") && matches(tile("Macintosh.qml"), "#0000ff"))
                compare(hero.error, "")
                compare(lock.sampleTime.getTime(), frozen)
            }
            Harness.writePreviewTheme("Custom.qml", "#008000")
            tryVerify(() => matches(tile("Custom.qml"), "#008000"))
            Harness.edit("theme", "Custom.qml")
            tryVerify(() => matches(hero, "#008000"))
        } finally {
            Harness.edit("theme", "Macintosh.qml")
            Harness.writePreviewTheme("Macintosh.qml", "")
            Harness.writePreviewTheme("Custom.qml", "")
            lock.visible = false
        }
    }
    UI.ViewOverview { id: trayOverview; anchors.fill: parent; visible: false; controller: Harness }
    function test_overviewTrayIntentAndNoHost() {
        tryCompare(dialog, "visible", false);
        trayOverview.visible = true;
        const toggle = findChild(trayOverview, "overview-tray");
        trayOverview.openAppPanel();
        try {
            for (const state of [[false, false, false], [true, false, false], [true, true, false], [false, true, false], [false, false, true]]) {
                Harness.configureTray(...state);
                compare(toggle.enabled, state.some(on => on));
                if (!toggle.enabled) continue;
                tryVerify(() => {
                    trayOverview.openAppPanel();
                    const point = toggle.mapToItem(test, 0, toggle.height / 2);
                    return point.y >= 0 && point.y < test.height;
                });
                trayIntent.clear(); mouseClick(toggle);
                tryCompare(trayIntent, "count", 1);
                compare(trayIntent.signalArguments[0][0], !(state[1] || state[2]));
            }
        } finally { Harness.configureTray(false, false); trayOverview.visible = false; }
    }
    function test_dialogSilhouette() {
        dialog.open();
        try {
            tryCompare(dialog, "opened", true);
            tryCompare(dialog, "activeFocus", true);
            verify(waitForPolish(test.Window.window));
            const item = dialog.background;
            const header = findChild(dialog.contentItem, "drawerHeader");
            verify(header !== null);
            const origin = header.mapToItem(item, 0, 0);
            const farEdge = item.width - origin.x - header.width;
            verify(origin.x >= 0 && farEdge >= 0, "header must not spill beyond either background edge");
            verify(Math.abs(origin.x - farEdge) <= 1, "left and right header seams must be symmetric to one pixel");
            verify(origin.y >= 0 && origin.y <= item.border.width, "header must begin at the inner top seam");
            verify(origin.x <= item.border.width && farEdge <= item.border.width, "header spans the drawer within its border");
            const colors = Harness.pixels(item, [{ x: 2, y: 2 }, { x: -2, y: 2 }, { x: item.width - 3, y: 2 },
                { x: item.width / 2, y: 2 }, { x: item.width / 2, y: header.height + 4 }]);
            compare(colors[0], colors[3], "header paints to the left inside edge");
            compare(colors[2], colors[3], "header paints to the right inside edge");
            verify(!Qt.colorEqual(colors[1], colors[3]), "header does not paint beyond the drawer edge");
            verify(!Qt.colorEqual(colors[4], colors[3]), "drawer header is distinct from the body");
        } finally { dialog.close(); }
    }
}
