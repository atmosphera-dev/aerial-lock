import QtQuick
import QtQuick.Layouts
import QtTest
import AerialLock.Settings
import AerialLock.SettingsTest
import "../qml" as UI
import "../qml/Controls" as VF

TestCase {
    id: test
    name: "SettingsDownloadsLockRevamp"
    width: 920
    height: 760
    visible: true
    when: windowShown
    property int page: SettingsController.DownloadsPage

    Rectangle {
        id: surface
        anchors.fill: parent
        color: VF.Viewfinder.bg
        RowLayout {
            anchors.fill: parent
            spacing: 0
            VF.Rail {
                id: rail
                Layout.fillHeight: true
                logo: Qt.resolvedUrl("../assets/icons/64.png")
                pages: [{index: SettingsController.OverviewPage, key: "overview", title: "Overview", glyph: "house"},
                    {index: SettingsController.SourcesPage, key: "sources", title: "Sources", glyph: "layers"},
                    {index: SettingsController.DownloadsPage, key: "downloads", title: "Downloads", glyph: "download"},
                    {index: SettingsController.LockPage, key: "lock", title: "Lock screen", glyph: "lock"},
                    {index: SettingsController.ActivityPage, key: "activity", title: "Activity", glyph: "history"},
                    {index: SettingsController.AboutPage, key: "about", title: "About", glyph: "info"}]
                currentPage: test.page
            }
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                UI.ViewDownloads { id: downloads; anchors.fill: parent; visible: test.page === SettingsController.DownloadsPage; controller: Harness; compact: false }
                UI.ViewLockScreen { id: lock; anchors.fill: parent; visible: test.page === SettingsController.LockPage; controller: Harness; compact: false }
            }
        }
    }
    Component { id: mainWindow; UI.Main { controller: Harness } }
    Component { id: thumbnailFixture; Binding { property: "fixture" } }

    function init() {
        verify(Harness.appearance(false));
        page = SettingsController.DownloadsPage;
        downloads.contentItem.contentY = 0;
        lock.contentItem.contentY = 0;
        verify(Harness.resizeSurface(surface, 920, 760));
        verify(waitForPolish(test.Window.window));
    }
    function cleanupTestCase() { Harness.releaseSurface(surface); }
    function cleanup() {
        tryVerify(() => !Harness.monitorSleep.checking);
        Harness.resetMonitorSleepFixture();
        tryVerify(() => !Harness.monitorSleep.checking);
    }
    function edit(key, value) {
        const descriptor = key === "acquisition.automatic.enabled" ? "automatic" : key;
        // Equality to a default does not prove the external override arrived.
        if (JSON.stringify(Harness.controls[descriptor].value) === JSON.stringify(value)
            && JSON.stringify(Harness.saved(key)) === JSON.stringify(value)) return;
        Harness.externalEdit(key, JSON.stringify(value));
        tryVerify(() => JSON.stringify(Harness.controls[descriptor].value) === JSON.stringify(value)
            && !Harness.controls[descriptor].inherited, 3000, key);
    }
    function saved(key, value) {
        tryVerify(() => !Harness.controls[key].pending);
        compare(Harness.controls[key].error, "", key);
        compare(JSON.stringify(Harness.saved(key)), JSON.stringify(value), key);
    }
    function named(scope, name) {
        const item = findChild(scope, name);
        verify(item, name);
        return item;
    }
    function descendant(scope, predicate) {
        for (const child of scope.children) {
            if (predicate(child)) return child;
            const match = descendant(child, predicate);
            if (match) return match;
        }
        return null;
    }
    function scroll(view, where) {
        const flick = view.contentItem;
        flick.contentY = Math.max(0, flick.contentHeight - flick.height) * where;
        verify(waitForPolish(view.Window.window));
    }
    function reveal(view, item) {
        const flick = view.contentItem;
        verify(waitForPolish(view.Window.window));
        const center = item.mapToItem(flick.contentItem, item.width / 2, item.height / 2);
        flick.contentY = Math.max(0, Math.min(center.y - flick.height / 2, flick.contentHeight - flick.height));
        verify(waitForPolish(view.Window.window));
        const p = item.mapToItem(flick, item.width / 2, item.height / 2);
        verify(item.visible && p.y >= 0 && p.y < flick.height, item.objectName || item.text);
    }
    function click(view, item) { reveal(view, item); mouseClick(item); }
    function dialChoice(dial, index) {
        const item = descendant(dial, c => c.selected !== undefined && c.text === dial.choices[index]);
        verify(item, dial.choices[index]);
        return item;
    }
    function choose(view, dial, index) { click(view, dialChoice(dial, index)); }
    function toggle(row) {
        const item = descendant(row, c => c.checkable && c.indicator);
        verify(item, row.title);
        return item;
    }
    function rulerClick(view, ruler, index) {
        reveal(view, ruler);
        // Use the rendered track's endpoints, not the slider's raw width.
        const x = ruler.leftPadding + ruler.availableWidth * index / ruler.to;
        mouseClick(ruler, x, ruler.height / 2);
    }
    function test_optionProjection() {
        const key = "acquisition.automatic.allowedResolutions";
        edit(key, [2160]);
        const choices = downloads.options(key, ["1080p", "1080p and 4K"], "Custom: [2160]");
        compare(choices.map(choice => choice.label), ["Custom: [2160]", "1080p", "1080p and 4K"]);
        compare(choices.map(choice => choice.token), ["[2160]", "[1080]", "[1080,2160]"]);
        edit(key, [1080]);
        const known = downloads.options(key, ["1080p", "1080p and 4K"], "");
        compare(known.map(choice => choice.label), ["1080p", "1080p and 4K"]);
        compare(known.map(choice => choice.token), ["[1080]", "[1080,2160]"]);
    }
    function test_customValuesAndGroups() {
        const interval = "acquisition.checkIntervalSeconds", quality = "acquisition.automatic.allowedResolutions";
        const cellular = "acquisition.automatic.connectionTypes.cellular", power = "acquisition.automatic.power.unknown";
        edit(interval, 7200); edit(quality, [2160]); edit(cellular, false); edit(power, false);
        const intervalDial = named(downloads, interval);
        compare(intervalDial.currentIndex, 0);
        verify(dialChoice(intervalDial, 0).text.startsWith("Custom:"));
        compare(Array.from(intervalDial.choices).slice(1), ["1 h", "6 h", "24 h"]);
        const qualityDial = named(downloads, quality), qualityCustom = named(downloads, quality + "Custom");
        verify(qualityDial.visible && qualityCustom.visible);
        compare(qualityDial.currentIndex, -1);
        compare(Array.from(qualityDial.choices), ["1080p", "1080p and 4K"]);
        compare(qualityCustom.text, "Custom: [2160]");
        saved(interval, 7200); saved(quality, [2160]);
        reveal(downloads, intervalDial);
        intervalDial.forceActiveFocus(Qt.TabFocusReason);
        tryCompare(intervalDial, "activeFocus", true);
        keyClick(Qt.Key_Right); saved(interval, 3600);
        keyClick(Qt.Key_Right); tryCompare(intervalDial, "currentIndex", 1); saved(interval, 21600);
        choose(downloads, qualityDial, 0); saved(quality, [1080]);
        compare(qualityDial.currentIndex, 0);
        verify(!qualityCustom.visible);
        const speed = "acquisition.downloadSpeedLimit", speedRuler = named(downloads, "viewSpeedLimit");
        edit(speed, 5);
        compare(speedRuler.value, 1);
        verify(speedRuler.stops[speedRuler.value].startsWith("5 MiB/s"));
        rulerClick(downloads, speedRuler, 4); saved(speed, 0);
        compare(speedRuler.stops[speedRuler.value], "Unlimited");
        edit(speed, 25); compare(speedRuler.stops[speedRuler.value], "25 MiB/s");
        edit(speed, 5); verify(speedRuler.stops[speedRuler.value].startsWith("5 MiB/s"));
        const mobile = named(downloads, cellular), unknown = named(downloads, power);
        compare(mobile.title, "Mobile broadband");
        compare(unknown.title, "Unknown");
        click(downloads, toggle(mobile)); saved(cellular, true);
        click(downloads, toggle(unknown)); saved(power, true);
        edit(cellular, false); tryCompare(mobile, "checked", false);
        edit(power, false); tryCompare(unknown, "checked", false);
        compare(named(downloads, "automatic").title, "Automatic downloads");
    }
    function clickDrawer(drawer, button) {
        tryVerify(() => {
            const p = button.mapToItem(drawer.contentItem, 0, 0);
            return button.visible && button.enabled && button.width > 0 && button.height > 0
                && p.x >= -1 && p.y >= -1 && p.x + button.width <= drawer.width + 1
                && p.y + button.height <= drawer.height + 1;
        });
        mouseClick(button);
    }
    function test_storageCleanupConfirmation() {
        const key = "cache.maxBytes", limit = named(downloads, "viewStorageLimit");
        edit("formats.region", "en_US"); edit("formats.sizes", "decimal");
        edit(key, 3100000000);
        const custom = named(downloads, "viewStorageCustom");
        verify(custom.visible);
        compare(custom.text, "Custom: 3.1 GB");
        const presets = ["2.0 GB", "5.0 GB", "10.0 GB", "20.0 GB", "50.0 GB", "100.0 GB", "200.0 GB", "500.0 GB", "1 TB"];
        compare(Array.from(limit.stops), presets.concat("Custom"));
        saved(key, 3100000000);
        rulerClick(downloads, limit, 2); saved(key, 10000000000);
        verify(!custom.visible);
        compare(Array.from(limit.stops), presets.concat("Custom"));
        rulerClick(downloads, limit, 8); saved(key, 1000000000000);
        tryCompare(limit, "value", 8);
        const drive = Harness.viewfinder.storageDrive;
        verify(drive.driveFreeText.endsWith(" free on this drive"));
        const customLimit = named(downloads, "viewStorageDrawer");
        rulerClick(downloads, limit, 9);
        tryCompare(customLimit, "opened", true);
        keyClick(Qt.Key_Escape);
        tryCompare(customLimit, "visible", false);
        tryCompare(limit, "value", 8);
        saved(key, 1000000000000);
        click(downloads, named(downloads, "viewCustomStorage"));
        tryCompare(customLimit, "opened", true);
        const field = named(customLimit, "customStorageGb");
        const applyLimit = named(customLimit, "applyStorageLimit");
        field.text = "0";
        clickDrawer(customLimit, applyLimit);
        verify(customLimit.opened && field.error.length > 0);
        saved(key, 1000000000000);
        field.text = "300";
        clickDrawer(customLimit, applyLimit);
        tryCompare(customLimit, "visible", false);
        saved(key, 300000000000);
        tryCompare(limit, "value", 9);
        tryCompare(custom, "text", "Custom: 300.0 GB");
        const swap = named(downloads, "cache.rotationDays");
        edit("cache.rotationDays", 7); choose(downloads, swap, 2); saved("cache.rotationDays", 30);
        const drawer = named(downloads, "viewCleanupDrawer"), prepare = named(downloads, "viewPrepareCleanup");
        const apply = named(drawer, "viewConfirmCleanup"), dismiss = named(drawer, "viewDismissCleanup");
        click(downloads, prepare);
        tryCompare(drawer, "opened", true);
        tryCompare(drawer, "activeFocus", true);
        tryVerify(() => Harness.cache.cleanup.state === "confirm");
        verify(Harness.cache.cleanup.message.startsWith("Can remove "));
        const heading = named(drawer, "viewCleanupHeading");
        verify(heading.visible && !heading.truncated);
        compare(heading.text, Harness.cache.cleanup.heading);
        const viewport = named(drawer, "drawerViewport"), footer = named(drawer, "drawerFooter");
        verify(viewport.mapToItem(drawer.contentItem, 0, viewport.height).y <= footer.mapToItem(drawer.contentItem, 0, 0).y);
        keyClick(Qt.Key_Escape); tryCompare(drawer, "visible", false);
        tryVerify(() => !Harness.cache.cleanup.visible);
        compare(Harness.cache.cleanup.state, "confirm");
        click(downloads, prepare); tryCompare(drawer, "opened", true);
        tryVerify(() => Harness.cache.cleanup.state === "confirm");
        clickDrawer(drawer, apply);
        tryVerify(() => Harness.cache.cleanup.state === "result");
        verify(Harness.cache.cleanup.message.startsWith("Removed "));
        verify(heading.text.startsWith("Removed ") && !heading.truncated);
        verify(drawer.visible);
        verify(!apply.visible);
        compare(dismiss.text, "Done");
        clickDrawer(drawer, dismiss);
        tryVerify(() => !Harness.cache.cleanup.visible);
        // The model clears before the modal stops intercepting input.
        tryCompare(drawer, "visible", false);
    }
    function test_fallbackBackground() {
        page = SettingsController.LockPage;
        const key = "fallbackBackground", row = named(lock, "fallbackBackgroundRow");
        const desktop = named(lock, "chainTile_desktop"), image = named(lock, "chainTile_image");
        const color = named(lock, "chainTile_solid"), drawer = named(lock, "colorDrawer");
        Harness.externalEdit(key + ".mode", '"desktop"');
        tryCompare(desktop, "selected", true);
        tryVerify(() => desktop.Accessible.description === "Skipped: No supported wallpaper");
        Harness.externalEdit(key + ".mode", '"image"');
        Harness.externalEdit(key + ".imagePath", '"/var/empty/still.png"');
        tryCompare(image, "selected", true);
        tryVerify(() => image.Accessible.description === "Skipped: Can't read still.png");
        click(lock, named(lock, "chainAction_solid"));
        tryCompare(drawer, "opened", true);
        clickDrawer(drawer, named(drawer, "applyColor"));
        tryCompare(drawer, "visible", false);
        tryVerify(() => !Harness.controls[key].pending);
        compare(Harness.saved(key).mode, "image");
        click(lock, color);
        tryCompare(color, "selected", true);
        tryVerify(() => Harness.saved(key).mode === "solid" && desktop.enabled);
        click(lock, desktop);
        tryCompare(desktop, "selected", true);
        tryVerify(() => !Harness.controls[key].pending);
        compare(Harness.saved(key).mode, "desktop");
    }
    function test_themeAndCustomColor() {
        page = SettingsController.LockPage;
        edit("theme", "Enfield.qml"); edit("backgroundColor", "#000000");
        const mac = named(lock, "viewTheme_Macintosh.qml"), enfield = named(lock, "viewTheme_Enfield.qml");
        const thumb = named(enfield, "themeLiveThumbnail");
        reveal(lock, thumb);
        tryCompare(thumb, "visible", true);
        fuzzyCompare(thumb.height, thumb.width * 10 / 16, 1);
        verify(enfield.selected && !mac.selected);
        compare(enfield.background.border.width, 2);
        click(lock, mac);
        // The window snapshot can settle before the CLI observes the next
        // revision. Wait for both consumers, not an already-false pending bit.
        tryVerify(() => Harness.saved("theme") === "Macintosh.qml", 5000, "Macintosh selection reached the service");
        saved("theme", "Macintosh.qml");
        tryCompare(mac, "selected", true); verify(!enfield.selected);
        const option = named(lock, "chainAction_solid"), drawer = named(lock, "colorDrawer");
        const field = named(drawer, "hexField"), apply = named(drawer, "applyColor"), cancel = named(drawer, "cancelColor");
        const tones = named(drawer, "darkTones");
        const graphite = named(tones, "swatch_1"), midnight = named(tones, "swatch_3");
        const preview = named(lock, "lockLivePreview");
        Harness.externalEdit("fallbackBackground.mode", '"desktop"');
        tryCompare(named(lock, "chainTile_desktop"), "selected", true);
        click(lock, option); tryCompare(drawer, "opened", true);
        compare(tones.swatches.length, 8);
        compare(tones.selectedIndex, 0);
        clickDrawer(drawer, midnight);
        verify(midnight.selected);
        compare(field.text, "#101A33");
        clickDrawer(drawer, graphite);
        verify(graphite.selected);
        compare(field.text, "#1F2124");
        saved("backgroundColor", "#000000");
        compare(Harness.saved("fallbackBackground").mode, "desktop");
        clickDrawer(drawer, apply); tryCompare(drawer, "visible", false);
        saved("backgroundColor", "#1F2124");
        tryVerify(() => !Harness.controls.backgroundColor.pending);
        compare(Harness.saved("fallbackBackground").mode, "desktop");
        verify(Qt.colorEqual(preview.backgroundColor, "#1f2124"));
        click(lock, option); tryCompare(drawer, "opened", true);
        verify(graphite.selected);
        const editor = named(field, "fieldEditor");
        editor.forceActiveFocus(Qt.TabFocusReason);
        editor.selectAll(); for (const digit of "#A0112233") keyClick(digit); keyClick(Qt.Key_Return);
        compare(field.error, "Needs 6 hex digits"); verify(!apply.enabled);
        clickDrawer(drawer, cancel); tryCompare(drawer, "visible", false);
        saved("backgroundColor", "#1F2124"); verify(Qt.colorEqual(preview.backgroundColor, "#1F2124"));
        click(lock, option); tryCompare(drawer, "opened", true);
        verify(graphite.selected);
        editor.forceActiveFocus(Qt.TabFocusReason);
        editor.selectAll(); for (const digit of "112233") keyClick(digit);
        compare(field.text, "#112233");
        clickDrawer(drawer, apply); tryCompare(drawer, "visible", false);
        saved("backgroundColor", "#112233");
        verify(Qt.colorEqual(preview.backgroundColor, "#112233"));
        click(lock, option); tryCompare(drawer, "opened", true);
        compare(tones.selectedIndex, -1);
        compare(field.text, "#112233"); keyClick(Qt.Key_Escape); tryCompare(drawer, "visible", false);
    }
    function test_lockControlsAndConfirmation() {
        page = SettingsController.LockPage; scroll(lock, 1);
        const timeout = named(lock, "idleTimeout");
        const increase = descendant(timeout, c => c.glyph === "plus");
        verify(increase);
        edit("idle.timeoutSeconds", 300); click(lock, increase); saved("idle.timeoutSeconds", 360);
        compare(timeout.value, "6 min");
        for (const key of ["powerActions.enabled", "idle.respectInhibitors", "idle.lockOnSuspend", "idle.logindLockUnlock"]) {
            const row = named(lock, key);
            const before = Harness.controls[key].on;
            click(lock, toggle(row)); saved(key, !before);
        }
        verify(named(lock, "idleNotice").visible);
        // Native installed-unit tests launch the flow against an owned no-lock
        // unit. This portable probe exercises only the real Main drawer.
        const main = createTemporaryObject(mainWindow, test, {visible: true, page: SettingsController.LockPage});
        verify(main);
        verify(Harness.focusSurface(main.contentItem));
        const drawer = named(main, "idleDialog");
        drawer.open();
        tryCompare(drawer, "opened", true);
        compare(named(drawer, "idle-turn-on").text, "Turn on");
        keyClick(Qt.Key_Escape); tryCompare(drawer, "visible", false);
        main.hide();
        saved("idle.timeoutSeconds", 360);
    }
    function test_ignoreLeadingSpacesSwitch() {
        page = SettingsController.LockPage;
        edit("ignoreLeadingSpaces", false);
        const row = named(lock, "ignoreLeadingSpaces"), control = toggle(row);
        compare(row.title, "Ignore leading spaces");
        compare(control.checked, false);
        click(lock, control); saved("ignoreLeadingSpaces", true);
        tryCompare(control, "checked", true);
        click(lock, control); saved("ignoreLeadingSpaces", false);
        tryCompare(control, "checked", false);
    }

    function test_customIdleTimeoutsKeepTheirSeconds() {
        const key = "idle.timeoutSeconds";
        page = SettingsController.LockPage;
        const timeout = named(lock, "idleTimeout");
        const decrease = descendant(timeout, c => c.glyph === "minus");
        const enable = findChild(lock, "lockWhenIdle");
        verify(enable);
        edit(key, 30);
        tryCompare(enable, "checked", true);
        compare(timeout.value, "30 s");
        click(lock, enable); saved(key, 0);
        click(lock, enable); saved(key, 30);
        edit(key, 5400);
        compare(timeout.value, "90 min");
        click(lock, decrease); saved(key, 5340);
        compare(timeout.value, "89 min");
        edit(key, 360);
    }

    function monitorRow() {
        page = SettingsController.LockPage;
        const row = named(lock, "monitorSleepRow");
        reveal(lock, row);
        return row;
    }
    function refreshMonitor() {
        tryVerify(() => !Harness.monitorSleep.checking);
        Harness.refreshMonitorSleep();
        tryVerify(() => !Harness.monitorSleep.checking);
    }
    function monitorFrame(name) {
        const control = named(lock, "monitorSleepEnabled");
        const track = named(control, "switchTrack"), knob = named(control, "switchKnob");
        mouseMove(surface, rail.width + 8, 8);
        tryVerify(() => Math.abs(knob.x - (control.visualPosition * (track.width - knob.width - 8) + 4)) < 0.05);
        // Niri's initial tiled configure can arrive after the floating request.
        // Wait on the rendered geometry, not just QWindow's requested size.
        tryVerify(() => {
            if (!Harness.frameContainsSurface(surface)) {
                verify(Harness.resizeSurface(surface, 920, 760));
                return false;
            }
            return true;
        });
        frame(name, lock);
    }
    function test_monitorSleepControls() {
        if (Harness.usesRealMonitorSleep()) return;
        tryVerify(() => !Harness.monitorSleep.checking);
        verify(Harness.monitorSleepFixture("", 0, true));
        tryVerify(() => !Harness.monitorSleep.checking && Harness.monitorSleep.available);
        const row = monitorRow(), control = named(row, "monitorSleepEnabled"), stepper = named(row, "monitorSleepTimeout");
        const enabled = "lockScreen.monitorSleep.enabled", seconds = "lockScreen.monitorSleep.seconds";
        edit(enabled, false); edit(seconds, 600);
        compare(row.title, "Turn off monitors while locked");
        compare(row.detail, "Aerial plays this long, then the monitors sleep");
        compare(control.checked, false);
        click(lock, control); saved(enabled, true);
        control.forceActiveFocus(Qt.TabFocusReason);
        keyClick(Qt.Key_Space); saved(enabled, false);
        keyClick(Qt.Key_Space); saved(enabled, true);
        edit(seconds, 90);
        const decrease = descendant(stepper, c => c.glyph === "minus");
        click(lock, decrease); saved(seconds, 60);
        verify(!decrease.enabled);
        verify(Harness.monitorSleepFixture("hypridle", 90, true));
        tryVerify(() => !Harness.monitorSleep.checking && !row.enabled);
        compare(row.detail, "hypridle already turns them off after 1 min 30 s");
        compare(row.opacity, 1);
        compare(row.contentOpacity, 0.5);
        compare(row.keepDetailReadable, true);
        compare(row.Accessible.description, row.detail);
        compare(control.Accessible.description, row.detail);
        compare(Harness.accessibleDescription(control), row.detail);
        compare(control.checked, false);
        verify(!control.enabled && !stepper.enabled);
        click(lock, control);
        control.forceActiveFocus(Qt.TabFocusReason); keyClick(Qt.Key_Space);
        decrease.forceActiveFocus(Qt.TabFocusReason); keyClick(Qt.Key_Return);
        saved(enabled, true); saved(seconds, 60);
        verify(Harness.monitorSleepFixture("", 0, false));
        tryVerify(() => !Harness.monitorSleep.checking);
        compare(row.detail, "Aerial can't turn off monitors on this compositor");
        verify(!row.enabled && !control.checked);
        verify(Harness.monitorSleepFixture("", 0, true));
        tryVerify(() => !Harness.monitorSleep.checking && row.enabled);
        tryCompare(control, "checked", true);
        saved(enabled, true);
    }
    function test_realMonitorSleepTools() {
        if (!Harness.usesRealMonitorSleep() || !Harness.monitorSleep.supported) return;
        const row = monitorRow(), control = named(row, "monitorSleepEnabled");
        edit("lockScreen.monitorSleep.enabled", true);
        for (const tool of ["swayidle", "hypridle"]) {
            verify(Harness.startMonitorTool(tool, true));
            tryVerify(() => Harness.monitorToolRunning());
            page = SettingsController.DownloadsPage;
            page = SettingsController.LockPage;
            tryVerify(() => Harness.monitorSleep.tool === tool && !Harness.monitorSleep.available);
            compare(row.detail, tool + " already turns them off after 10 min");
            verify(!row.enabled && !control.checked);
            compare(Harness.saved("lockScreen.monitorSleep.enabled"), true);
            for (const dark of [false, true]) {
                verify(Harness.appearance(dark));
                monitorFrame("monitor-" + tool + "-blocked-" + (dark ? "dark" : "light"));
            }
            verify(Harness.monitorToolRunning());
            verify(Harness.stopMonitorTool());
            refreshMonitor();
            verify(row.enabled && control.checked);
            verify(!Harness.monitorToolRunning());
            verify(Harness.startMonitorTool(tool, false));
            tryVerify(() => Harness.monitorToolRunning());
            refreshMonitor();
            verify(row.enabled && control.checked);
            verify(Harness.monitorToolRunning());
            verify(Harness.stopMonitorTool());
            refreshMonitor();
            verify(row.enabled && control.checked);
        }
    }
    function test_monitorSleepSaveErrors_data() {
        return [
            { tag: "enabled", key: "lockScreen.monitorSleep.enabled", invalid: "invalid", valid: true },
            { tag: "seconds", key: "lockScreen.monitorSleep.seconds", invalid: -1, valid: 600 }
        ];
    }
    function test_monitorSleepSaveErrors(data) {
        if (Harness.usesRealMonitorSleep()) return;
        tryVerify(() => !Harness.monitorSleep.checking);
        verify(Harness.monitorSleepFixture("", 0, true));
        tryVerify(() => !Harness.monitorSleep.checking && Harness.monitorSleep.available);
        const row = monitorRow();
        Harness.edit(data.key, data.invalid);
        tryVerify(() => !Harness.controls[data.key].pending && Harness.controls[data.key].error.length > 0);
        compare(row.error, Harness.controls[data.key].error);
        const message = descendant(row, c => c.text === row.error);
        verify(message && message.visible);
        Harness.edit(data.key, data.valid);
        saved(data.key, data.valid);
        tryCompare(row, "error", "");
    }
    function test_monitorSleepFrames() {
        if (!Harness.usesRealMonitorSleep() || !Harness.monitorSleep.supported || !Harness.nativeRendering(surface)) return;
        const row = monitorRow(), control = named(row, "monitorSleepEnabled");
        refreshMonitor(); verify(row.enabled);
        for (const dark of [false, true]) {
            verify(Harness.appearance(dark));
            const suffix = dark ? "dark" : "light";
            edit("lockScreen.monitorSleep.enabled", false);
            monitorFrame("monitor-off-" + suffix);
            click(lock, control); saved("lockScreen.monitorSleep.enabled", true);
            monitorFrame("monitor-on-" + suffix);
        }
    }
    function test_unsupportedMonitorFrames() {
        if (!Harness.usesRealMonitorSleep() || !Harness.nativeRendering(surface) || Harness.monitorSleep.supported) return;
        const row = monitorRow(), control = named(row, "monitorSleepEnabled");
        edit("lockScreen.monitorSleep.enabled", true);
        for (const dark of [false, true]) {
            verify(Harness.appearance(dark));
            verify(!row.enabled && !control.checked);
            compare(row.detail, "Aerial can't turn off monitors on this compositor");
            compare(Harness.saved("lockScreen.monitorSleep.enabled"), true);
            monitorFrame("monitor-unsupported-" + (dark ? "dark" : "light"));
        }
    }

    function test_opaqueColorReplacesTranslucentMatch() {
        edit("backgroundColor", "#80112233");
        Harness.chooseSolidColor("#112233");
        saved("backgroundColor", "#112233");
    }
    function checkInlineDial(view, dial) {
        const p = dial.mapToItem(view, 0, 0), inset = VF.Viewfinder.inset;
        verify(p.x >= inset - 1 && p.x + dial.width <= view.width - inset + 1);
        verify(p.y >= 0 && p.y + dial.height <= view.height);
        const choice = dialChoice(dial, dial.currentIndex);
        verify(choice.selected);
        const marker = descendant(choice, c => c.visible && c.data.length && c.data[0].fillColor !== undefined);
        verify(marker, "Selected dial pointer is visible");
        const center = marker.mapToItem(choice, marker.width / 2, marker.height / 2);
        fuzzyCompare(center.x, choice.width / 2, 1);
    }
    function checkDrawer(drawer) {
        const p = drawer.contentItem.mapToItem(surface, 0, 0);
        verify(p.x >= VF.Viewfinder.inset - 1 && p.y >= -1);
        fuzzyCompare(p.x + drawer.width, surface.width, 1);
        fuzzyCompare(p.y + drawer.height, surface.height, 1);
    }
    function frame(name, view, drawer) {
        if (drawer) checkDrawer(drawer);
        test.Window.window.update(); verify(waitForRendering(surface));
        verify(Harness.capture(surface, name));
        if (!drawer) {
            const flick = view.contentItem;
            compare(Harness.viewfinderEdgeViolation(surface, rail.width, VF.Viewfinder.inset, flick.atYBeginning, flick.atYEnd), "", name);
        }
    }
    function test_minimalThumbnail() {
        if (!Harness.nativeRendering(surface)) return;
        page = SettingsController.LockPage;
        const previous = Harness.controls.fallbackBackground.value.mode;
        const thumb = named(named(lock, "viewTheme_Minimal.qml"), "themeLiveThumbnail");
        let fixtureOverride = null;
        try {
            Harness.externalEdit("fallbackBackground.mode", '"solid"');
            tryVerify(() => Harness.controls.fallbackBackground.value.mode === "solid");
            reveal(lock, thumb);
            tryCompare(thumb, "ready", true);
            verify(String(thumb.fixture.themeUrl).endsWith("/Themes/Minimal.qml"));
            tryCompare(named(thumb.loadedScene.loadedTheme, "authField"), "opacity", 0);
            tryCompare(named(thumb.loadedScene.loadedTheme, "statusText"), "text", "");
            tryVerify(() => thumb.fixture.hasVideo === false);
            tryVerify(() => Harness.inkPixels(thumb) === 0, 3000, "Idle thumbnail paints only the solid background");

            // Exercise the live tile's consumer with an explicit preview fixture.
            // The service's clip list alone is not a playable on-disk inventory.
            fixtureOverride = createTemporaryObject(thumbnailFixture, thumb, {
                target: thumb, value: Object.assign({}, thumb.fixture, {
                    hasVideo: true, clipName: "Fixture film", poi: {text: "A bend in the river"},
                    details: {enabled: true, name: {show: true, position: "bottom-left"},
                              caption: {show: true, position: "bottom-right"}}
                })
            });
            verify(fixtureOverride);
            tryVerify(() => thumb.ready && Harness.inkPixels(thumb) > 8, 3000, "Thumbnail paints the video details");
            const primary = named(thumb.loadedScene, "detailsViewport");
            const secondary = named(thumb.loadedScene, "detailsViewportSecondary");
            const name = named(primary, "videoDetailName");
            const caption = named(secondary, "videoDetailCaption");
            tryCompare(name, "text", "Fixture film");
            tryCompare(caption, "text", "A bend in the river");
            verify(name.visible && caption.visible);
            tryCompare(named(thumb.loadedScene.loadedTheme, "authField"), "opacity", 0);
        } finally {
            fixtureOverride?.destroy();
            Harness.externalEdit("fallbackBackground.mode", JSON.stringify(previous));
            tryVerify(() => Harness.controls.fallbackBackground.value.mode === previous);
        }
    }
    function test_visualReferenceFrames() {
        if (!Harness.nativeRendering(surface)) return;
        edit("acquisition.automatic.enabled", true); edit("acquisition.checkIntervalSeconds", 3600);
        edit("acquisition.automatic.allowedResolutions", [1080]); edit("cache.maxBytes", 10000000000); edit("cache.rotationDays", 7);
        edit("acquisition.automatic.connectionTypes.bluetooth", false);
        edit("acquisition.automatic.connectionTypes.other", true);
        edit("acquisition.automatic.power.battery", false); edit("acquisition.automatic.power.unknown", true);
        edit("theme", "Enfield.qml"); edit("backgroundColor", "#000000"); edit("powerActions.enabled", true);
        edit("idle.timeoutSeconds", 300); edit("idle.respectInhibitors", true); edit("idle.lockOnSuspend", true); edit("idle.logindLockUnlock", true);
        Harness.externalEdit("fallbackBackground.mode", '"solid"');
        tryVerify(() => Harness.controls.fallbackBackground.value.mode === "solid");
        lock.sampleTime = new Date(2026, 11, 6, 20, 30);
        for (const dark of [false, true]) {
            verify(Harness.appearance(dark));
            const suffix = "-" + (dark ? "dark" : "light");
            page = SettingsController.DownloadsPage; scroll(downloads, 0); frame("downloads" + suffix, downloads);
            const interval = named(downloads, "acquisition.checkIntervalSeconds");
            reveal(downloads, interval); checkInlineDial(downloads, interval);
            frame("downloads-select" + suffix, downloads);
            scroll(downloads, 0.5); frame("downloads-middle" + suffix, downloads);
            scroll(downloads, 1); frame("downloads-end" + suffix, downloads);
            const swap = named(downloads, "cache.rotationDays");
            reveal(downloads, swap); checkInlineDial(downloads, swap);
            frame("downloads-select-bottom" + suffix, downloads);
            click(downloads, named(downloads, "viewPrepareCleanup"));
            const cleanup = named(downloads, "viewCleanupDrawer");
            tryCompare(cleanup, "opened", true); tryVerify(() => Harness.cache.cleanup.state === "confirm");
            frame("downloads-cleanup" + suffix, downloads, cleanup);
            cleanup.close(); tryCompare(cleanup, "visible", false); tryVerify(() => !Harness.cache.cleanup.visible);
            page = SettingsController.LockPage; scroll(lock, 0);
            const tile = named(lock, "viewTheme_Enfield.qml");
            reveal(lock, tile);
            const topCenter = [{x: tile.width / 2, y: 1}];
            tryVerify(() => Harness.framebufferColorEqual(Harness.pixels(tile, topCenter)[0], VF.Viewfinder.accent), 3000,
                "Selected theme outline paints the accent");
            for (const name of ["Macintosh", "Windows7", "MaterialYou", "Enfield", "Clockwork"]) {
                const thumb = named(named(lock, "viewTheme_" + name + ".qml"), "themeLiveThumbnail");
                tryCompare(thumb, "visible", true);
                tryCompare(thumb, "ready", true);
                verify(String(thumb.fixture.themeUrl).endsWith("/Themes/" + name + ".qml"));
                tryVerify(() => Harness.inkPixels(thumb) > 8, 3000, name + " renders actual preview pixels");
            }
            scroll(lock, 0); frame("lock-screen" + suffix, lock);
            scroll(lock, 0.5); frame("lock-screen-middle" + suffix, lock);
            scroll(lock, 1); frame("lock-screen-end" + suffix, lock);
            click(lock, named(lock, "chainAction_solid"));
            const color = named(lock, "colorDrawer");
            tryCompare(color, "opened", true); frame("lock-screen-color" + suffix, lock, color);
            color.close(); tryCompare(color, "visible", false);
        }
    }
}
