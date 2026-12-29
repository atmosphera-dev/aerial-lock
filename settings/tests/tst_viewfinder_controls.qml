import QtQuick
import QtQuick.Layouts
import QtTest
import InterActive.Foundation as IA
import "../qml/Controls" as VF

Item {
    id: root
    width: 640
    height: 480
    VF.Rail {
        id: rail
        height: parent.height
        compact: root.width < VF.Viewfinder.compactWidth || root.height < 640
        logo: Qt.resolvedUrl("../assets/icons/64.png")
        pages: [
            {index: 0, title: "Overview", glyph: "house"},
            {index: 1, title: "Sources", glyph: "layers"},
            {index: 2, title: "Downloads", glyph: "download"},
            {index: 3, title: "Lock screen", glyph: "lock"},
            {index: 4, title: "Activity", glyph: "history"},
            {index: 5, title: "About", glyph: "info"}
        ]
        reconnecting: true
    }
    GridLayout {
        id: sheet
        anchors.left: rail.right
        anchors.right: parent.right
        anchors.margins: 12
        y: 12
        columns: 2
        columnSpacing: 12
        rowSpacing: 6
        VF.Button { id: button; glyph: "plus"; text: "Add source"; kind: "primary" }
        VF.Switch { id: toggle; Accessible.name: "Automatic downloads" }
        VF.Shutter { id: shutter; text: "Download now"; detail: "One video from your sources" }
        VF.SwitchCell { Layout.fillWidth: true; title: "Wi-Fi"; glyph: "wifi"; checked: true }
        VF.Dial { id: dial; Layout.fillWidth: true; currentIndex: 0; choices: ["Day", "Week", "Month", "Never"]; onSelected: index => currentIndex = index }
        VF.Stepper { value: "5 min" }
        VF.Ruler { id: ruler; label: "Speed"; Layout.fillWidth: true; Layout.minimumWidth: 220; stops: ["2", "5", "10", "25", "Unlimited"] }
        VF.Field { id: field; Layout.fillWidth: true; label: "Pack address"; placeholderText: "https://"; error: "Check the address" }
        VF.ChoiceTile { id: selectedTile; Layout.fillWidth: true; text: "Community pack"; detail: "A pack address (URL)"; glyph: "globe"; checked: true }
        VF.SettingRow { id: setting; Layout.fillWidth: true; title: "Lock screen"; glyph: "lock"; VF.Button { text: "Open"; small: true } }
        VF.TickMeter { Layout.fillWidth: true; fraction: 0.5; ticks: 24 }
        VF.StorageBar { Layout.fillWidth: true; segments: [{fraction: 0.5, color: VF.Viewfinder.accent}] }
        VF.ViewfinderFrame { Layout.fillWidth: true; implicitHeight: 100; VF.Readout { text: "Viewfinder"; color: "white" } }
        VF.Panel { Layout.fillWidth: true; Layout.preferredHeight: 100; VF.Txt { anchors.centerIn: parent; text: "Panel" } }
    }
    VF.Drawer { id: drawer; title: "Controls"; VF.Txt { Layout.fillWidth: true; text: "Drawer body" } }
    VF.RailButton { id: railChoice; y: 300; current: true; compact: true; glyph: "lock"; text: "Lock" }
    SignalSpy { id: clicked; target: button; signalName: "clicked" }
    SignalSpy { id: closeRequested; target: rail; signalName: "closeRequested" }
    SignalSpy { id: dialSelected; target: dial; signalName: "selected" }

    TestCase {
        name: "ViewfinderControls"
        when: windowShown

        function test_setting_reason_stays_readable() {
            const title = findChild(setting, "settingTitle")
            const icon = findChild(setting, "settingLeadingIcon")
            try {
                setting.detail = "Another timer already turns the monitors off"
                setting.contentOpacity = 0.5
                setting.keepDetailReadable = true
                compare(setting.opacity, 1)
                compare(title.opacity, 0.5)
                compare(icon.opacity, 0.5)
                const detail = findChild(setting, "settingDetail")
                compare(detail.color, VF.Viewfinder.ink2)
                compare(detail.parent.opacity, 1)
                setting.keepDetailReadable = false
                compare(detail.parent.opacity, 0.5)
            } finally {
                setting.contentOpacity = 1
                setting.keepDetailReadable = false
                setting.detail = ""
            }
        }

        function test_picker_control_extensions() {
            const editor = findChild(field, "fieldEditor")
            const label = findChild(field, "fieldLabel")
            const mark = findChild(setting, "settingDetailMark")
            try {
                field.inlineError = true
                field.error = ""
                const cleanHeight = field.implicitHeight
                field.error = "Needs 6 hex digits"
                compare(field.implicitHeight, cleanHeight)
                compare(label.text, field.error)
                compare(label.color, VF.Viewfinder.rec)
                compare(editor.Accessible.description, field.error)
                compare(editor.Accessible.name, "Pack address")
                setting.detail = "Midnight, #101A33"
                verify(!mark.visible)
                setting.detailMark = "#101A33"
                verify(mark.visible)
                compare(mark.width, 12)
                compare(mark.height, 12)
                verify(Qt.colorEqual(mark.color, "#101A33"))
                setting.detail = ""
                verify(!mark.visible)
                dialSelected.clear()
                dial.forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_Return)
                keyClick(Qt.Key_Space)
                compare(dialSelected.count, 2)
                compare(dialSelected.signalArguments[0][0], dial.currentIndex)
                compare(dialSelected.signalArguments[1][0], dial.currentIndex)
            } finally {
                field.inlineError = false
                field.error = "Check the address"
                setting.detail = ""
                setting.detailMark = "transparent"
            }
        }

        function test_reconnecting_footer_data() {
            return [{tag: "compact", width: 640, height: 480, compact: true},
                    {tag: "normal", width: 920, height: 760, compact: false}]
        }

        function test_reconnecting_footer(size) {
            const oldWidth = root.width
            const oldHeight = root.height
            try {
                root.width = size.width
                root.height = size.height
                verify(waitForPolish(root.Window.window))
                compare(rail.compact, size.compact)
                const footer = findChild(rail, "reconnectingIndicator")
                const dot = findChild(footer, "reconnectingDot")
                const label = findChild(footer, "reconnectingLabel")
                const navigation = findChild(rail, "railNavigation")
                const viewport = findChild(rail, "railNavigationViewport")
                compare(navigation.count, 6)
                const bottom = item => item.mapToItem(rail, 0, item.height).y
                const top = item => item.mapToItem(rail, 0, 0).y
                tryVerify(() => footer.visible && bottom(footer) <= rail.height - 8)
                compare(footer.Accessible.name, "Reconnecting")
                compare(label.text, "Reconnecting")
                verify(dot.visible && label.visible)
                verify(dot.width > 0 && label.width >= label.implicitWidth && !label.truncated)
                compare(label.horizontalAlignment, Text.AlignHCenter)
                verify(top(dot) >= top(footer) && bottom(dot) < top(label) && bottom(label) <= bottom(footer))
                for (const item of [dot, label]) {
                    const left = item.mapToItem(rail, 0, 0).x
                    verify(left >= 8 && left + item.width <= rail.width - 8)
                    fuzzyCompare(left + item.width / 2, rail.width / 2, 1)
                }
                for (let i = 0; i < navigation.count; ++i) {
                    const item = navigation.itemAt(i)
                    item.forceActiveFocus(Qt.TabFocusReason)
                    verify(item.visible && item.height > 0)
                    verify(top(item) >= top(viewport) && bottom(item) <= bottom(viewport))
                    verify(bottom(item) <= top(footer))
                }
                rail.reconnecting = false
                tryCompare(footer, "visible", false)
                verify(waitForPolish(root.Window.window))
                compare(viewport.interactive, viewport.contentHeight > viewport.height)
                if (!viewport.interactive) compare(viewport.contentY, 0)
                else for (let i = 0; i < navigation.count; ++i) {
                    const item = navigation.itemAt(i)
                    item.forceActiveFocus(Qt.TabFocusReason)
                    verify(top(item) >= top(viewport) && bottom(item) <= bottom(viewport))
                }
            } finally {
                root.forceActiveFocus()
                rail.reconnecting = true
                root.width = oldWidth
                root.height = oldHeight
                verify(waitForPolish(root.Window.window))
            }
        }

        function test_rail_close_data() {
            const rows = []
            for (const size of test_reconnecting_footer_data()) {
                for (const scheme of ["light", "dark"]) {
                    for (const reconnecting of [false, true]) {
                        rows.push({tag: `${size.tag}-${scheme}-${reconnecting ? "reconnecting" : "ready"}`,
                            width: size.width, height: size.height, compact: size.compact, scheme, reconnecting})
                    }
                }
            }
            return rows
        }

        function test_rail_close(row) {
            const original = IA.Appearance.input
            const previous = Qt.size(root.width, root.height)
            const close = findChild(rail, "railClose")
            const logo = findChild(rail, "railLogo")
            const viewport = findChild(rail, "railNavigationViewport")
            const navigation = findChild(rail, "railNavigation")
            const footer = findChild(rail, "reconnectingIndicator")
            const top = item => item.mapToItem(rail, 0, 0).y
            const bottom = item => item.mapToItem(rail, 0, item.height).y
            try {
                root.width = row.width
                root.height = row.height
                rail.reconnecting = row.reconnecting
                IA.Appearance.input = Object.assign({}, original, {scheme: row.scheme, reducedMotion: true})
                compare(VF.Viewfinder.dark, row.scheme === "dark")
                verify(waitForPolish(root.Window.window))
                viewport.contentY = 0
                verify(close.visible && close.enabled)
                compare(close.width, navigation.itemAt(0).width)
                compare(close.height, navigation.itemAt(0).height)
                compare(close.orbit, navigation.itemAt(0).orbit)
                compare(close.text, "Close")
                compare(close.Accessible.role, Accessible.Button)
                compare(close.Accessible.name, "Close window")
                fuzzyCompare(close.mapToItem(rail, close.width / 2, 0).x, rail.width / 2, 1)
                fuzzyCompare(logo.mapToItem(rail, logo.width / 2, 0).x, rail.width / 2, 1)
                verify(bottom(logo) < top(viewport) && bottom(viewport) <= top(close))
                fuzzyCompare(bottom(close), rail.height - 8, 1)
                compare(footer.visible, row.reconnecting)
                if (row.reconnecting) verify(bottom(viewport) <= top(footer) && bottom(footer) <= top(close))
                compare(navigation.count, 6)
                compare(viewport.interactive, viewport.contentHeight > viewport.height)
                if (row.compact && row.reconnecting) verify(viewport.interactive)

                const chromeAtRest = top(close)
                const logoAtRest = top(logo)
                const footerAtRest = top(footer)
                verify(viewport.clip)
                if (viewport.interactive) {
                    navigation.itemAt(5).forceActiveFocus(Qt.TabFocusReason)
                    verify(viewport.contentY > 0)
                }
                compare(top(close), chromeAtRest)
                compare(top(logo), logoAtRest)
                compare(top(footer), footerAtRest)

                const circle = findChild(close, "railButtonSurface")
                const icon = findChild(circle, "railButtonGlyph")
                compare(icon.glyph, "x")
                compare(icon.color, navigation.itemAt(1).foreground)
                const assertEvenPadding = () => {
                    const p = icon.mapToItem(circle, 0, 0)
                    verify(p.x >= 6 && p.y >= 6)
                    fuzzyCompare(p.x, p.y, 1)
                    fuzzyCompare(p.x, circle.width - p.x - icon.width, 1)
                    fuzzyCompare(p.y, circle.height - p.y - icon.height, 1)
                }
                const ring = findChild(circle, "focusRing")
                const layer = findChild(circle, "stateLayer")
                mouseMove(root, 0, 0)
                root.forceActiveFocus()
                compare(layer.color.a, 0)
                verify(!ring.visible)
                assertEvenPadding()
                mouseMove(close)
                tryCompare(close, "hovered", true)
                fuzzyCompare(layer.color.a, .08, .004)
                assertEvenPadding()
                navigation.itemAt(5).forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_Tab)
                tryCompare(close, "activeFocus", true)
                verify(ring.visible)
                fuzzyCompare(layer.color.a, .12, .004)
                assertEvenPadding()

                closeRequested.clear()
                mousePress(close)
                verify(close.down)
                fuzzyCompare(layer.color.a, .12, .004)
                assertEvenPadding()
                mouseRelease(close)
                compare(closeRequested.count, 1)
                close.forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_Space)
                compare(closeRequested.count, 2)
                keyClick(Qt.Key_Return)
                compare(closeRequested.count, 3)
                keyClick(Qt.Key_Enter)
                compare(closeRequested.count, 4)
            } finally {
                mouseMove(root, 0, 0)
                root.forceActiveFocus()
                closeRequested.clear()
                viewport.contentY = 0
                rail.reconnecting = true
                root.width = previous.width
                root.height = previous.height
                IA.Appearance.input = original
                verify(waitForPolish(root.Window.window))
            }
        }

        function test_states_and_icon_spacing() {
            const icon = findChild(button, "buttonGlyph")
            verify(icon !== null)
            verify(icon.width > 0 && icon.height > 0)
            const position = icon.mapToItem(button, 0, 0)
            verify(Math.abs(position.x - position.y) <= 1)
            verify(Math.abs(position.y - (button.height - position.y - icon.height)) <= 1)
            mouseMove(button, button.width / 2, button.height / 2)
            tryCompare(button, "hovered", true)
            mousePress(button, button.width / 2, button.height / 2)
            compare(button.down, true)
            mouseRelease(button, button.width / 2, button.height / 2)
            compare(clicked.count, 1)
            toggle.forceActiveFocus(Qt.TabFocusReason)
            button.forceActiveFocus(Qt.TabFocusReason)
            tryCompare(button, "visualFocus", true)
            keyClick(Qt.Key_Space)
            compare(clicked.count, 2)
            button.enabled = false
            mouseClick(button)
            compare(clicked.count, 2)
            button.enabled = true
            verify(rail.compact)
            for (const control of [button, field, dial, shutter])
                verify(control.mapToItem(root, control.width, 0).x <= root.width + 1)
        }

        function assertButtonPadding() {
            const icon = findChild(button, "buttonGlyph")
            const p = icon.mapToItem(button, 0, 0)
            const rightOfLane = icon.mapToItem(icon.parent, 0, 0).x
            fuzzyCompare(p.x, p.y, 1)
            fuzzyCompare(p.y, button.height - p.y - icon.height, 1)
            fuzzyCompare(rightOfLane, icon.parent.width - rightOfLane - icon.width, 1)
            const text = button.contentItem.children[1]
            verify(!text.truncated)
            const center = text.mapToItem(button, text.width / 2, text.height / 2)
            const left = center.x - text.contentWidth / 2
            const right = center.x + text.contentWidth / 2
            verify(left >= button.implicitHeight && right <= button.width - button.rightPadding + 1)
            verify(center.y - text.contentHeight / 2 >= 4 && center.y + text.contentHeight / 2 <= button.height - 4)
        }

        function verifyControlFeedback(control, surface) {
            const layer = findChild(surface, "stateLayer")
            verify(layer !== null)
            const ring = findChild(surface, "focusRing")
            verify(ring !== null)
            mouseMove(root, root.width - 1, 0)
            root.forceActiveFocus()
            compare(layer.color.a, 0)
            const base = surface.color.toString()
            const outline = surface.border.color.toString()
            const atOutline = surface.mapToItem(root, surface.width / 2, 0)
            const outlinePixel = () => grabImage(root).pixel(Math.round(atOutline.x), Math.round(atOutline.y)).toString()
            const borderAtRest = outlinePixel()
            mouseMove(control)
            tryCompare(control, "hovered", true)
            fuzzyCompare(layer.color.a, .08, .004)
            compare(surface.color.toString(), base)
            compare(surface.border.color.toString(), outline)
            if (surface.border.width > 0) compare(outlinePixel(), borderAtRest)
            if (control === button) assertButtonPadding()
            control.forceActiveFocus(Qt.TabFocusReason)
            tryCompare(ring, "visible", true)
            fuzzyCompare(layer.color.a, .12, .004)
            if (control === button) assertButtonPadding()
            mousePress(control)
            fuzzyCompare(layer.color.a, .12, .004)
            compare(surface.color.toString(), base)
            compare(surface.border.color.toString(), outline)
            if (surface.border.width > 0) compare(outlinePixel(), borderAtRest)
            if (control === button) assertButtonPadding()
            control.enabled = false
            mouseRelease(control)
            compare(layer.color.a, 0)
            compare(ring.visible, false)
            control.enabled = true
            compare(surface.color.toString(), base)
            compare(surface.border.color.toString(), outline)
        }

        function test_existing_control_roles_survive_feedback_data() {
            return [{tag: "light", scheme: "light"}, {tag: "dark", scheme: "dark"}]
        }

        function test_existing_control_roles_survive_feedback(row) {
            const original = IA.Appearance.input
            const edit = findChild(field, "fieldEditor")
            try {
                IA.Appearance.input = Object.assign({}, original, {scheme: row.scheme, reducedMotion: true})
                assertButtonPadding()
                verifyControlFeedback(button, button.background)
                verifyControlFeedback(railChoice, findChild(railChoice, "railButtonSurface"))
                verify(railChoice.current)
                verifyControlFeedback(selectedTile, selectedTile.background)
                verify(selectedTile.checked)
                verifyControlFeedback(edit, edit.background)
                compare(edit.background.border.color, VF.Viewfinder.rec)
            } finally {
                for (const control of [button, railChoice, selectedTile, edit]) control.enabled = true
                IA.Appearance.input = original
            }
        }

        function test_dial_ruler_and_shutter_feedback_data() {
            return test_existing_control_roles_survive_feedback_data()
        }

        function test_dial_ruler_and_shutter_feedback(row) {
            const original = IA.Appearance.input
            const previousDial = dial.currentIndex
            const previousRuler = ruler.value
            try {
                IA.Appearance.input = Object.assign({}, original, {scheme: row.scheme, reducedMotion: true})
                dial.currentIndex = 0
                const current = findChild(dial, "dialChoice_0")
                const next = findChild(dial, "dialChoice_1")
                dial.forceActiveFocus(Qt.TabFocusReason)
                fuzzyCompare(current.background.color.a, .12, .004)
                compare(current.contentItem.color.toString(), VF.Viewfinder.accent.toString())
                mousePress(next)
                fuzzyCompare(next.background.color.a, .12, .004)
                verify(current.selected)
                compare(current.contentItem.color.toString(), VF.Viewfinder.accent.toString())
                mouseRelease(next)
                compare(dial.currentIndex, 1)

                const thumb = ruler.handle
                ruler.value = 0
                root.forceActiveFocus()
                mousePress(ruler, thumb.x + thumb.width / 2, thumb.y + thumb.height / 2)
                const rulerLayer = findChild(thumb, "stateLayer")
                fuzzyCompare(rulerLayer.color.a, .12, .004)
                const thumbBase = thumb.color.toString()
                mouseMove(ruler, ruler.width / 2, thumb.y + thumb.height / 2)
                fuzzyCompare(rulerLayer.color.a, .16, .004)
                compare(thumb.color.toString(), thumbBase)
                mouseRelease(ruler, ruler.width / 2, thumb.y + thumb.height / 2)
                verify(ruler.value > 0)

                shutter.stopping = true
                const disc = findChild(shutter, "shutterDisc")
                mousePress(shutter)
                compare(disc.color, VF.Viewfinder.rec)
                fuzzyCompare(findChild(disc, "stateLayer").color.a, .12, .004)
                mouseRelease(shutter)
                compare(disc.color, VF.Viewfinder.rec)
                shutter.enabled = false
                compare(findChild(disc, "stateLayer").color.a, 0)
                compare(disc.color, VF.Viewfinder.disabledError)
            } finally {
                dial.currentIndex = previousDial
                ruler.value = previousRuler
                shutter.enabled = true
                shutter.stopping = false
                IA.Appearance.input = original
            }
        }

        function test_keyboard_and_motion() {
            const original = IA.Appearance.input
            try {
                IA.Appearance.input = Object.assign({}, original, {reducedMotion: true})
                compare(toggle.motionDuration, 0)
                toggle.forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_Space)
                compare(toggle.checked, true)
                const knob = findChild(toggle, "switchKnob")
                compare(knob.x + knob.width + 4, toggle.width)
                dial.forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_Right)
                compare(dial.currentIndex, 1)
                ruler.forceActiveFocus(Qt.TabFocusReason)
                keyClick(Qt.Key_Right)
                compare(ruler.value, 1)
                drawer.open()
                tryCompare(drawer, "opened", true)
                keyClick(Qt.Key_Escape)
                tryCompare(drawer, "opened", false)
            } finally {
                if (drawer.opened) drawer.close()
                IA.Appearance.input = original
            }
        }

        function test_state_layer_combinations() {
            const ink = Qt.rgba(0.2, 0.4, 0.6, 0.5)
            for (let mask = 0; mask < 32; ++mask) {
                const enabled = Boolean(mask & 1)
                const hovered = Boolean(mask & 2)
                const pressed = Boolean(mask & 4)
                const focused = Boolean(mask & 8)
                const dragged = Boolean(mask & 16)
                const expected = !enabled ? 0 : dragged ? .16 : (pressed || focused) ? .12 : hovered ? .08 : 0
                const color = VF.Viewfinder.stateLayer(ink, enabled, hovered, pressed, focused, dragged)
                fuzzyCompare(color.a, expected, .004, String(mask))
                fuzzyCompare(color.r, ink.r, .004)
                fuzzyCompare(color.g, ink.g, .004)
                fuzzyCompare(color.b, ink.b, .004)
            }
        }

        function test_off_switch_track_is_committed_state_data() {
            return [{tag: "light", scheme: "light"}, {tag: "dark", scheme: "dark"}]
        }

        function test_off_switch_track_is_committed_state(row) {
            const original = IA.Appearance.input
            const previous = toggle.checked
            try {
                IA.Appearance.input = Object.assign({}, original, {scheme: row.scheme, reducedMotion: true})
                verify(VF.Viewfinder.dark === (row.scheme === "dark"))
                toggle.checked = false
                button.forceActiveFocus(Qt.TabFocusReason)
                mouseMove(button)
                const track = findChild(toggle, "switchTrack")
                const knob = findChild(toggle, "switchKnob")
                const feedback = findChild(knob, "stateLayer")
                const off = track.color.toString()
                const offOutline = track.border.color.toString()
                const knobWidth = knob.width
                // QtTest crops grabImage using item.x/y; map from the nested
                // indicator into the root window coordinates explicitly.
                const pixel = () => {
                    const p = track.mapToItem(root, 32, 2)
                    return grabImage(root).pixel(Math.round(p.x), Math.round(p.y)).toString()
                }
                const rest = pixel()
                compare(feedback.color.a, 0)
                mouseMove(toggle)
                tryCompare(toggle, "hovered", true)
                compare(track.color.toString(), off)
                compare(pixel(), rest)
                fuzzyCompare(feedback.color.a, .08, .004)
                toggle.forceActiveFocus(Qt.TabFocusReason)
                tryCompare(toggle, "visualFocus", true)
                compare(pixel(), rest)
                fuzzyCompare(feedback.color.a, .12, .004)
                keyPress(Qt.Key_Space)
                verify(toggle.pressed && toggle.visualFocus)
                verify(!toggle.checked)
                compare(pixel(), rest)
                keyRelease(Qt.Key_Space)
                compare(toggle.checked, true)
                verify(pixel() !== rest)
                toggle.checked = false
                mousePress(toggle, knob.x + knob.width / 2, knob.y + knob.height / 2)
                verify(toggle.pressed)
                verify(!toggle.checked)
                compare(track.color.toString(), off)
                compare(track.border.color.toString(), offOutline)
                compare(pixel(), rest)
                compare(knob.width, knobWidth)
                // Disabling the control cancels an active pointer press without committing it.
                toggle.enabled = false
                mouseRelease(toggle)
                compare(toggle.checked, false)
                compare(feedback.color.a, 0)
                verify(track.color.toString() !== off)
                const disabledOff = track.color.toString()
                toggle.checked = true
                verify(track.color.toString() !== disabledOff)
                toggle.checked = false
                toggle.enabled = true
                mousePress(toggle, 18, 18)
                mouseMove(toggle, 49, 18)
                verify(toggle.draggingThumb)
                verify(knob.x > 4 && !toggle.checked)
                fuzzyCompare(feedback.color.a, .16, .004)
                compare(track.color.toString(), off)
                compare(pixel(), rest)
                mouseRelease(toggle, 49, 18)
                verify(toggle.checked)
                verify(!toggle.draggingThumb)
                verify(track.color.toString() !== off)
                compare(knob.width, knobWidth)
            } finally {
                toggle.enabled = true
                toggle.checked = previous
                IA.Appearance.input = original
            }
        }
    }
}
