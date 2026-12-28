import QtQuick
import QtTest
import AerialLock.Settings
import AerialLock.SettingsTest
import InterActive.Foundation as IA
import "../qml/Controls" as VF

TestCase {
    id: test
    name: "RevampOverview"
    when: windowShown
    readonly property var keys: ["overview", "sources", "downloads", "lock", "activity", "about"]
    readonly property string longSource: "<Above the clouds> at sunrise, from the western edge of the Grand Canyon to the forests, distant mountains, and river valleys below"
    readonly property string interval: "acquisition.checkIntervalSeconds"
    property var main: null
    readonly property Item surface: main?.contentItem ?? null
    readonly property var rail: surface ? findChild(surface, "settingsRail") : null
    readonly property var overview: surface ? findChild(surface, "overviewPage") : null
    readonly property var activity: surface ? findChild(surface, "activityPage") : null

    SignalSpy { id: navigation; target: test.rail; signalName: "selected" }
    SignalSpy { id: pageRequest; target: Harness; signalName: "pageRequested" }

    function initTestCase() {
        const component = Qt.createComponent("qrc:/settings/qml/Main.qml");
        compare(component.status, Component.Ready, component.errorString());
        main = component.createObject(test, { controller: Harness });
        verify(main !== null);
        main.show();
        verify(Harness.focusSurface(surface));
        tryCompare(Harness, "panel", "settings");
    }
    function init() {
        main.page = SettingsController.OverviewPage;
        resize(920, 760);
        overview.contentItem.contentY = 0;
        verify(Harness.appearance(false));
        verify(waitForPolish(main));
    }
    function cleanup() {
        mouseMove(surface, 4, 4);
        surface.forceActiveFocus();
        Harness.restoreOverviewFixture();
    }
    function cleanupTestCase() {
        if (!main) return;
        Harness.releaseSurface(surface);
        main.hide();
        main.destroy();
        main = null;
    }

    function resize(w, h) {
        verify(Harness.resizeSurface(surface, w, h));
        tryCompare(surface, "width", w);
        tryCompare(surface, "height", h);
        const compact = w < VF.Viewfinder.compactWidth || h < 640;
        tryCompare(rail, "compact", compact);
        tryCompare(rail, "width", compact ? 84 : 104);
        verify(waitForPolish(main));
    }
    function find(scope, objectName) {
        const item = findChild(scope, objectName);
        verify(item !== null, "Missing " + objectName);
        return item;
    }
    function nav(key) { return find(rail, "navigation-" + key); }
    function expose(page, item) {
        verify(waitForPolish(main));
        const viewport = page.contentItem;
        const center = () => item.mapToItem(viewport, item.width / 2, item.height / 2);
        viewport.contentY = Math.max(0, Math.min(viewport.contentHeight - viewport.height,
            viewport.contentY + center().y - viewport.height / 2));
        tryVerify(() => center().y >= 0 && center().y < viewport.height);
    }
    function insetsData() {
        return [{ tag: "reference", w: 920, h: 760 }, { tag: "minimum", w: 640, h: 480 }];
    }
    function test_downloadObservationFits_data() { return insetsData(); }
    function test_downloadObservationFits(data) {
        Harness.publishOverviewFixture({ Observations: {} }, [], [], true);
        resize(data.w, data.h);
        const status = find(overview, "overviewDownloadObservation");
        compare(status.text, "Now: Unknown connection (metering unknown), unknown power source.");
        verify(!status.truncated);
        verify(status.height >= status.contentHeight);
    }
    function test_serviceRecoveryInstructionsCanWrap() {
        Harness.publishOverviewFixture({SettingsDiagnostics: [{severity: "error", code: "MalformedJson", file: "config.json"}]}, [], [], true);
        resize(640, 480);
        const instructions = find(overview, "serviceRecoveryInstructions");
        const serviceError = find(overview, "serviceRecoveryError");
        verify(instructions.visible);
        verify(!instructions.truncated && instructions.height >= instructions.contentHeight);
        compare(serviceError.wrapMode, Text.Wrap);
        compare(serviceError.elide, Text.ElideNone);
    }
    function test_stalledTransferRateExpiresWithoutNewFacts() {
        const properties = { ReadyClips: 1 };
        function sample(received) {
            Harness.publishOverviewFixture(properties, [{
                path: "/fixture/transfer", State: "downloading", Cancellable: true, TotalKnown: true,
                TotalBytes: 100000000, ReceivedBytes: received
            }], [], true);
        }
        sample(1000000);
        wait(1); // Supply two samples in distinct monotonic clock ticks.
        sample(2000000);
        tryVerify(() => overview.view.rate.length > 0);
        tryVerify(() => overview.view.rate.length === 0 && overview.view.timeLeft == null, 7000);
    }
    function capture(page, name, fraction) {
        const viewport = page.contentItem;
        const end = Math.max(0, viewport.contentHeight - viewport.height);
        viewport.contentY = fraction * end;
        verify(waitForPolish(main));
        main.update();
        const rendered = waitForRendering(surface);
        if (Harness.nativeRendering(surface)) verify(rendered);
        verify(Harness.capture(surface, name));
        compare(Harness.viewfinderEdgeViolation(surface, rail.width, VF.Viewfinder.inset,
            fraction === 0 || end === 0, fraction === 1 || end === 0), "",
            name + ": rail " + rail.width + ", viewport " + viewport.width + "x" + viewport.height
                + ", scroll " + viewport.contentY + " of " + end);
    }
    function transferFixture(known, records = []) {
        const properties = { UsageKnown: known, ReadyClips: 14, DeferReason: "None", ManagedBytes: 100,
            PartialBytes: 0, ReservedBytes: 0, MaxBytes: 80 };
        const job = { State: "downloading", Cancellable: true, TotalKnown: known, TotalBytes: 100,
            ReceivedBytes: 50, Details: { assetTitle: "Grand Canyon", sourceName: "Drone flights" } };
        Harness.publishOverviewFixture(properties, [job], records, true);
    }
    function history() {
        const day = new Date(2026, 11, 6, 9, 31).getTime() / 1000;
        return [
            { id: "303", kind: "download", firstAt: day, lastAt: day, count: 1, sourceNames: ["Apple TV"],
                clips: [{ key: "one", name: "First", bytes: 800000000 },
                        { key: "two", name: "<Second>", bytes: 800000000 },
                        { key: "three", name: "Third", bytes: 800000000 }] },
            { id: "302", kind: "check", outcome: "catalogue-checked", firstAt: day - 7200, lastAt: day - 3600, count: 2,
                sourceNames: ["Apple TV"], manifestChanged: true },
            { id: "301", kind: "problem", outcome: "source-untrusted", firstAt: day - 55860, lastAt: day - 55860, count: 1,
                sourceNames: [longSource], scope: ["fixture-source"], reason: "TlsError" }
        ];
    }

    function visibleText(scope, prefix) {
        if (!scope.visible) return null;
        if (typeof scope.text === "string" && scope.text.startsWith(prefix)) return scope;
        for (const child of scope.children) {
            const match = visibleText(child, prefix);
            if (match) return match;
        }
        return null;
    }
    function test_overviewReportsActivityReadError() {
        const storageError = "org.aeriallock.Aerial1.Error.StorageError";
        const message = "Couldn't read activity: StorageError";
        Harness.publishOverviewFixture({}, [], [], true);
        verify(visibleText(overview, "Nothing yet") !== null);
        compare(visibleText(overview, "Couldn't read activity"), null);

        Harness.publishOverviewFixture({}, [], [], true, storageError);
        compare(visibleText(overview, message)?.text, message);
        compare(visibleText(overview, "Nothing yet"), null);

        // A failed read keeps the rows that were already loaded.
        Harness.publishOverviewFixture({}, [], history(), true);
        compare(visibleText(overview, "Couldn't read activity"), null);
        Harness.publishOverviewFixture({}, [], [], true, storageError);
        compare(visibleText(overview, message)?.text, message);
        verify(find(overview, "activity-303").visible);
    }
    function test_activityReadErrorOffersRetry() {
        Harness.publishOverviewFixture({}, [], history(), true);
        mouseClick(nav("activity"));
        const retry = find(activity, "retryViewActivity");
        verify(!retry.visible);
        Harness.publishOverviewFixture({}, [], [], true, "org.aeriallock.Aerial1.Error.StorageError");
        tryCompare(retry, "visible", true);
        compare(activity.activityError, "Couldn't read activity: StorageError");
        compare(retry.text, "Retry");
        verify(retry.width >= retry.implicitWidth, "Error must not shrink its action");

        // The private service's own history is readable.
        expose(activity, retry);
        mouseClick(retry);
        tryCompare(activity, "activityError", "");
        tryCompare(retry, "visible", false);
    }

    function test_edgeSamplerDetectsPhysicalPixels_data() {
        return [{ tag: "1x", scale: 1 }, { tag: "1.5x", scale: 1.5 }, { tag: "2x", scale: 2 }];
    }
    function test_edgeSamplerDetectsPhysicalPixels(data) {
        verify(Harness.edgePixelFixture(data.scale).startsWith("unexpected edge pixel at 21,20:"));
    }
    function test_bannerReservesCompleteAction_data() { return insetsData(); }
    function test_bannerReservesCompleteAction(data) {
        Harness.publishOverviewFixture({}, [], [], false);
        mouseClick(nav("activity"));
        resize(data.w, data.h);
        const notice = find(activity, "activityRestartNotice");
        const action = find(notice, "activityRestartAction");
        verify(waitForPolish(main));
        verify(notice.visible && action.visible);
        compare(notice.title, "Restart the service to see activity");
        compare(notice.glyph, "history");
        compare(action.text, "Restart");
        verify(action.width >= action.implicitWidth, "Notice must not shrink its action text");
        const icon = Harness.iconIn(notice);
        verify(icon !== null);
        const center = item => item.mapToItem(notice, 0, item.height / 2).y;
        fuzzyCompare(center(icon), notice.height / 2, 0.1);
        fuzzyCompare(center(action), notice.height / 2, 0.1);
    }
    function test_nativeIconArtwork() {
        if (!Harness.nativeRendering(surface)) return; // Software scene graph is not visual acceptance.
        function assertInk(item) { verify(item !== null && Harness.inkPixels(item) > 8); }
        const shutter = find(overview, "viewDownload");
        expose(overview, shutter);
        main.update(); verify(waitForRendering(surface));
        for (const key of keys) assertInk(Harness.iconIn(nav(key)));
        assertInk(Harness.iconIn(shutter));
        assertInk(Harness.iconIn(find(overview, "openViewActivity")));
        // The live shutter is itself constructed from the compiled resource.
        const resource = Harness.iconIn(shutter) as IA.Icon;
        tryCompare(resource, "available", true);
        verify(String(resource.source).startsWith("qrc:/settings/qml/icons/lucide/"));
        overview.contentItem.contentY = 0;
        main.update(); verify(waitForRendering(surface));
        const led = find(overview, "viewfinderLed");
        const center = led.mapToItem(surface, led.width / 2, led.height / 2);
        verify(Harness.framebufferColorEqual(Harness.pixels(surface, [center])[0], VF.Viewfinder.ok));
        Harness.publishOverviewFixture({}, [], [], false);
        mouseClick(nav("activity"));
        verify(waitForPolish(main)); main.update(); verify(waitForRendering(surface));
        assertInk(Harness.iconIn(find(activity, "activityRestartNotice")));
    }
    function test_navigationIntent() {
        navigation.clear();
        mouseClick(nav("sources"));
        compare(navigation.count, 1);
        compare(navigation.signalArguments[0][0], SettingsController.SourcesPage);
        compare(main.page, SettingsController.SourcesPage);
        compare(overview.visible, false);
        verify(find(surface, "sourcesPage").visible);
        // The rail emits an intent; its current selection follows Main.
        compare(rail.currentPage, main.page);
        verify(nav("sources").current && !nav("overview").current);
        Harness.dispatchAction("open-app");
        tryCompare(main, "page", SettingsController.OverviewPage);
        const trayControl = find(overview, "overview-tray");
        const viewport = overview.contentItem as Flickable;
        tryVerify(() => {
            const y = trayControl.mapToItem(viewport, 0, trayControl.height / 2).y;
            return y >= 0 && y < viewport.height;
        });
    }
    function test_unknownAndKnownProjectionConsumers() {
        transferFixture(false);
        const progress = find(overview, "viewfinderProgress");
        const shutter = find(overview, "viewDownload");
        const automatic = find(overview, "viewAutomatic");
        const status = find(overview, "viewfinderStatus");
        const readouts = find(overview, "viewfinderReadouts");
        compare(progress.visible, false);
        compare(status.text, "Downloading Grand Canyon");
        compare(status.Accessible.description, "Drone flights");
        verify(shutter.detail.includes("unknown size"));
        verify(!shutter.detail.includes("left"));
        compare(readouts.values[2].value, "");
        compare(readouts.values[2].label, "usage unavailable");
        verify(shutter.visible && automatic.visible);
        verify(shutter.stopping);

        transferFixture(true);
        compare(progress.visible, true);
        compare(find(progress, "viewfinderTicks").fraction, 0.5);
        compare(find(progress, "viewfinderPercent").text, Harness.formatNumber(50) + "%");
        compare(readouts.values[2].value, Harness.viewfinder.stored);
        compare(readouts.values[2].label, "of " + Harness.viewfinder.limit + " used");
        compare(Harness.viewfinder.storage.storageFraction, 1);
        verify(readouts.Accessible.description.includes("over limit"));
    }
    function test_consumerActionsAndCli() {
        const automatic = find(overview, "viewAutomatic");
        const shutter = find(overview, "viewDownload");
        expose(overview, automatic);
        tryCompare(automatic, "checked", Harness.controls.automatic.on);
        for (let i = 0; i < 2; ++i) {
            const next = !Harness.controls.automatic.on;
            mouseClick(automatic);
            tryVerify(() => !Harness.controls.automatic.pending && Harness.controls.automatic.on === next);
            compare(Harness.saved("acquisition.automatic.enabled"), next);
            compare(automatic.checked, next);
        }
        Harness.externalEdit("acquisition.automatic.enabled", "true");
        tryCompare(automatic, "checked", true);
        Harness.externalEdit("acquisition.automatic.enabled", "false");
        tryCompare(automatic, "checked", false);

        const prior = new Map(Harness.viewfinder.recent.map(row => [row.id, row.count]));
        expose(overview, shutter);
        tryCompare(shutter, "enabled", true);
        compare(shutter.text, "Download now");
        mouseClick(shutter);
        let failedJob;
        tryVerify(() => {
            failedJob = Harness.viewfinder.recent.find(row => row.kind === "problem" && row.reason === "NoRemoteSources"
                && (!prior.has(row.id) || row.count > prior.get(row.id)));
            return failedJob !== undefined;
        });
        compare(failedJob.title, "No online sources enabled");
        compare(failedJob.detail, "Enable a source or correct its address or video list.");
        const rowName = "activity-" + failedJob.id;
        tryVerify(() => findChild(overview, rowName) !== null);
        const action = find(find(overview, rowName), "activityAction");
        expose(overview, action);
        pageRequest.clear();
        mouseClick(action);
        compare(pageRequest.count, 1);
        compare(pageRequest.signalArguments[0][0], "sources");
        compare(main.page, SettingsController.SourcesPage);

        mouseClick(nav("overview"));
        const values = find(overview, "viewfinderReadouts").values;
        compare(values[0].value, Harness.viewfinder.ready);
        compare(values[1].value, Harness.viewfinder.nextCheck);
        compare(values[2].value, Harness.viewfinder.stored);
        compare(values[2].label, Harness.viewfinder.usedLabel);
    }
    function test_usedStorageKeepsItsUnit() {
        const readouts = find(overview, "viewfinderReadouts");
        const publish = managed => Harness.publishOverviewFixture(
            { UsageKnown: true, ManagedBytes: managed, MaxBytes: 10000000000 }, [], [], true);
        publish(800000000);
        compare(readouts.values[2].value, Harness.viewfinder.stored);
        compare(readouts.values[2].label, Harness.viewfinder.storedUnit + " of " + Harness.viewfinder.limit + " used");
        publish(8000000000);
        compare(readouts.values[2].value, Harness.viewfinder.stored);
        compare(readouts.values[2].label, "of " + Harness.viewfinder.limit + " used");
    }
    function test_insets_data() { return insetsData(); }
    function test_insets(data) {
        resize(data.w, data.h);
        const viewport = overview.contentItem;
        const hero = find(overview, "viewfinderHero");
        compare(VF.Viewfinder.inset, 24);
        compare(rail.compact, data.w === 640);
        compare(rail.width, rail.compact ? 84 : 104);
        compare(rail.height, main.height);
        const first = nav("overview");
        const railX = first.mapToItem(rail, 0, 0).x;
        fuzzyCompare(railX, 8, 0.01);
        fuzzyCompare(rail.width - railX - first.width, 8, 0.01);
        compare(overview.clip, true);
        compare(viewport.contentWidth, overview.availableWidth);
        const top = hero.mapToItem(viewport.contentItem, 0, 0);
        fuzzyCompare(top.x, 24, 0.01);
        fuzzyCompare(top.y, 24, 0.01);
        fuzzyCompare(viewport.contentWidth - top.x - hero.width, 24, 0.01);
        compare(viewport.contentHeight, overview.bodyHeight + 48);
        fuzzyCompare(viewport.mapToItem(surface, 0, 0).x, rail.width, 0.01);
        for (const fraction of [0, 0.5, 1]) capture(overview, "insets-" + data.tag + "-" + fraction, fraction);
    }
    function test_openSelectCliPreservesStateAndMargins() {
        resize(640, 480);
        mouseClick(nav("downloads"));
        const downloads = find(surface, "downloadsPage");
        const dial = find(downloads, interval);
        const current = () => Harness.controls[interval].choices[dial.currentIndex]?.token;
        Harness.externalEdit(interval, "3600");
        tryVerify(() => current() === "3600");
        expose(downloads, dial);
        dial.forceActiveFocus(Qt.TabFocusReason);
        tryCompare(dial, "activeFocus", true);
        const before = downloads.contentItem.contentY;
        Harness.externalEdit(interval, "21600");
        tryVerify(() => current() === "21600");
        verify(dial.visible);
        compare(dial.activeFocus, true);
        fuzzyCompare(downloads.contentItem.contentY, before, 0.01);
        const left = dial.mapToItem(downloads, 0, 0).x;
        verify(left >= VF.Viewfinder.inset);
        verify(left + dial.width <= downloads.width - VF.Viewfinder.inset);
        const top = dial.mapToItem(downloads, 0, 0).y;
        verify(top >= 0 && top + dial.height <= downloads.height);
        keyClick(Qt.Key_Right);
        tryVerify(() => current() === "86400" && !Harness.controls[interval].pending);
        compare(String(Harness.saved(interval)), current());
    }
    function test_warmOutageKeepsOverviewAndNavigation() {
        const previousPage = main.page;
        Harness.stopService();
        try {
            tryCompare(Harness, "reconnecting", true);
            compare(find(surface, "servicePanel").visible, false);
            compare(overview.visible, true);
            compare(rail.pages.length, keys.length);
            compare(main.page, previousPage);
            for (const dark of [false, true]) {
                verify(Harness.appearance(dark));
                for (const size of insetsData()) {
                    resize(size.w, size.h);
                    const hint = find(rail, "reconnectingIndicator");
                    verify(hint.visible);
                    compare(hint.Accessible.name, "Reconnecting");
                    const label = find(hint, "reconnectingLabel");
                    compare(label.text, "Reconnecting");
                    verify(label.visible && !label.truncated);
                    fuzzyCompare(label.mapToItem(rail, label.width / 2, 0).x, rail.width / 2, 1);
                    const hintTop = hint.mapToItem(rail, 0, 0).y;
                    const viewport = find(rail, "railNavigationViewport");
                    for (const key of keys) {
                        const button = nav(key);
                        button.forceActiveFocus(Qt.TabFocusReason);
                        const top = button.mapToItem(viewport, 0, 0).y;
                        verify(top >= 0 && top + button.height <= viewport.height, key);
                        verify(button.mapToItem(rail, 0, button.height).y <= hintTop, key);
                    }
                    surface.forceActiveFocus();
                    viewport.contentY = 0;
                    const hintBottom = hint.mapToItem(rail, 0, hint.height).y;
                    const close = find(rail, "railClose");
                    verify(hintBottom <= close.mapToItem(rail, 0, 0).y);
                    fuzzyCompare(close.mapToItem(rail, 0, close.height).y, rail.height - 8, 1);
                    const primary = find(overview, "viewDownload");
                    verify(primary.visible && !primary.enabled);
                    compare(primary.Accessible.description, "Service is reconnecting.");
                    verify(find(overview, "viewAutomatic").enabled);
                    capture(overview, "warm-overview-" + (dark ? "dark" : "light") + "-" + size.w, 0);
                }
            }
        } finally {
            Harness.startService(); tryCompare(Harness, "reconnecting", false);
        }
    }
    function test_visualFrames() {
        for (const dark of [false, true]) {
            verify(Harness.appearance(dark));
            for (const size of insetsData()) {
                resize(size.w, size.h);
                for (const fraction of [0, 0.5, 1])
                    capture(overview, size.tag + "-" + (dark ? "dark" : "light") + "-" + fraction, fraction);
            }
        }
    }
    function test_visualMockEquivalentFrames() {
        surface.forceActiveFocus();
        mouseMove(surface, 4, 4);
        transferFixture(true, history());
        for (const dark of [false, true]) {
            verify(Harness.appearance(dark));
            for (const size of insetsData()) {
                resize(size.w, size.h);
                for (const fraction of [0, 1]) {
                    capture(overview, "mock-" + size.tag + "-" + (dark ? "dark" : "light") + "-" + fraction, fraction);
                    const open = find(overview, "openViewActivity");
                    verify(open.width >= open.implicitWidth);
                    if (Harness.nativeRendering(surface) && fraction === 0) {
                        const led = find(overview, "viewfinderLed");
                        const center = led.mapToItem(surface, led.width / 2, led.height / 2);
                        verify(Harness.framebufferColorEqual(Harness.pixels(surface, [center])[0], VF.Viewfinder.rec));
                    }
                }
            }
        }
    }
    function test_activityPublishedClipTitles() {
        transferFixture(true, history());
        const row = find(overview, "activity-303");
        const title = find(row, "activityTitle");
        const tooltip = find(title, "fullActivityTitle");
        title.forceActiveFocus(Qt.TabFocusReason);
        tryCompare(tooltip, "visible", true);
        compare(title.activeFocusOnTab, true);
        compare(tooltip.contentItem.text, "Downloaded 3 videos\nFirst\n<Second>\nThird");
        compare(tooltip.contentItem.textFormat, Text.PlainText);
        compare(title.Accessible.description, "Apple TV\n" + find(row, "activityTime").text + "\nFirst\n<Second>\nThird");
        surface.forceActiveFocus();
        const open = find(overview, "openViewActivity");
        expose(overview, open);
        mouseClick(open);
        compare(main.page, SettingsController.ActivityPage);
        const download = find(activity, "activity-303");
        const expand = find(download, "activityExpand");
        expose(activity, expand);
        mouseClick(expand);
        for (const [index, expected] of ["First", "<Second>", "Third"].entries()) {
            const clip = find(find(download, "activityClip-" + index), "activityClipTitle");
            compare(clip.text, expected);
            compare(clip.textFormat, Text.PlainText);
        }
    }
    function test_activityTitleAccess_data() { return insetsData(); }
    function test_activityTitleAccess(data) {
        transferFixture(true, history());
        resize(data.w, data.h);
        mouseClick(nav("activity"));
        const row = find(activity, "activity-301");
        const title = find(row, "activityTitle");
        const context = find(row, "activityContext");
        const action = find(row, "activityAction");
        const tooltip = find(title, "fullActivityTitle");
        expose(activity, action);
        const guidance = find(row, "activityGuidance");
        compare(title.text, "Couldn't connect securely");
        compare(title.Accessible.name, title.text);
        compare(context.text, longSource);
        compare(context.truncated, true);
        verify(!guidance.truncated && guidance.text.startsWith("Check the source address and system clock."));
        compare(title.Accessible.description, guidance.text + "\n" + longSource + "\n" + find(row, "activityTime").text);
        verify(title.width > 0 && guidance.mapToItem(row, 0, guidance.height).y <= action.mapToItem(row, 0, 0).y);
        verify(action.width >= action.implicitWidth);
        compare(action.text, "Open Sources");
        const grouped = find(find(activity, "activity-302"), "activityContext");
        verify(grouped.text.startsWith("2 times since "));
        verify(grouped.text.endsWith("  Apple TV"));
        compare(find(find(activity, "activity-302"), "activityGuidance").text, "Catalogue updated");

        mouseMove(title, Math.min(15, title.width / 2), 5);
        tryCompare(tooltip, "visible", true);
        compare(tooltip.contentItem.text, title.text + "\n" + longSource);
        compare(tooltip.contentItem.textFormat, Text.PlainText);
        compare(tooltip.contentItem.truncated, false);
        verify(Harness.capture(surface, "activity-hover-" + data.w));
        mouseMove(surface, 4, 4);
        tryCompare(tooltip, "visible", false);

        action.forceActiveFocus(Qt.TabFocusReason);
        activity.contentItem.contentY = 0;
        keyClick(Qt.Key_Backtab, Qt.ShiftModifier);
        tryCompare(title, "activeFocus", true);
        const point = title.mapToItem(activity.contentItem, 0, title.height);
        verify(point.y >= title.height && point.y <= activity.contentItem.height);
        tryCompare(tooltip, "visible", true);
        verify(Harness.capture(surface, "activity-focus-" + data.w));
        keyClick(Qt.Key_Tab);
        tryCompare(action, "activeFocus", true);
        tryCompare(tooltip, "visible", false);
        surface.forceActiveFocus();
    }
}
