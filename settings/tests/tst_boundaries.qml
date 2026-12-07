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

    function test_previewReplacementAndDecodeSize() {
        lock.visible = true;
        try {
            verify(waitForPolish(test.Window.window));
            const findTile = () => findChild(lock, "viewTheme_Macintosh.qml");
            verify(findTile() !== null);
            const hero = findChild(lock, "lockLivePreview");
            tryCompare(hero, "ready", true);
            tryCompare(findChild(findTile(), "themeLiveThumbnail"), "ready", true);
            compare(String(Harness.themes.rows[0].preview), "");
            const red = Harness.replacePreview("#ff0000"); Harness.retry();
            tryVerify(() => Harness.themes.rows[0].user);
            tryCompare(hero, "loadedScene", null);
            verify(!Harness.themePreview("Macintosh.qml", new Date()).sceneUrl);
            function checkPreview(thumbnail, expected, color) {
                // The catalogue can replace the delegate when the row changes
                // from bundled to a user override. Follow the selected row.
                const picture = () => findChild(thumbnail(), "themePreviewImage");
                tryVerify(() => String(picture()?.source) === expected, 5000, "expected the replacement preview URL");
                tryCompare(picture(), "status", Image.Ready);
                const body = thumbnail();
                const image = picture();
                verify(image.sourceSize.width > 0 && image.sourceSize.height > 0);
                verify(image.implicitWidth <= image.sourceSize.width && image.implicitHeight <= image.sourceSize.height);
                compare(image.sourceSize.width, Math.ceil(body.width * body.Screen.devicePixelRatio));
                tryVerify(() => Qt.colorEqual(Harness.pixels(body, [{ x: body.width / 2, y: body.height / 2 }])[0], color));
            }
            const thumbnail = () => findChild(findTile(), "themeThumbnail");
            const heroStill = () => findChild(lock, "themeThumbnail");
            checkPreview(thumbnail, red, "#ff0000");
            checkPreview(heroStill, red, "#ff0000");
            verify(!findChild(findTile(), "themeLiveThumbnail").loadedScene);
            lock.live = true;
            const blue = Harness.replacePreview("#0000ff");
            verify(blue !== red);
            checkPreview(thumbnail, blue, "#0000ff");
            checkPreview(heroStill, blue, "#0000ff");
        } finally { Harness.replacePreview(""); Harness.retry(); lock.live = false; lock.visible = false; }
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
