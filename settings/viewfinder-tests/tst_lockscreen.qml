import QtQuick
import QtTest
import AerialLock.Settings
import AerialLock.SettingsTest
import "../qml" as UI
import "../qml/Controls" as VF

Item {
    id: root
    width: 816
    height: 760
    UI.ViewLockScreen { id: lock; anchors.fill: parent; controller: Harness; live: false }
    Component { id: foreignPreview; UI.ViewThemePreview { width: 240; height: 150 } }
    Component { id: messageWindow; UI.Main { controller: Harness; page: SettingsController.LockPage } }
    FontInfo {
        id: windowsFace
        readonly property var installed: Qt.fontFamilies()
        font: Qt.font({family: installed.includes("Segoe UI") ? "Segoe UI"
            : installed.includes("Ubuntu") ? "Ubuntu" : "sans-serif", weight: Font.DemiBold, pixelSize: 24})
    }
    TestCase {
        name: "ViewfinderLockScreen"
        when: windowShown
        function initTestCase() {
            Harness.colorSession.attachView()
        }
        function cleanupTestCase() {
            Harness.colorSession.cancel()
            Harness.colorSession.detachView()
        }
        function test_rejected_details_save_has_feedback() {
            const key = "lockScreen.details.name.position"
            const saved = Harness.saved(key)
            try {
                Harness.edit(key, "invalid placement")
                tryVerify(() => Harness.controls[key].error.length > 0)
                const feedback = findChild(lock, "detailNameSaveError")
                verify(feedback !== null)
                verify(feedback.visible)
                compare(feedback.text, Harness.controls[key].error)
                compare(Harness.saved(key), saved)
            } finally {
                Harness.edit(key, saved || "bottom-left")
                tryVerify(() => Harness.controls[key].error.length === 0)
            }
        }

        function messageEditor() {
            const editor = findChild(findChild(lock, "messageTextBox"), "textBoxEditor")
            verify(editor !== null)
            return editor
        }
        function writeMessage(value) {
            const editor = messageEditor()
            reveal(editor)
            editor.forceActiveFocus(Qt.TabFocusReason)
            editor.selectAll()
            for (const character of value) {
                if (character === "\n") keyClick(Qt.Key_Return)
                else keyClick(character)
            }
            return editor
        }
        function test_message_focus_ring_outside_scrolling_clip() {
            const box = findChild(lock, "messageTextBox")
            const editor = messageEditor()
            reveal(editor)
            editor.forceActiveFocus(Qt.TabFocusReason)
            const ring = findChild(box.background, "focusRing")
            verify(ring !== null)
            tryCompare(ring, "visible", true)
            verify(box.contentItem.clip, "scrolling text is clipped")
            let ancestor = ring.parent
            while (ancestor && ancestor !== box.parent) {
                verify(!ancestor.clip, "focus ring has no clipping ancestor inside the control")
                ancestor = ancestor.parent
            }
            compare(ancestor, box.parent)
        }
        function test_message_draft_preview_and_saving() {
            const key = "lockScreen.message.text"
            const savedText = Harness.controls[key].value
            const savedShow = Harness.controls["lockScreen.message.show"].value
            try {
                const editor = writeMessage("Authorized users only\nContact owner")
                compare(lock.selectedFixture.message.text, editor.text, "preview follows the last keystroke")
                tryVerify(() => Harness.saved(key) === editor.text, 5000, "debounced save reads back")
                const next = writeMessage("Saved on focus loss")
                keyClick(Qt.Key_Tab)
                verify(!next.activeFocus, "Tab leaves the multi-line box")
                compare(next.text, "Saved on focus loss", "Tab does not insert text")
                keyClick(Qt.Key_Backtab)
                verify(next.activeFocus, "Backtab returns to the multi-line box")
                keyClick(Qt.Key_Backtab)
                verify(!next.activeFocus, "Backtab leaves the multi-line box backwards")
                tryVerify(() => Harness.saved(key) === "Saved on focus loss")
                writeMessage("Saved when hidden")
                lock.visible = false
                tryVerify(() => Harness.saved(key) === "Saved when hidden")
                lock.visible = true
                writeMessage("Saved on close")
                verify(!Harness.requestWindowClose(), "immediate close flushes and guards the pending write")
                tryVerify(() => Harness.saved(key) === "Saved on close" && !Harness.hasUnsavedEdits)
            } finally {
                lock.visible = true
                Harness.edit(key, savedText)
                Harness.edit("lockScreen.message.show", savedShow)
                tryVerify(() => !Harness.hasUnsavedEdits)
            }
        }
        function test_message_external_changes_keep_draft() {
            const key = "lockScreen.message.text"
            const saved = Harness.controls[key].value
            try {
                // The real controller's composition gate makes this deterministic
                // without a race against the debounce interval.
                Harness.updateMessageDraft("Unsaved local text", true)
                Harness.externalEdit(key, '"External edit"')
                tryVerify(() => Harness.saved(key) === "External edit")
                compare(messageEditor().text, "Unsaved local text")
                compare(lock.selectedFixture.message.text, "Unsaved local text")
                Harness.flushMessageDraft()
                compare(Harness.saved(key), "External edit", "no save during composition")
                Harness.updateMessageDraft("Unsaved local text", false)
                Harness.flushMessageDraft()
                tryVerify(() => Harness.controls[key].error.length > 0)
                compare(findChild(lock, "messageTextSaveError").text, Harness.controls[key].error)
                compare(messageEditor().text, "Unsaved local text")
                Harness.edit(key, "Local retry")
                tryVerify(() => Harness.saved(key) === "Local retry" && !Harness.hasUnsavedEdits)
                Harness.externalEdit(key, '"Clean external edit"')
                tryCompare(messageEditor(), "text", "Clean external edit")
            } finally {
                Harness.updateMessageDraft(Harness.controls[key].value, false)
                Harness.flushMessageDraft()
                Harness.edit(key, saved)
                tryVerify(() => !Harness.hasUnsavedEdits)
            }
        }
        function test_message_choices_and_preview_samples() {
            const key = "lockScreen.message.show"
            const savedShow = Harness.controls[key].value
            const savedText = Harness.controls["lockScreen.message.text"].value
            const savedTheme = Harness.controls.theme.value
            const savedRandom = Harness.controls.randomTheme.on
            try {
                Harness.edit("randomTheme", false)
                Harness.edit("theme", "Minimal.qml")
                Harness.edit("lockScreen.message.text", "Contact\nOwner")
                tryVerify(() => !Harness.hasUnsavedEdits)
                for (const show of ["off", "typing", "always", "after-failure", "with-field", "always"]) {
                    const tile = findChild(lock, "messageShow_" + show)
                    reveal(tile)
                    mouseClick(tile)
                    tryVerify(() => Harness.saved(key) === show && !Harness.hasUnsavedEdits)
                    compare(lock.selectedFixture.message.show, show)
                    const preview = findChild(lock, "lockLivePreview")
                    tryVerify(() => preview.ready)
                    const scene = preview.loadedScene
                    const sampleField = findChild(scene.loadedTheme, "authField")
                    const sampleMessage = findChild(scene.loadedTheme, "lockMessage")
                    verify(sampleField !== null && sampleMessage !== null)
                    const sample = sampleField.context
                    tryCompare(sample.auth.input, "text", show === "typing" || show === "with-field" ? "sample" : "")
                    const native = findChild(sampleField, "authNativeInput")
                    verify(native !== null)
                    tryCompare(native, "text", show === "typing" || show === "with-field" ? "sample" : "")
                    compare(native.displayText.length, show === "typing" || show === "with-field" ? 6 : 0,
                        "native preview editor repaints the sample dots in both directions")
                    compare(sample.auth.passwordRejected, show === "after-failure")
                    compare(sample.auth.isError, show === "after-failure")
                    compare(sample.auth.status, show === "after-failure" ? sample.labels.authFailed : "")
                    compare(findChild(scene.loadedTheme, "statusText").text,
                        show === "after-failure" ? sample.labels.authFailed : "")
                    compare(sampleMessage.shown, show !== "off")
                    verify(!scene.enabled, "preview remains non-interactive")
                }
            } finally {
                Harness.edit("theme", savedTheme)
                Harness.edit("randomTheme", savedRandom)
                Harness.edit("lockScreen.message.text", savedText)
                Harness.edit(key, savedShow)
                tryVerify(() => !Harness.hasUnsavedEdits)
            }
        }

        function verifyChoiceLabelsFit(item) {
            if ("truncated" in item)
                verify(!item.truncated, "Choice label fits: " + item.text)
            for (const child of item.children)
                verifyChoiceLabelsFit(child)
        }
        function test_message_choice_widths_data() {
            return [{tag: "standard", width: 920, height: 760, columns: 3},
                    {tag: "minimum", width: 640, height: 480, columns: 2}]
        }
        function test_message_choice_widths(size) {
            const app = messageWindow.createObject(root, {visible: true})
            verify(app !== null)
            try {
                verify(Harness.resizeSurface(app.contentItem, size.width, size.height))
                const page = findChild(app.contentItem, "lockPage")
                verify(page !== null)
                page.live = false
                const tiles = ["off", "always", "with-field", "typing", "after-failure"]
                    .map(show => findChild(page, "messageShow_" + show))
                verify(tiles.every(tile => tile !== null))
                verify(waitForPolish(app))
                compare(tiles[0].parent.columns, size.columns)
                for (const tile of tiles) {
                    fuzzyCompare(tile.width, tiles[0].width, 0.5, "All message choices have equal widths")
                    verifyChoiceLabelsFit(tile.contentItem)
                }
            } finally {
                app.destroy()
                wait(0)
            }
        }

        function test_color_picker_data() {
            return [{tag: "standard", width: 920, height: 760, compact: false},
                    {tag: "minimum", width: 640, height: 480, compact: true}]
        }

        function test_color_picker(size) {
            const drawer = findChild(lock, "colorDrawer")
            const solid = findChild(lock, "chainTile_solid")
            const option = findChild(lock, "chainAction_solid")
            const named = name => findChild(drawer.contentItem, name)
            const field = name => findChild(named(name), "fieldEditor")
            const previousWidth = root.width
            const previousHeight = root.height
            const previousMode = Harness.controls.fallbackBackground.value.mode
            const previousColor = Harness.controls.backgroundColor.value
            function openPicker() {
                tryCompare(option, "enabled", true)
                reveal(option)
                verify(waitForPolish(root.Window.window))
                mouseClick(option)
                tryCompare(drawer, "opened", true)
            }
            function write(editor, value) {
                editor.forceActiveFocus(Qt.TabFocusReason)
                editor.selectAll()
                for (const digit of value) keyClick(digit)
            }
            try {
                root.width = size.width
                root.height = size.height
                verify(Harness.resizeSurface(root, size.width, size.height))
                if (size.compact) {
                    // Wait for the prior row's CLI restoration before enqueueing a local edit.
                    tryCompare(findChild(lock, "chainTile_" + previousMode), "selected", true)
                    tryVerify(() => Harness.controls.backgroundColor.value === previousColor)
                    Harness.chooseSolidColor("#2E1214")
                    tryVerify(() => Harness.recentColors.colors[0] === "#2E1214", 5000,
                        "Accepted compact fixture colour is present in Recent")
                }
                Harness.externalEdit("backgroundColor", '"#80101A33"')
                Harness.externalEdit("fallbackBackground.mode", '"solid"')
                tryCompare(solid, "selected", true)
                tryVerify(() => solid.Accessible.description.includes("Midnight, #101A33"))
                verify(findChild(lock, "chainThumb_solid").visible)
                openPicker()
                const plane = named("colorPlane"), hue = named("hueStrip"), now = named("colorNow")
                const done = named("applyColor"), cancel = named("cancelColor")
                const tones = named("darkTones"), recent = named("recentColors")
                const hex = field("hexField"), red = field("rgbRed"), green = field("rgbGreen"), blue = field("rgbBlue")
                const viewport = named("drawerViewport"), preview = named("colorPickerThemePreview")
                compare(drawer.width, size.compact ? 640 : 450)
                compare(drawer.twoColumn, size.compact)
                fuzzyCompare(plane.width, size.compact ? 300 : 402, 1)
                compare(plane.height, size.compact ? 112 : 150)
                tryVerify(() => viewport.contentHeight <= viewport.height, 3000,
                    `Viewport ${viewport.height}, content ${viewport.contentHeight}, drawer ${drawer.height}, footer ${named("drawerFooter").height}`)
                compare(hex.text, "#101A33")
                verify(Qt.colorEqual(preview.backgroundColor, "#101A33"))
                compare(String(preview.fixture.backdrop), "")
                const sample = preview.fixture.clock.now.getTime()
                verify(plane.activeFocus && !plane.visualFocus)
                verify(!now.enabled)
                compare(recent.activeFocusOnTab, size.compact)
                compare(tones.selectedIndex, 3)
                const revision = Harness.settingsRevision()

                const saturation = plane.saturation, brightness = plane.value
                keyClick(Qt.Key_Right)
                fuzzyCompare(plane.saturation, saturation + 0.01, 0.00001)
                keyClick(Qt.Key_Left, Qt.ShiftModifier)
                fuzzyCompare(plane.saturation, saturation - 0.09, 0.00001)
                keyClick(Qt.Key_Up)
                fuzzyCompare(plane.value, brightness + 0.01, 0.00001)
                keyClick(Qt.Key_PageUp)
                fuzzyCompare(plane.value, brightness + 0.11, 0.00001)
                keyClick(Qt.Key_Down, Qt.ShiftModifier)
                fuzzyCompare(plane.value, brightness + 0.01, 0.00001)
                keyClick(Qt.Key_Tab)
                verify(hue.activeFocus)
                keyClick(Qt.Key_Home); compare(hue.value, 0)
                keyClick(Qt.Key_Up, Qt.ShiftModifier); compare(hue.value, 10)
                keyClick(Qt.Key_Left); compare(hue.value, 9)
                keyClick(Qt.Key_End); compare(hue.value, 359)
                compare(preview.fixture.clock.now.getTime(), sample)
                tryCompare(Harness, "hasUnsavedEdits", true)
                verify(!Harness.requestWindowClose())

                named("drawerClose").forceActiveFocus(Qt.TabFocusReason)
                for (const control of [now, plane, hue, hex, red, green, blue, tones]) {
                    keyClick(Qt.Key_Tab)
                    verify(control.activeFocus, control.objectName)
                }
                if (recent.activeFocusOnTab) {
                    keyClick(Qt.Key_Tab)
                    verify(recent.activeFocus)
                }
                keyClick(Qt.Key_Tab); verify(cancel.activeFocus)
                keyClick(Qt.Key_Tab); verify(done.activeFocus)
                tones.forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_End); keyClick(Qt.Key_Space)
                compare(hex.text, "#2E1214")
                compare(tones.selectedIndex, 7)
                if (size.compact) compare(recent.selectedIndex, 0)
                now.forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_Return)
                compare(hex.text, "#101A33")
                verify(!now.enabled)

                const marker = findChild(plane, "colorPlaneMarker")
                mousePress(plane, Math.round(plane.width / 2), 15)
                tryCompare(marker, "width", 28)
                mouseMove(plane, Math.round(plane.width * 0.75), Math.round(plane.height / 2))
                fuzzyCompare(plane.saturation, 0.75, 0.01)
                fuzzyCompare(plane.value, 0.5, 0.01)
                mouseRelease(plane, Math.round(plane.width * 0.75), Math.round(plane.height / 2))
                tryCompare(marker, "width", 20)
                mouseClick(now)
                compare(hex.text, "#101A33")

                write(hex, "#1A2G33")
                keyClick(Qt.Key_Tab)
                compare(named("hexField").error, "Needs 6 hex digits")
                verify(!done.enabled)
                verify(Qt.colorEqual(preview.backgroundColor, "#101A33"))
                compare(drawer.twoColumn, size.compact)
                verify(viewport.contentHeight <= viewport.height)
                hex.forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_Escape)
                verify(drawer.opened && done.enabled)
                compare(hex.text, "#101A33")
                write(hex, "#abc"); keyClick(Qt.Key_Return)
                compare(hex.text, "#AABBCC")
                write(red, "256"); keyClick(Qt.Key_Return)
                compare(named("rgbRed").error, "0 to 255")
                compare(hex.text, "#19BBCC") // The valid prefix 25 applied live.
                keyClick(Qt.Key_Escape)
                compare(red.text, "25")
                write(hex, "223b4d")
                compare(hex.text, "#223B4D")
                verify(Qt.colorEqual(preview.backgroundColor, "#223B4D"))
                mouseClick(cancel)
                tryCompare(drawer, "visible", false)
                compare(Harness.settingsRevision(), revision)
                compare(Harness.saved("backgroundColor"), "#80101A33")
                tryVerify(() => !Harness.hasUnsavedEdits)

                option.forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_Space)
                tryCompare(drawer, "opened", true)
                write(hex, "#9A9B9C")
                keyClick(Qt.Key_Escape)
                tryCompare(drawer, "visible", false)
                compare(Harness.settingsRevision(), revision)
                verify(solid.selected)
            } finally {
                drawer.close()
                tryCompare(drawer, "visible", false)
                Harness.externalEdit("backgroundColor", JSON.stringify(previousColor))
                Harness.externalEdit("fallbackBackground.mode", JSON.stringify(previousMode))
                tryCompare(findChild(lock, "chainTile_" + previousMode), "selected", true)
                tryVerify(() => Harness.controls.backgroundColor.value === previousColor)
                root.width = previousWidth
                root.height = previousHeight
                Harness.releaseSurface(root)
            }
        }

        function test_background_chain_geometry_and_switch() {
            const heading = findChild(lock, "fallbackBackgroundRow")
            const panel = findChild(lock, "backgroundPanel")
            const icon = findChild(heading, "settingLeadingIcon")
            const video = findChild(panel, "viewPlayVideo")
            const battery = findChild(panel, "viewPlayVideoOnBattery")
            const kinds = ["video", "still", "desktop", "image", "solid"]
            const edge = item => item.mapToItem(panel, 0, 0).x
            const top = item => item.mapToItem(panel, 0, 0).y
            const axis = item => item.mapToItem(panel, item.width / 2, item.height / 2).x
            const base = findChild(panel, "chainTile_video")
            const mode = Harness.saved("fallbackBackground")?.mode ?? "desktop"
            try {
                let previous = null
                for (const kind of kinds) {
                    const tile = findChild(panel, "chainTile_" + kind)
                    const thumbnail = findChild(panel, "chainThumb_" + kind)
                    const node = findChild(panel, "chainNode_" + kind)
                    fuzzyCompare(axis(node), axis(icon), 1)
                    fuzzyCompare(edge(tile), edge(base), 1)
                    fuzzyCompare(tile.width, base.width, 1)
                    const inside = thumbnail.mapToItem(tile, 0, 0)
                    compare(thumbnail.width, 64)
                    compare(thumbnail.height, 40)
                    fuzzyCompare(inside.x, inside.y, 1)
                    fuzzyCompare(inside.y, tile.height - inside.y - thumbnail.height, 1)
                    if (previous) fuzzyCompare(top(tile) - top(previous) - previous.height, 8, 1)
                    previous = tile
                }
                const desktop = findChild(panel, "chainTile_desktop")
                const color = findChild(panel, "chainTile_solid")
                Harness.externalEdit("fallbackBackground.mode", '"desktop"')
                tryVerify(() => desktop.selected && !Harness.controls.fallbackBackground.inherited
                    && Harness.saved("fallbackBackground").mode === "desktop")
                compare(desktop.Accessible.name, "Start with Desktop wallpaper")
                verify(desktop.focusPolicy & Qt.TabFocus)
                verify(!(color.focusPolicy & Qt.TabFocus))
                reveal(desktop)
                desktop.forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_End)
                tryCompare(color, "selected", true)
                tryVerify(() => video.enabled && Harness.saved("fallbackBackground").mode === "solid")
                tryCompare(color, "activeFocus", true)
                tryCompare(color, "visualFocus", true)
                reveal(video)
                tryCompare(video, "checked", true)
                mouseClick(video.actions[0])
                tryVerify(() => Harness.saved("lockScreen.video.enabled") === false)
                tryCompare(battery, "enabled", false)
                tryCompare(findChild(panel, "viewStillOnBattery"), "enabled", false)
                compare(findChild(panel, "chainTile_video").Accessible.description, "Off")
                tryVerify(() => !Harness.controls["lockScreen.video.enabled"].pending && !Harness.hasUnsavedEdits,
                          5000, "Settings must confirm its own revision before the fixture writes another")
            } finally {
                Harness.externalEdit("lockScreen.video.enabled", "true")
                Harness.externalEdit("fallbackBackground.mode", JSON.stringify(mode))
                tryVerify(() => Harness.controls["lockScreen.video.enabled"].on
                    && !Harness.controls["lockScreen.video.enabled"].inherited
                    && Harness.controls.fallbackBackground.value.mode === mode && !Harness.hasUnsavedEdits)
            }
        }

        function test_battery_still_switch_and_background_chain() {
            const panel = findChild(lock, "backgroundPanel")
            const stills = findChild(panel, "viewStillOnBattery")
            const battery = findChild(panel, "viewPlayVideoOnBattery")
            const videoRow = findChild(panel, "chainTile_video")
            const originalSources = Harness.saved("sources") ?? []
            const originalFallback = Harness.saved("fallbackBackground") ?? {mode: "desktop", imagePath: ""}
            const originalBattery = Harness.saved("lockScreen.video.onBattery") ?? true
            const originalStills = Harness.saved("lockScreen.video.stillOnBattery") ?? false
            const image = Harness.makePreviewImage()
            const local = [{id: "local-battery", type: "file", name: "Local fixture", source: image}]
            try {
                Harness.externalEdit("lockScreen.video.onBattery", "false")
                Harness.externalEdit("lockScreen.video.stillOnBattery", "false")
                tryCompare(stills, "checked", false)
                tryCompare(battery, "checked", false)
                reveal(stills)
                mouseClick(stills.actions[0])
                tryVerify(() => Harness.saved("lockScreen.video.stillOnBattery") === true && !Harness.hasUnsavedEdits)
                compare(battery.enabled, false)
                compare(battery.detail, "Video stills are used on battery")
                compare(Harness.saved("lockScreen.video.onBattery"), false)

                Harness.externalEdit("sources", JSON.stringify(local))
                tryVerify(() => lock.videoFacts.localOnly)
                for (const mode of ["still", "desktop", "image", "solid"]) {
                    Harness.restoreOverviewFixture()
                    Harness.externalEdit("fallbackBackground", JSON.stringify({mode, imagePath: image}))
                    tryCompare(lock, "fallbackMode", mode)
                    if (mode === "image")
                        tryVerify(() => !!String(lock.backgroundFacts.imageUrl ?? ""))
                    Harness.publishOverviewFixture({Observations: {power: "battery"}}, [], [], false)
                    compare(lock.chain.video, "battery-stills")
                    compare(videoRow.Accessible.description, "Stills on battery")
                    const cover = findChild(panel, "chainTile_" + lock.chain.picture)
                    compare(cover.Accessible.description, "Until video stills load")
                    if (mode === "still")
                        compare(findChild(panel, "chainTile_still").Accessible.description, "Skipped: Local videos do not have saved stills")
                    if (mode === "image" || mode === "solid")
                        compare(lock.chain.picture, mode)
                }

                Harness.restoreOverviewFixture()
                Harness.externalEdit("sources", "[]")
                tryVerify(() => !lock.videoFacts.clipsReady)
                Harness.publishOverviewFixture({Observations: {power: "battery"}}, [], [], false)
                compare(lock.chain.video, "no-clips")
                compare(videoRow.Accessible.description, "Skipped: No clips downloaded yet")
                verify(findChild(panel, "chainTile_solid").Accessible.description.startsWith("Shows now"))
                Harness.restoreOverviewFixture()

                reveal(stills)
                mouseClick(stills.actions[0])
                tryVerify(() => Harness.saved("lockScreen.video.stillOnBattery") === false && !Harness.hasUnsavedEdits)
                tryCompare(battery, "enabled", true)
                compare(battery.checked, false)
            } finally {
                Harness.restoreOverviewFixture()
                Harness.externalEdit("sources", JSON.stringify(originalSources))
                Harness.externalEdit("fallbackBackground", JSON.stringify(originalFallback))
                Harness.externalEdit("lockScreen.video.onBattery", JSON.stringify(originalBattery))
                Harness.externalEdit("lockScreen.video.stillOnBattery", JSON.stringify(originalStills))
                tryCompare(stills, "checked", originalStills)
                tryCompare(battery, "checked", originalBattery)
            }
        }

        function test_foreign_theme_imports_data() {
            return [{tag: "copied-builtin", legacy: false}, {tag: "legacy-root", legacy: true}]
        }

        function test_foreign_theme_imports(data) {
            const fixture = Harness.foreignPreview(data.legacy)
            verify(String(fixture.themeUrl).includes("/themes/"))
            const preview = createTemporaryObject(foreignPreview, root, {fixture})
            verify(preview)
            tryCompare(preview, "ready", true)
            const theme = preview.loadedScene.loadedTheme
            if (data.legacy)
                verify(findChild(theme, "legacyEditor"))
            else
                verify(theme.previewFontsReady)
        }

        function test_preview_lifetime_repeated() {
            const clockwork = Harness.foreignPreview(false)
            const legacy = Harness.foreignPreview(true)
            for (let cycle = 0; cycle < 3; ++cycle) {
                const preview = createTemporaryObject(foreignPreview, root, {fixture: clockwork})
                verify(preview)
                tryCompare(preview, "ready", true)
                preview.fixture = legacy
                tryVerify(() => preview.ready && !!findChild(preview.loadedScene.loadedTheme, "legacyEditor"))
                preview.visible = false
                tryCompare(preview, "loadedScene", null)
                preview.visible = true
                tryCompare(preview, "ready", true)
                preview.fixture = clockwork
                tryVerify(() => preview.ready && preview.loadedScene.loadedTheme.previewFontsReady)
                preview.destroy()
                wait(0) // Process deferred QML destruction, not a performance check.
            }
        }

        function test_builtin_edit_reset_dialog_data() {
            return [{tag: "Macintosh", name: "Macintosh.qml"}, {tag: "Minimal", name: "Minimal.qml"}]
        }

        function test_builtin_edit_reset_dialog(data) {
            const name = data.name
            const before = lock.fixedTheme
            const drawer = findChild(lock, "resetThemeDrawer")
            const action = () => findChild(lock, "themeAction_" + name)
            const copied = () => lock.themes.find(row => row.name === name).userCopy
            const preview = findChild(lock, "lockLivePreview")
            function activateAction() {
                const button = action()
                reveal(button)
                button.forceActiveFocus(Qt.TabFocusReason)
                verify(button.activeFocus)
                keyClick(Qt.Key_Space)
            }
            function openReset() {
                activateAction()
                tryCompare(drawer, "opened", true)
                compare(drawer.title, "Reset " + data.tag + "?")
                tryCompare(findChild(drawer.contentItem, "cancelThemeReset"), "activeFocus", true)
            }
            verify(!copied())
            try {
                Harness.externalEdit("theme", JSON.stringify(name))
                tryVerify(() => Harness.saved("theme") === name && Harness.controls.theme.value === name)
                for (let cycle = 0; cycle < 3; ++cycle) {
                    tryCompare(action(), "glyph", "pencil")
                    activateAction()
                    tryVerify(copied)
                    tryCompare(action(), "glyph", "rotate-ccw")
                    tryVerify(() => preview.ready && !!preview.fixture.userTheme)
                    if (cycle === 0) {
                        openReset()
                        keyClick(Qt.Key_Space)
                        tryCompare(drawer, "opened", false)
                        verify(copied())
                    }
                    openReset()
                    mouseClick(findChild(drawer.contentItem, "confirmThemeReset"))
                    tryCompare(drawer, "opened", false)
                    tryVerify(() => !copied() && preview.ready && !preview.fixture.userTheme)
                }
                tryCompare(action(), "glyph", "pencil")
            } finally {
                drawer.close()
                tryCompare(drawer, "visible", false)
                if (copied()) Harness.removeUserTheme(name, lock.themes.find(row => row.name === name).version)
                if (lock.fixedTheme !== before)
                    chooseTheme(before)
                tryVerify(() => !Harness.controls.theme.pending)
            }
        }

        function test_reset_keeps_a_copy_replaced_after_the_question() {
            const name = "Macintosh.qml"
            const drawer = findChild(lock, "resetThemeDrawer")
            const copy = () => lock.themes.find(row => row.name === name)
            function askAndConfirm(meanwhile) {
                lock.editOrResetTheme(copy())
                tryCompare(drawer, "opened", true)
                meanwhile()
                mouseClick(findChild(drawer.contentItem, "confirmThemeReset"))
                tryCompare(drawer, "opened", false)
            }
            verify(!copy().userCopy)
            try {
                Harness.writePreviewTheme(name, "red")
                tryVerify(() => copy().userCopy)
                const asked = copy().version
                askAndConfirm(() => Harness.writePreviewTheme(name, "blue"))
                compare(lock.themeActionMessage, "Could not reset Macintosh.")
                tryVerify(() => copy().userCopy && copy().version !== asked)
                // Asking again covers the version that is there now.
                askAndConfirm(() => {})
                compare(lock.themeActionMessage, "")
                tryVerify(() => !copy().userCopy)
            } finally {
                drawer.close()
                tryCompare(drawer, "visible", false)
                Harness.writePreviewTheme(name, "")
                tryVerify(() => !copy().userCopy)
            }
        }

        function test_details_selection_and_preview() {
            const placement = findChild(lock, "detailsPosition_name_top-right")
            const captionCenter = findChild(lock, "detailsPosition_caption_center")
            const nameSwitch = findChild(lock, "detailsSwitch_name")
            const captionSwitch = findChild(lock, "detailsSwitch_caption")
            verify(findChild(lock, "detailsPosition_name_bottom-left").checked)
            verify(findChild(lock, "detailsPosition_caption_bottom-right").checked)
            verify(placement.enabled)
            placement.forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Space)
            tryVerify(() => Harness.saved("lockScreen.details.name.position") === "top-right")
            compare(lock.selectedFixture.details.name.position, "top-right")
            compare(lock.selectedFixture.details.caption.position, "bottom-right")

            captionCenter.forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Space)
            tryVerify(() => Harness.saved("lockScreen.details.caption.position") === "center")
            compare(lock.selectedFixture.details.caption.position, "center")
            compare(lock.selectedFixture.details.name.position, "top-right")
            for (const [cell, key] of [[nameSwitch, "name"], [captionSwitch, "caption"]]) {
                cell.actions[0].forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_Space)
                tryVerify(() => Harness.saved("lockScreen.details." + key + ".show") === false)
                verify(!lock.selectedFixture.details[key].show)
                keyClick(Qt.Key_Space)
                tryVerify(() => Harness.saved("lockScreen.details." + key + ".show") === true)
                const defaultPosition = key === "name" ? "bottom-left" : "bottom-right"
                Harness.edit("lockScreen.details." + key + ".position", defaultPosition)
                tryVerify(() => Harness.saved("lockScreen.details." + key + ".position") === defaultPosition)
            }
        }

        function test_match_desktop_appearance_saves_boolean() {
            const key = "lockScreen.matchDesktopAppearance"
            const row = findChild(lock, "viewMatchDesktopAppearance")
            reveal(row)
            tryCompare(row, "checked", false)
            compare(row.title, "Match videos to desktop appearance")
            compare(row.detail, "Night videos in dark mode, daytime videos in light mode")
            const toggle = row.actions[0]
            toggle.forceActiveFocus(Qt.TabFocusReason)
            verify(toggle.activeFocus)
            keyClick(Qt.Key_Space)
            tryCompare(row, "checked", true)
            tryVerify(() => Harness.saved(key) === true)
            tryCompare(toggle, "enabled", true)
            toggle.forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Space)
            tryCompare(row, "checked", false)
            tryVerify(() => Harness.saved(key) === false)
        }

        function test_preview_uses_configured_fallback() {
            const image = Harness.makePreviewImage()
            Harness.externalEdit("fallbackBackground", JSON.stringify({mode: "image", imagePath: image}))
            tryVerify(() => decodeURIComponent(String(lock.selectedFixture.backdrop)) === "file://" + image)
            tryCompare(findChild(lock, "lockLivePreview"), "ready", true)
            Harness.externalEdit("fallbackBackground.mode", '"solid"')
            tryVerify(() => String(lock.selectedFixture.backdrop) === "")
        }

        function test_random_preview_does_not_write_fixed_theme() {
            chooseTheme("Macintosh.qml")
            const row = findChild(lock, "viewRandomTheme")
            const chip = findChild(lock, "randomThemeChip")
            const hero = findChild(lock, "randomPreviewTitle")
            reveal(row)
            compare(row.title, "Random theme for each lock")
            verify(!row.checked && !chip.visible)
            const toggle = row.actions[0]
            toggle.forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Space)
            tryVerify(() => Harness.saved("randomTheme") === true)
            verify(chip.visible)
            compare(chip.text, "Random")
            verify(hero.visible)
            compare(hero.text, "Random - previewing Macintosh")

            const minimal = findChild(lock, "viewTheme_Minimal.qml")
            const fontGrid = findChild(lock, "clockFontGrid")
            reveal(minimal)
            mouseClick(minimal)
            tryCompare(lock, "selectedTheme", "Minimal.qml")
            tryCompare(fontGrid, "visible", false)
            compare(Harness.saved("theme"), "Macintosh.qml")
            compare(hero.text, "Random - previewing Minimal")

            Harness.writePreviewTheme("Custom.qml", "#008000")
            tryVerify(() => lock.themes.some(theme => theme.name === "Custom.qml"))
            const custom = findChild(lock, "viewTheme_Custom.qml")
            reveal(custom)
            mouseClick(custom)
            tryCompare(lock, "selectedTheme", "Custom.qml")
            verify(!custom.selected)
            compare(Harness.saved("theme"), "Macintosh.qml")
            compare(hero.text, "Random - previewing Custom")
            const preview = findChild(lock, "lockLivePreview")
            tryVerify(() => preview.ready && preview.loadedScene.loadedTheme.objectName === "liveUserFixture")
            Harness.writePreviewTheme("Custom.qml", "")
            tryVerify(() => !lock.themes.some(theme => theme.name === "Custom.qml"))

            const tile = findChild(lock, "viewTheme_Windows7.qml")
            reveal(tile)
            mouseClick(tile)
            tryCompare(lock, "selectedTheme", "Windows7.qml")
            tryCompare(fontGrid, "visible", true)
            compare(hero.text, "Random - previewing Windows 7")
            for (const theme of lock.themes) verify(!findChild(lock, "viewTheme_" + theme.name).selected)
            pick("Inter")
            compare(lock.selectedFixture.theme, "Windows7.qml")
            compare(lock.selectedFixture.clockFonts.Windows7, "Inter")
            compare(Harness.saved("theme"), "Macintosh.qml")
            pick("")

            reveal(row)
            toggle.forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Space)
            tryVerify(() => Harness.saved("randomTheme") === false)
            verify(!chip.visible && !hero.visible)
            compare(lock.selectedTheme, "Macintosh.qml")
            verify(findChild(lock, "viewTheme_Macintosh.qml").selected)
        }

        function fontTile(choice) {
            return findChild(lock, "clockFont_" + (choice || lock.defaultFont))
        }

        function reveal(item) {
            verify(item, "expected a reachable control")
            // Replacing the theme model recreates delegates before the grid
            // positions them. Scroll and click only after layout has run.
            verify(waitForPolish(root.Window.window))
            const flick = lock.contentItem
            const y = item.mapToItem(flick.contentItem, 0, item.height / 2).y
            flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, y - flick.height / 2))
            verify(waitForPolish(root.Window.window))
            tryVerify(() => {
                const top = item.mapToItem(lock, 0, 0)
                return top.y >= -1 && top.y + item.height <= lock.height + 1
            })
        }

        function chooseTheme(name) {
            const tile = findChild(lock, "viewTheme_" + name)
            reveal(tile)
            mouseClick(tile)
            tryCompare(lock, "selectedTheme", name)
            verify(tile.selected)
            tryVerify(() => Harness.saved("theme") === name)
        }

        function verifySelection(choice) {
            choice = choice || lock.defaultFont
            tryCompare(lock, "currentFont", choice)
            for (const family of lock.fontTiles) {
                const tile = fontTile(family)
                compare(tile.selected, choice === family)
                compare(tile.background.border.color, choice === family ? VF.Viewfinder.accent : VF.Viewfinder.line)
            }
        }

        function pick(choice) {
            const tile = fontTile(choice)
            reveal(tile)
            mouseClick(tile)
            verifySelection(choice)
            const key = "lockScreen.clockFonts." + lock.selectedTheme.replace(/\.qml$/, "")
            const saved = !choice || choice === lock.defaultFont ? "" : choice
            tryVerify(() => Harness.saved(key) === saved)
            tryCompare(Harness, "hasUnsavedEdits", false)
        }

        function test_font_grid_data() {
            // Page widths after the actual compact/regular rail (84/104 px).
            return [{tag: "640px", width: 556, height: 480}, {tag: "920px", width: 816, height: 760}]
        }

        function test_font_grid(data) {
            root.width = data.width
            root.height = data.height
            tryCompare(Harness, "panel", "settings")
            tryVerify(() => lock.catalogue.length === 16 && lock.themes.length >= 6)
            Harness.externalEdit("formats.region", '"en_US"')
            Harness.externalEdit("formats.clock", '"12"')
            tryVerify(() => Harness.formats.locale === "en_US" && Harness.formats.clock === "12")
            verify(!lock.live)
            tryCompare(findChild(lock, "lockLivePreview"), "ready", true)
            // Outfit must also load in the picker without a Clockwork scene.
            lock.visible = false
            try {
                Harness.edit("theme", "Clockwork.qml")
                tryCompare(lock, "selectedTheme", "Clockwork.qml")
                verify(!findChild(lock, "lockLivePreview").ready)
                const outfit = fontTile("")
                tryCompare(outfit, "faceReady", true)
                tryVerify(() => outfit.resolvedFamily.startsWith("Outfit"))
                compare(outfit.text, "Outfit")
                verify(!findChild(outfit, "clockFontDefault").visible, "hidden page cannot show a label")
                compare(outfit.face.weight, Font.Black)
                verifySelection("")
                tryCompare(Harness, "hasUnsavedEdits", false)
            } finally { lock.visible = true }

            chooseTheme("Windows7.qml")
            const baseline = fontTile("")
            compare(baseline.face.descriptor.family, "Segoe UI, Ubuntu, sans-serif")
            compare(baseline.resolvedFamily, windowsFace.family)
            compare(baseline.face.weight, Font.DemiBold)
            compare(baseline.text, "System font")
            verifySelection("")
            const grid = findChild(lock, "clockFontGrid")
            for (const family of lock.fontTiles) {
                const tile = fontTile(family)
                tryCompare(tile, "faceReady", true)
                reveal(tile)
                verify(tile.visible && tile.enabled)
                const top = tile.mapToItem(grid, 0, 0)
                verify(top.x >= -1 && top.x + tile.width <= grid.width + 1)
                if (family !== "System font") {
                    compare(tile.text, family)
                    verify(tile.face.name.startsWith(family), tile.face.name + " is not " + family)
                    tryCompare(tile, "resolvedFamily", tile.face.name)
                }
                for (const name of ["clockFontLabel", "clockFontSpecimen"]) {
                    const line = findChild(tile, name)
                    verify(line.visible && line.text.length > 0 && !line.truncated, tile.text + " " + name)
                    verify(line.contentWidth <= line.width + 1, tile.text + " " + name)
                    const corner = line.mapToItem(tile, 0, 0)
                    verify(corner.x >= tile.leftPadding - 1 && corner.x + line.width <= tile.width - tile.rightPadding + 1)
                    verify(corner.y >= tile.topPadding - 1 && corner.y + line.height <= tile.height - tile.bottomPadding + 1)
                }
            }
            verify(baseline.resolvedFamily !== fontTile("Barlow Condensed").resolvedFamily)
            compare(grid.columnsFor(320, 100, 8, 17), 3)
            compare(grid.columnsFor(315, 100, 8, 17), 2)
            compare(grid.columnsFor(60, 100, 8, 17), 1)
            compare(grid.columnsFor(1000, 100, 8, 2), 2)
            compare(grid.columns, grid.columnsFor(grid.width, grid.widestTile, grid.columnSpacing, 18))
            verify(grid.columns > 1 && grid.columns < 8)
            chooseTheme("Minimal.qml")
            tryCompare(grid, "visible", false)
            chooseTheme("Macintosh.qml")
            tryCompare(grid, "visible", true)
        }

        function test_font_grid_follows_the_selected_themes_clock() {
            const name = "Minimal.qml"
            const grid = findChild(lock, "clockFontGrid")
            const preview = findChild(lock, "lockLivePreview")
            const row = () => lock.themes.find(theme => theme.name === name)
            try {
                chooseTheme("Macintosh.qml")
                tryCompare(grid, "visible", true)
                chooseTheme(name)
                tryCompare(grid, "visible", false)

                verify(Harness.copyBuiltinTheme(name))
                tryVerify(() => row().userCopy)
                verify(!grid.visible, "an unchanged copy draws no clock either")

                Harness.writePreviewTheme(name, "clock")
                tryCompare(grid, "visible", true)
                pick("Inter")
                tryVerify(() => preview.ready
                    && findChild(preview.loadedScene.loadedTheme, "addedClock")?.font.family === "Inter")
                pick("")

                Harness.writePreviewTheme(name, "")
                tryVerify(() => !row().userCopy)
                tryCompare(grid, "visible", false)
            } finally {
                Harness.writePreviewTheme(name, "")
                tryVerify(() => !row().userCopy)
                chooseTheme("Macintosh.qml")
            }
        }

        function test_font_grid_shrinks_with_viewport() {
            const grid = findChild(lock, "clockFontGrid")
            const lastWidth = root.width
            const lastHeight = root.height
            try {
                root.width = 816
                root.height = 760
                chooseTheme("MaterialYou.qml")
                tryVerify(() => grid.columns >= 4)
                root.width = 556
                root.height = 480
                tryVerify(() => {
                    const right = grid.mapToItem(lock, grid.width, 0).x
                    return right <= lock.width && grid.columns < 4
                }, 5000, "Grid must fit the viewport after reducing its width, not only fit its own tiles")
            } finally {
                root.width = lastWidth
                root.height = lastHeight
                chooseTheme("Macintosh.qml")
            }
        }

        function fontGridSnapshot(grid) {
            return grid.children.filter(child => child.objectName.startsWith("clockFont_")).map(tile => ({
                label: tile.text, x: tile.x, y: tile.y, width: tile.width, height: tile.height
            }))
        }

        function test_font_grid_stays_put_across_themes_data() {
            return test_font_grid_data()
        }

        function test_font_grid_stays_put_across_themes(data) {
            root.width = data.width
            root.height = data.height
            tryVerify(() => lock.catalogue.length === 16 && lock.themes.length >= 6)
            const defaults = [["Macintosh.qml", "Bebas Neue"], ["Clockwork.qml", "Outfit"],
                ["Enfield.qml", "Orbitron"], ["MaterialYou.qml", "Google Sans"], ["Windows7.qml", "System font"]]
            const grid = findChild(lock, "clockFontGrid")
            chooseTheme(defaults[0][0])
            const ordered = [...lock.catalogue.map(entry => entry.family), "Outfit", "System font"]
            tryVerify(() => ordered.every(family => fontTile(family)?.faceReady))
            tryVerify(() => grid.height === grid.implicitHeight)
            verify(waitForRendering(grid))
            tryVerify(() => fontGridSnapshot(grid).every(tile => tile.width > 0 && tile.height > 0))
            const initial = fontGridSnapshot(grid)
            const columns = grid.columns
            const width = grid.widestTile
            try {
                for (const [theme, family] of [...defaults.slice(1), defaults[0]]) {
                    chooseTheme(theme)
                    verify(waitForRendering(grid))
                    compare(JSON.stringify(fontGridSnapshot(grid)), JSON.stringify(initial), theme)
                    compare(grid.columns, columns)
                    compare(grid.widestTile, width)
                    verifySelection(family)
                    for (const option of ordered)
                        compare(findChild(fontTile(option), "clockFontDefault").visible, option === family)
                }
                compare(initial.map(tile => tile.label), ordered)
                compare(initial.filter(tile => tile.label === "Bebas Neue").length, 1)
            } finally {
                chooseTheme("Macintosh.qml")
            }
        }

        function test_font_grid_time_does_not_change_columns() {
            Harness.externalEdit("formats.region", '"en_US"')
            Harness.externalEdit("formats.clock", '"12"')
            const reference = new Date(2026, 0, 1, 12, 58)
            tryVerify(() => Harness.formats.locale === "en_US" && Harness.formats.clock === "12")
            compare(lock.fontReference, Harness.clockFontSample(reference))
            verify(lock.fontReference.toLowerCase().includes("pm"))
            const grid = findChild(lock, "clockFontGrid")
            const width = grid.widestTile
            const columns = grid.columns
            const currentMinute = new Date()
            const otherMinute = new Date(currentMinute)
            otherMinute.setMinutes(currentMinute.getMinutes() - 1)
            lock.fontSampleTime = otherMinute
            compare(findChild(fontTile(""), "clockFontSpecimen").text, Harness.clockFontSample(otherMinute))
            compare(grid.widestTile, width)
            compare(grid.columns, columns)
            lock.fontSampleTime = currentMinute
            compare(findChild(fontTile(""), "clockFontSpecimen").text, Harness.clockFontSample(currentMinute))
            compare(grid.widestTile, width)
            compare(grid.columns, columns)
            Harness.externalEdit("formats.clock", '"24"')
            tryVerify(() => Harness.formats.clock === "24")
            compare(lock.fontReference, Harness.clockFontSample(reference))
            verify(!lock.fontReference.toLowerCase().includes("pm"))
        }

        function test_preview_and_per_theme_fonts() {
            chooseTheme("Macintosh.qml")
            verifySelection("")
            pick("Outfit")
            tryVerify(() => findChild(fontTile("Outfit"), "clockFontSpecimen").font.family.startsWith("Outfit"))
            pick("System font")
            pick("Inter")
            compare(fontTile("Inter").resolvedFamily, "Inter Variable")
            chooseTheme("Clockwork.qml")
            verifySelection("")
            pick("Rubik")
            compare(Harness.saved("lockScreen.clockFonts.Macintosh"), "Inter")
            chooseTheme("Macintosh.qml")
            verifySelection("Inter")
            chooseTheme("Clockwork.qml")
            verifySelection("Rubik")
            pick("")

            Harness.externalEdit("lockScreen.clockFonts.Clockwork", '"Poppins"')
            verifySelection("Poppins")
            Harness.stopService()
            tryCompare(Harness, "reconnecting", true)
            verifySelection("Poppins")
            Harness.startService()
            tryCompare(Harness, "reconnecting", false)
            verifySelection("Poppins")
            compare(Harness.saved("lockScreen.clockFonts.Clockwork"), "Poppins")
            Harness.externalEdit("theme", '"Macintosh.qml"')
            tryCompare(lock, "selectedTheme", "Macintosh.qml")
            verifySelection("Inter")
            pick("")
            chooseTheme("Clockwork.qml")
            pick("")
            chooseTheme("Macintosh.qml")
            tryCompare(findChild(lock, "lockLivePreview"), "ready", true)
        }

        function readPreview(preview, previous = "") {
            let frame
            tryVerify(() => preview.ready, 5000, `${preview.objectName} scene readiness at ${Harness.previewDpr}x`)
            const geometry = Harness.previewFrame(preview)
            tryVerify(() => {
                if (!preview.ready) return false
                frame = Harness.previewFrame(preview)
                return !!frame.digest && frame.digest !== previous
            }, 5000, `${preview.objectName}: frame ${geometry.frameSize}, crop ${geometry.crop}, actual DPR ${geometry.dpr}; expected ${Harness.previewDpr}x`)
            const dpr = Harness.previewDpr
            compare(frame.dpr, dpr)
            compare(preview.pixelSize.width, Math.ceil(preview.width * dpr))
            compare(preview.pixelSize.height, Math.ceil(preview.height * dpr))
            compare(Harness.previewTexturePixels(findChild(preview, "themePreviewTexture")), preview.pixelSize)
            verify(Math.abs(frame.width - preview.pixelSize.width) <= 2)
            verify(Math.abs(frame.height - preview.pixelSize.height) <= 2)
            return frame.digest
        }

        function sceneryPixel(preview) {
            return Harness.pixels(preview, [{x: 4, y: 4}])[0]
        }

        function test_preview_frame_freeze() {
            if (!Harness.previewDpr) skip("Run this readback at 1x and 2x on the VM Wayland session")
            verify(Harness.nativeRendering(lock), "preview readback requires native rendering")
            const originalTime = lock.clockTime
            const initial = new Date(2026, 3, 15, 20, 42)
            const later = new Date(2026, 3, 15, 21, 13)
            const cell = findChild(lock, "lockPreviewClock")
            const toggle = cell.actions[0]
            const hero = findChild(lock, "lockLivePreview")
            const tile = findChild(findChild(lock, "viewTheme_Macintosh.qml"), "themeLiveThumbnail")
            const flick = lock.contentItem
            compare(cell.title, "Lock screen preview")
            try {
                verify(Harness.resizeSurface(root, 816, 760), "the native test window must contain the whole fixture at the requested scale")
                // Use a configured fallback first, without an inventory row.
                Harness.externalEdit("fallbackBackground", JSON.stringify({mode: "image", imagePath: Harness.makePreviewImage()}))
                tryVerify(() => String(lock.selectedFixture.backdrop).endsWith("preview-fallback.png"))
                verify(!lock.selectedFixture.hasVideo)
                lock.clockTime = initial
                lock.live = true
                flick.contentY = 0
                compare(cell.checked, true)
                const liveHero = readPreview(hero)
                const liveTile = readPreview(tile)
                const fallbackInk = sceneryPixel(hero)
                verify(fallbackInk.g > fallbackInk.b, "the generated green fallback is painted")
                const scene = hero.loadedScene
                const tileScene = tile.loadedScene
                verify(!hero.enabled && !tile.enabled)
                mouseClick(toggle)
                tryCompare(cell, "checked", false)
                compare(hero.loadedScene, scene)
                compare(tile.loadedScene, tileScene)
                compare(readPreview(hero), liveHero)
                compare(readPreview(tile), liveTile)

                lock.clockTime = later
                compare(lock.sampleTime.getTime(), initial.getTime())
                compare(readPreview(hero), liveHero)
                compare(readPreview(tile), liveTile)
                mouseClick(toggle)
                tryCompare(cell, "checked", true)
                compare(lock.sampleTime.getTime(), later.getTime())
                const refreshedHero = readPreview(hero, liveHero)
                const refreshedTile = readPreview(tile, liveTile)
                mouseClick(toggle)
                tryCompare(cell, "checked", false)
                compare(readPreview(hero), refreshedHero)
                compare(readPreview(tile), refreshedTile)

                Harness.edit("lockScreen.details.name.show", false)
                tryCompare(Harness, "hasUnsavedEdits", false)
                Harness.publishPreviewClip(true)
                tryVerify(() => String(lock.selectedFixture.backdrop).startsWith("image://posters/"))
                const posterHero = readPreview(hero, refreshedHero)
                readPreview(tile, refreshedTile)
                const posterInk = sceneryPixel(hero)
                verify(posterInk.b > posterInk.g, "the published blue poster is painted")
                const caption = findChild(scene, "videoDetailCaption")
                compare(caption.text, "A bend in the river")
                verify(caption.visible && !findChild(scene, "videoDetailName").visible)
                const viewport = findChild(scene, "detailsViewport")
                const oldY = viewport.y
                Harness.edit("lockScreen.details.caption.position", "top-right")
                tryVerify(() => viewport.y < oldY)
                const placed = readPreview(hero, posterHero)
                Harness.setClockFont("Macintosh.qml", "Orbitron")
                verify(Harness.hasUnsavedEdits)
                tryVerify(() => findChild(scene, "macintoshClockFont").family.startsWith("Orbitron"))
                const refonted = readPreview(hero, placed)
                compare(lock.sampleTime.getTime(), later.getTime())
                const oldWidth = hero.pixelSize.width
                root.width = 740
                verify(Harness.resizeSurface(root, 740, 760))
                tryVerify(() => hero.pixelSize.width < oldWidth)
                readPreview(hero, refonted)
                compare(lock.sampleTime.getTime(), later.getTime())
            } finally {
                root.width = 816
                lock.clockTime = originalTime
                lock.live = false
                Harness.publishPreviewClip(false)
                Harness.setClockFont("Macintosh.qml", "")
                Harness.edit("lockScreen.details.name.show", true)
                Harness.edit("lockScreen.details.caption.position", "bottom-right")
                Harness.chooseFallbackBackground("solid")
                tryCompare(Harness, "hasUnsavedEdits", false)
                Harness.releaseSurface(root)
            }
        }
    }
}
