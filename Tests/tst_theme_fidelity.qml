import QtQuick
import QtTest
import GlassQml
import "../Services" as Services
import "../Modules/Lock" as LockModule

// d44 theme fidelity: element inventory and mapped-rectangle geometry of
// the four qylock-derived themes against the frozen inventory
// (plans/d44-theme-fidelity/inventory.md), plus disabled-control honesty
// and real status/prompt rendering. All geometry is asserted in s-scaled
// pixels at a 1280x800 surface unless a test says otherwise. Synthetic
// strings only.
Item {
    id: root
    width: 1280
    height: 800

    Component {
        id: sceneryComponent
        Rectangle { anchors.fill: parent; color: "#182028" }
    }

    Component {
        id: contextComponent
        Services.LockContext {}
    }

    Component {
        id: captionComponent
        LockModule.AuthStatusCaption { fieldFontPixelSize: 16 }
    }

    TestCase {
        id: tc
        name: "ThemeFidelity"
        when: windowShown

        property var ctx: null
        property var theme: null

        readonly property var bundledThemes: ["Macintosh.qml", "Windows7.qml", "MaterialYou.qml",
                                              "Enfield.qml", "Clockwork.qml"]

        function test_hidden_caret_stops_data() {
            return [{tag: "enfield", filename: "Enfield.qml"},
                    {tag: "clockwork", filename: "Clockwork.qml"}]
        }

        function test_hidden_caret_stops(data) {
            load(data.filename)
            var cores = []
            collectCores(theme, cores)
            var caret = cores[0].cursorDelegate.createObject(theme)
            verify(caret !== null)
            wait(200)
            theme.visible = false
            wait(100)
            var stopped = caret.opacity
            wait(350)
            compare(caret.opacity, stopped, "hidden themes must stop their perpetual caret work")
            caret.destroy()
        }

        function test_failure_motion_data() {
            var rows = []
            for (let i = 0; i < bundledThemes.length; i++) {
                for (let narrow = 0; narrow < 2; narrow++)
                    rows.push({tag: bundledThemes[i] + (narrow ? "-narrow" : "-wide"),
                               filename: bundledThemes[i], w: narrow ? 492 : 1280})
            }
            return rows
        }

        function test_failure_motion(data) {
            load(data.filename, data.w, 768)
            // Hold the failure message at both measurements: the caption can
            // legitimately change layout when the idle prompt is suppressed.
            ctx.auth.status = ctx.labels.authFailed
            wait(100) // allow asynchronous bundled fonts and positioners to settle
            var cores = []
            collectCores(theme, cores)
            compare(cores.length, 1)
            var panel = cores[0]
            var vertical = data.filename === "Windows7.qml"
            function position() {
                var p = panel.mapToItem(theme, 0, 0)
                return vertical ? p.y : p.x
            }
            var rest = position()
            ctx.auth.isError = true
            var excursion = 0
            for (let i = 0; i < 22; i++) {
                wait(16)
                excursion = Math.max(excursion, Math.abs(position() - rest))
            }
            if (data.filename === "Macintosh.qml")
                close(excursion, 0, "Macintosh has no failure motion")
            else
                verify(excursion > 1, data.filename + ": failure moves the mapped field in either layout")
            close(position(), rest, "failure motion returns to its resting position")
        }

        function visibleMessage(name, message) {
            var label = region(name).obj
            tryCompare(label, "text", message)
            tryVerify(function () { return label.visible && label.opacity > 0 && label.height > 0 },
                      500, name + ": the named consumer remains visible")
            return label
        }

        function test_prompt_while_typing_data() {
            var rows = []
            for (let i = 0; i < bundledThemes.length; i++) {
                for (let error = 0; error < 2; error++) {
                    for (let longMessage = 0; longMessage < 2; longMessage++)
                        rows.push({tag: bundledThemes[i] + "-" + error + "-" + longMessage,
                                   filename: bundledThemes[i], error: !!error,
                                   message: longMessage
                                       ? "Verification challenge: enter the six-digit code from your security token, followed by the recovery suffix supplied by your administrator."
                                       : "Token code:"})
                }
            }
            return rows
        }

        function test_prompt_while_typing(data) {
            load(data.filename)
            ctx.auth.status = data.message
            ctx.auth.isError = data.error
            theme.focusInput()
            keyClick(Qt.Key_A)
            tryCompare(ctx.auth.input, "text", "a")
            visibleMessage("statusText", data.message)
        }

        function test_markup_message_is_literal_data() {
            var rows = bundledThemes.map(function (filename) { return {tag: filename, filename: filename} })
            rows.push({tag: "fallback", filename: "fallback"})
            return rows
        }

        function test_markup_message_is_literal(data) {
            load(data.filename)
            ctx.auth.status = "<b>Code</b> &amp; <i>token</i>"
            wait(300)
            var text = visibleMessage("statusText", ctx.auth.status)
            var format = text.textFormat
            var paintedWidth = text.contentWidth
            var paintedHeight = text.contentHeight
            waitForRendering(text)
            // Compare the consumer's laid-out glyphs with an explicitly
            // literal render, not just the value arriving in its binding.
            text.textFormat = Text.PlainText
            wait(100)
            waitForRendering(text)
            compare(paintedWidth, text.contentWidth, "rendered glyph width must be literal")
            compare(paintedHeight, text.contentHeight, "rendered glyph height must be literal")
            compare(format, Text.PlainText)
        }

        function insideSurface(obj, what) {
            var tl = obj.mapToItem(theme, 0, 0)
            var br = obj.mapToItem(theme, obj.width, obj.height)
            verify(br.x > tl.x && br.y > tl.y, what + " has area")
            verify(tl.x >= -0.75 && tl.y >= -0.75
                   && br.x <= theme.width + 0.75 && br.y <= theme.height + 0.75,
                   what + " within " + theme.width + "x" + theme.height
                   + ": (" + tl.x + ", " + tl.y + ")..(" + br.x + ", " + br.y + ")")
        }

        function test_portrait_bounds_data() {
            var rows = []
            var sizes = [[492, 768], [600, 1024], [768, 1366]]
            for (let i = 0; i < bundledThemes.length; i++) {
                for (let j = 0; j < sizes.length; j++) {
                    for (let longMessage = 0; longMessage < 2; longMessage++)
                        rows.push({tag: bundledThemes[i] + "-" + sizes[j].join("x") + "-" + longMessage,
                                   filename: bundledThemes[i], w: sizes[j][0], h: sizes[j][1],
                                   message: longMessage ? ("Verification challenge: enter the six-digit code from your security token, followed by the recovery suffix supplied by your administrator. Keep this instruction visible until the complete response has been entered. ").repeat(3) : ""})
                }
            }
            return rows
        }

        function test_portrait_bounds(data) {
            load(data.filename, data.w, data.h)
            ctx.auth.status = data.message
            if (theme.hoverNotice !== undefined)
                theme.hoverNotice = "Switching users is not implemented yet"
            wait(100)
            waitForRendering(theme)
            var cores = []
            collectCores(theme, cores)
            compare(cores.length, 1)
            insideSurface(cores[0], "auth field")
            var submitNames = {"Windows7.qml": "submitArrow", "MaterialYou.qml": "unlockPill",
                               "Enfield.qml": "submitArrow", "Clockwork.qml": "enterKey"}
            if (submitNames[data.filename])
                insideSurface(region(submitNames[data.filename]).obj, "submit control")
            // Macintosh's submission surface is the field (Return), not a button.
            if (data.message.length > 0) {
                insideSurface(visibleMessage("statusText", data.message), "wrapped status")
            }
            if (theme.hoverNotice !== undefined) {
                insideSurface(visibleMessage("noticeLabel", theme.hoverNotice), "hover notice")
            }
        }

        function init() {
            ctx = createTemporaryObject(contextComponent, root)
            ctx.session.loginName = "tester"
            // Simulate the controller: the initial prompt sits in the status.
            ctx.auth.status = ctx.labels.prompt
            ctx.power.enabled = true
            ctx.power.canReboot = true
            ctx.power.canPowerOff = true
            ctx.power.canSuspend = true
            theme = null
        }

        function cleanup() {
            if (theme) {
                theme.destroy()
                theme = null
                // Drain deferred consumer destruction before QtTest removes ctx.
                wait(0)
            }
        }

        function load(filename, w, h) {
            var component = Qt.createComponent(filename === "fallback"
                ? "../Modules/Lock/LockContent.qml" : "../Themes/" + filename)
            compare(component.status, Component.Ready, component.errorString())
            theme = component.createObject(root, {
                "context": ctx,
                "width": w === undefined ? 1280 : w,
                "height": h === undefined ? 800 : h
            })
            verify(theme !== null)
            return theme
        }

        function findByName(item, name) {
            if (item.objectName === name)
                return item
            for (let i = 0; i < item.children.length; i++) {
                const found = findByName(item.children[i], name)
                if (found)
                    return found
            }
            return null
        }

        function region(name) {
            var obj = findByName(theme, name)
            verify(obj !== null, "region missing: " + name)
            // Map BOTH corners through the transform chain: a scaled
            // container (narrow Orbital) must show up in the measurement —
            // layout width/height alone would miss it.
            var tl = obj.mapToItem(theme, 0, 0)
            var br = obj.mapToItem(theme, obj.width, obj.height)
            return { "x": tl.x, "y": tl.y, "w": br.x - tl.x, "h": br.y - tl.y,
                     "cx": (tl.x + br.x) / 2, "cy": (tl.y + br.y) / 2,
                     "right": br.x, "bottom": br.y, "obj": obj }
        }

        // 0.5 logical px per d44 §6 case 2, plus float rounding slack.
        function close(actual, expected, what, tol) {
            var t = tol === undefined ? 0.75 : tol
            verify(Math.abs(actual - expected) <= t,
                   what + ": actual " + actual + " vs expected " + expected)
        }

        function absent(name) {
            verify(findByName(theme, name) === null, name + " has no backend and must not be drawn")
        }

        function test_unbacked_controls_absent_data() {
            return [
                {tag: "Macintosh", filename: "Macintosh.qml", controls: []},
                {tag: "Windows7", filename: "Windows7.qml",
                  controls: ["switchUser", "sessionPill", "sessionRow", "noticeLabel"]},
                {tag: "MaterialYou", filename: "MaterialYou.qml",
                  controls: ["userPill", "sessionTile", "noticeLabel"]},
                {tag: "Enfield", filename: "Enfield.qml",
                  controls: ["sessionAffordance", "noticeLabel"]},
                {tag: "Clockwork", filename: "Clockwork.qml",
                  controls: ["userSelector", "sessionAction", "noticeLabel"]}
            ]
        }

        function test_unbacked_controls_absent(data) {
            load(data.filename)
            for (let i = 0; i < data.controls.length; i++)
                absent(data.controls[i])
        }

        // ---- Windows7 ----
        function test_windows7_geometry() {
            load("Windows7.qml")
            var s = 800 / 768

            var frame = region("pfpFrame")
            close(frame.w, 132 * s, "win7 avatar frame width")
            close(frame.h, 132 * s, "win7 avatar frame height")
            close(frame.cx, 1280 / 2, "win7 avatar frame centered")

            var field = region("fieldFrame")
            close(field.cx, 1280 / 2, "win7 FIELD is centered (not the group)")
            close(field.w, 240 * s, "win7 field width")
            close(field.h, 28 * s, "win7 field height")

            var arrow = region("submitArrow")
            close(arrow.x, field.right + 8 * s, "win7 arrow attached 8s beyond the field's right edge")
            close(arrow.w, 28 * s, "win7 arrow size")
            close(arrow.cy, field.cy, "win7 arrow shares the field's centerline")

            absent("switchUser")

            var footer = region("footerBar")
            close(footer.h, 52 * s, "win7 footer height")
            close(footer.y + footer.h, 800, "win7 footer at the bottom edge")
            absent("sessionRow")
            verify(region("powerRow").x > region("clockRow").x, "win7 power right of clock")
            close(region("clockRow").cx, 1280 / 2, "win7 footer clock centered")
        }

        function test_windows7_footer_glass() {
            load("Windows7.qml")
            const scenery = createTemporaryObject(sceneryComponent, root)
            const glass = findByName(theme, "footerBar") as GlassSurface
            verify(glass !== null, "the taskbar uses the shared glass surface")
            compare(glass.backdropStatus, Glass.NoBackdrop)
            theme.backdrop = scenery
            compare(glass.backdrop, scenery)
            tryCompare(glass, "backdropStatus", Glass.Ready)
            verify(glass.backdropLive)
            compare(glass.Glass.blurRadius, 24)
            const clock = region("clockRow").obj
            compare(clock.parent, glass.contentItem, "the clock is foreground, not part of the glass mask")
            theme.taskbarBlurRadius = 37
            compare(glass.Glass.blurRadius, 37)
            theme.backdrop = null
            tryCompare(glass, "backdropStatus", Glass.NoBackdrop)
        }

        function test_windows7_narrow_stacks_footer() {
            load("Windows7.qml", 492, 768)
            var clock = region("clockRow")
            var power = region("powerRow")
            verify(clock.y > power.y, "narrow: clock drops below the power row")
            verify(clock.y >= power.bottom - 0.75, "narrow: centered clock never overlaps buttons")
            var footer = region("footerBar")
            verify(footer.h > 52, "narrow: the footer grows instead of overlapping")
        }

        function test_windows7_status_and_placeholder() {
            load("Windows7.qml")
            const status = visibleMessage("statusText", "Locked")
            const name = region("userName")
            const field = region("fieldFrame")
            const line = region("statusText")
            close(line.cx, name.cx, "win7 status is centered under the name")
            verify(line.y >= name.bottom && line.bottom <= field.y,
                   "win7 status belongs between the name and the field")
            verify(findByName(theme, "lockedLabel") === null, "no separate static Locked label")
            const placeholder = visibleMessage("passwordPlaceholder", "Password")
            verify(field.obj === placeholder.parent, "Password stays inside the field")

            ctx.auth.inProgress = true
            ctx.auth.status = ctx.labels.authenticating
            visibleMessage("statusText", ctx.labels.authenticating)
            ctx.auth.inProgress = false
            ctx.auth.isError = true
            ctx.auth.status = ctx.labels.authFailed
            visibleMessage("statusText", ctx.labels.authFailed)
            compare(status.color, status.errorColor)

            const before = status.height
            ctx.auth.status = "D44 challenge: a long multi-line verification code prompt that must wrap rather than clip"
            ctx.auth.isError = false
            tryVerify(function () { return status.height > before }, 1000,
                      "win7 status grows for a long real message")
            ctx.auth.status = ""
            visibleMessage("statusText", "Locked")
        }

        // ---- MaterialYou ----
        function test_materialyou_geometry() {
            load("MaterialYou.qml")
            var s = 800 / 768

            var group = region("group")
            close(group.cx, 1280 / 2, "material group centered")
            var left = region("clockCol")
            var right = region("rightCol")
            close(right.x - (left.x + left.w), 96 * s, "material column gap")

            var card = region("card")
            close(card.w, 376 * s, "material card width")
            verify(card.h >= 180 * s, "material card nominal height")
            var field = region("fieldFrame")
            close(field.w, 336 * s, "material field width")
            close(field.h, 52 * s, "material field height")

            var tileNames = ["powerTile", "rebootTile", "sleepTile"]
            for (let i = 0; i < tileNames.length; i++) {
                const tile = region(tileNames[i]).obj
                close(tile.width, (tileNames[i] === "sleepTile" ? 376 : 180) * s, tileNames[i] + ": material tile width")
                close(tile.height, 76 * s, tileNames[i] + ": material tile height")
                compare(tile.opacity, 1, tileNames[i] + ": working control is not dimmed")
            }

            var unlock = region("unlockPill")
            close(unlock.h, 38 * s, "material unlock pill height")
            absent("userPill")
            close(unlock.w, 336 * s, "UNLOCK fills the card without an inert user pill")
        }

        function test_materialyou_narrow_stacks() {
            load("MaterialYou.qml", 492, 768)
            var left = region("clockCol")
            var right = region("rightCol")
            verify(right.y > left.y, "material narrow: groups stack vertically")
            close(left.cx, 492 / 2, "material narrow: clock group centered")
            close(right.cx, 492 / 2, "material narrow: settings group centered")
        }

        function test_materialyou_card_grows_for_real_messages() {
            load("MaterialYou.qml")
            var cardObj = region("card").obj
            var atRest = cardObj.height
            ctx.auth.isError = true
            ctx.auth.status = "D44 verification: the one-time code was rejected; contact your administrator for a long multi-line instruction block"
            tryVerify(function () { return cardObj.height > atRest }, 1000,
                      "material card grows for a wrapped real message")
        }

        function test_materialyou_status_and_placeholder() {
            load("MaterialYou.qml")
            const placeholder = visibleMessage("slotMessageText", "PASSWORD REQUIRED")
            verify(placeholder.parent === region("fieldFrame").obj)
            const caption = region("statusText").obj
            compare(caption.opacity, 0, "idle uses only the in-field prompt")
            compare(caption.text, "")

            ctx.auth.inProgress = true
            ctx.auth.status = ctx.labels.authenticating
            visibleMessage("statusText", ctx.labels.authenticating)
            verify(!placeholder.visible)
            ctx.auth.isError = true
            ctx.auth.inProgress = false
            ctx.auth.status = ctx.labels.authFailed
            visibleMessage("statusText", ctx.labels.authFailed)
            verify(!placeholder.visible)
            ctx.auth.status = "Token code:"
            ctx.auth.isError = false
            visibleMessage("statusText", "Token code:")
            verify(!placeholder.visible)

            ctx.auth.status = ctx.labels.prompt
            verify(caption.visible && caption.opacity === 0 && caption.height > 0,
                   "empty caption still reserves its layout slot")
            verify(placeholder.visible)
            theme.focusInput()
            keyClick(Qt.Key_A)
            tryCompare(ctx.auth.input, "text", "a")
            verify(!placeholder.visible)
            compare(caption.opacity, 0)
        }

        // d45: the flake that retired the comparison gate was a live-date
        // text width moving the reference's centered group. Our side must
        // be structurally immune: the centered group's geometry is a pure
        // function of the viewport, never of rendered date/time text.
        // This pins the invariant with the repo's own harness — if it ever
        // drifts, the fix is structural, not a tolerance.
        function test_materialyou_group_is_content_independent() {
            load("MaterialYou.qml")
            // Pin the clock: LockContext's 1 Hz tick would otherwise
            // overwrite `now` mid-measurement. Test-only reach-in.
            ctx._clockTimer.stop()
            var variants = [
                new Date(2026, 8, 27, 9, 5),     // Sunday, Sep 27 — 09:05
                new Date(2026, 11, 23, 22, 58),  // Wednesday, Dec 23 — 22:58
                new Date(2026, 0, 1, 0, 0)       // Thursday, Jan 1 — 00:00
            ]
            var baseline = null
            for (let i = 0; i < variants.length; i++) {
                ctx.clock.now = variants[i]
                waitForRendering(theme)
                const g = region("group")
                if (baseline === null) {
                    baseline = g
                    continue
                }
                compare(g.cx, baseline.cx,
                        "material group cx is date/time-content independent")
                compare(g.w, baseline.w,
                        "material group width is date/time-content independent")
            }
        }

        // ---- Enfield ----
        function test_enfield_geometry() {
            load("Enfield.qml")
            var s = 800 / 768

            var clock = region("clockCol")
            close(clock.x, 64 * s, "enfield clock left margin")
            close(clock.y, 55 * s, "enfield clock top margin")

            var col = region("authColumn")
            close(col.w, 360 * s, "enfield auth column width")
            close(col.cx, 1280 / 2, "enfield auth column centered")
            close(col.y + col.h, 800 - 110 * s, "enfield auth column bottom margin")

            var pill = region("fieldPill")
            close(pill.h, 48 * s, "enfield field pill height")
            close(pill.w, col.w, "enfield field pill fills the column")

            var arrow = region("submitArrow")
            close(arrow.w, 34 * s, "enfield submit circle size")
            close(arrow.right, pill.right - 8 * s, "enfield submit inset 8s from the pill's right edge")
            verify(arrow.cy > pill.y && arrow.cy < pill.bottom, "enfield submit inside the pill vertically")

            var sep = region("footerSeparator")
            close(sep.w, 1280 - 80 * s, "enfield footer separator width")
            close(sep.bottom, 800 - 40 * s, "enfield footer separator position")
            verify(region("footerBar").h > 0, "enfield footer bar present")
            absent("sessionAffordance")
        }

        // ---- Clockwork / Orbital ----
        function test_clockwork_relationships() {
            load("Clockwork.qml")
            var s = 800 / 768

            var container = region("clockContainer")
            var pill = region("readingPill")
            close(pill.w, 330 * s, "orbital pill width")
            close(pill.h, 90 * s, "orbital pill height")
            close(pill.obj.radius, 45 * s, "orbital pill radius")
            verify((pill.obj as GlassSurface) !== null, "reading pill uses shared glass")
            verify(region("wheelGlass").obj.z > pill.obj.z, "wheels are above the reading glass")
            close(pill.x - container.x, 270 * s, "orbital pill at cx + 230s")
            close(pill.cy - container.y, container.h / 2, "orbital pill on the vertical axis")

            var hour = region("hourText")
            close(pill.x - hour.right, 40 * s, "orbital hour 40s left of the pill")

            var date = region("dateColumn")
            close(date.x - (pill.x + pill.w), 110 * s, "orbital date right of the pill")
            close(date.cy - container.y, container.h / 2, "orbital date on the vertical axis")

            var auth = region("authColumn")
            close(auth.w, 350 * s, "orbital auth width")
            close(1280 - (auth.x + auth.w), 80 * s, "orbital auth right margin")
            close(800 - (auth.y + auth.h), 80 * s, "orbital auth bottom margin")
        }

        function test_clockwork_scale_axis_exact() {
            load("Clockwork.qml")
            var s = 800 / 768
            // Deterministic: stop the context's 1 Hz ticker, pin the time,
            // let interpolation settle, measure.
            ctx._clockTimer.stop()
            ctx.clock.now = new Date(2026, 8, 26, 6, 25, 0, 0)
            wait(700)

            // Minute-25 label sits at the reading axis: (cx + nRad, cy).
            var expectX = 40 * s + (320 - 35) * s
            var expectY = 800 / 2
            const label = region("minuteScaleLabel25").obj
            compare(label.text, "25")
            close(label.font.pixelSize, 22 * s, "minute label font size", 0.5)
            verify(label.visible)
            compare(label.parent.parent, region("minuteScale").obj)
            compare(label.style, Text.Normal)
            const center = label.mapToItem(theme, label.width / 2, label.height / 2)
            close(center.x, expectX, "minute label on the reading axis (x)")
            close(center.y, expectY, "minute label on the reading axis (y)")
        }

        function test_clockwork_mark_overlap() {
            load("Clockwork.qml")
            const scale = region("clockContainer").obj
            const pill = Qt.rect(100, 100, 300, 90)
            const above = Qt.rect(200, 65, 2, 28)
            verify(!scale.markOverlapsPill(above, 0, pill))
            const crossing = Qt.rect(200, 96, 28, 2)
            verify(!scale.markOverlapsPill(crossing, 0, pill))
            verify(scale.markOverlapsPill(crossing, 90, pill), "rotation brings the mark onto the pill")
            verify(!scale.markOverlapsPill(Qt.rect(410, 135, 10, 18), 0, pill))
        }

        function test_clockwork_wheel_crop() {
            load("Clockwork.qml", 492, 768)
            const container = region("clockContainer").obj
            const wheel = region("wheelGlass").obj
            const bounds = container.visibleWheelCrop(theme.width, theme.height, container.x,
                theme.hourPillCenter, theme.narrowScale)
            compare(Qt.rect(wheel.x, wheel.y, wheel.width, wheel.height), bounds)
            const topLeft = wheel.mapToItem(theme, 0, 0)
            const bottomRight = wheel.mapToItem(theme, wheel.width, wheel.height)
            close(topLeft.x, 0, "crop begins at the viewport edge when the ring extends left", 1)
            close(topLeft.y, 0, "crop begins at the viewport edge when the ring extends above", 1)
            verify(bottomRight.x <= theme.width + 1 && bottomRight.y <= theme.height + 1)
        }

        function test_clockwork_glass_foreground() {
            const scenery = createTemporaryObject(sceneryComponent, root)
            load("Clockwork.qml")
            theme.backdrop = scenery
            ctx._clockTimer.stop()
            // 40 is away from the reading axis but still overlaps the pill.
            ctx.clock.now = new Date(2026, 11, 4, 9, 41, 26)
            tryCompare(theme, "minuteAngle", -(41 * 6 + 26 / 10))

            const pill = region("readingPill").obj as GlassSurface
            compare(pill.backdrop, scenery)
            const wheelGlass = region("wheelGlass").obj as GlassSurface
            verify(wheelGlass !== null && wheelGlass.z > pill.z)
            compare(wheelGlass.backdrop, scenery)
            tryCompare(wheelGlass, "backdropStatus", Glass.Ready)
            compare(wheelGlass.Glass.tintOpacity, 0.45)
            compare(wheelGlass.Glass.edgeOpacity, 0.40)
            verify(wheelGlass.Glass.dropShadow)
            tryCompare(theme, "secondAngle", -26 * 6)
            for (const name of ["minuteScale", "secondScale"]) {
                const ring = region(name).obj
                compare(ring.layer.enabled, wheelGlass.materialActive, name)
                compare(ring.layer.smooth, true, name)
                compare(ring.parent, wheelGlass.maskItem, "only one glass pass for both wheels")
            }

            const label = region("minuteScaleLabel40").obj
            const tick = region("minuteScaleTick41").obj
            const labelLocal = Qt.point(label.x, label.y)
            const tickLocal = Qt.point(tick.x, tick.y)
            const initialTick = tick.mapToItem(theme, tick.width / 2, tick.height / 2)
            const from = theme.secondAngle
            const intermediate = []
            const observe = () => intermediate.push(theme.secondAngle)
            theme.secondAngleChanged.connect(observe)
            ctx.clock.now = new Date(2026, 11, 4, 9, 41, 27)
            tryCompare(theme, "secondAngle", -27 * 6)
            theme.secondAngleChanged.disconnect(observe)
            verify(intermediate.some(angle => angle < from && angle > -27 * 6), "wheel interpolates between ticks")
            tryCompare(theme, "minuteAngle", -(41 * 6 + 27 / 10))
            compare(Qt.point(label.x, label.y), labelLocal)
            compare(Qt.point(tick.x, tick.y), tickLocal)
            verify(tick.mapToItem(theme, tick.width / 2, tick.height / 2).y < initialTick.y)

            // Measure the rendered label and tick inside the pill. Their
            // interior responds to the tint, not opaque white ink or a
            // wheel composited underneath the minutes-box glass.
            const before = grabImage(root)
            theme.clockGlassTint = 0.10
            compare(wheelGlass.Glass.tintOpacity, 0.10)
            tryVerify(() => {
                const after = grabImage(root)
                const dpr = root.Screen.devicePixelRatio
                for (const mark of [label, tick]) {
                    const center = mark.mapToItem(root, mark.width / 2, mark.height / 2)
                    const pillCenter = root.mapToItem(pill, center)
                    if (!pill.contains(pillCenter))
                        return false
                    const radius = mark === label ? 8 : 2
                    let peaked = false
                    for (let y = Math.floor((center.y - radius) * dpr); y < (center.y + radius) * dpr; ++y) {
                        for (let x = Math.floor((center.x - radius) * dpr); x < (center.x + radius) * dpr; ++x) {
                            const original = before.red(x, y)
                            if (original > 95 && original < 215 && original - after.red(x, y) > 15)
                                peaked = true
                        }
                    }
                    if (!peaked)
                        return false
                }
                return true
            }, 1000, "glass label and tick both respond to the shared tint above the pill")
        }

        function test_clockwork_narrow() {
            load("Clockwork.qml", 492, 768)
            // The intact hour..pill group is centered (the pill alone is
            // right of center: the hour sits to its left). The Outfit face
            // loads asynchronously and changes the hour's width, so the
            // centering settles a moment after load — wait for it.
            tryVerify(function () {
                var h = region("hourText")
                var p = region("readingPill")
                return Math.abs((h.x + p.right) / 2 - 492 / 2) <= 2.5
            }, 1500, "orbital narrow: hour..pill group centered")
            var pill = region("readingPill")
            var date = region("dateColumn")
            verify(date.y > pill.y + pill.h - 1, "orbital narrow: date below the pill")
            // The auth column centers independently of the font settle.
            close(region("authColumn").cx, 492 / 2, "orbital narrow: auth centered", 2.5)
        }

        function test_clockwork_clock_glass() {
            const scenery = createTemporaryObject(sceneryComponent, root)
            load("Clockwork.qml")
            theme.backdrop = scenery
            ctx._clockTimer.stop()
            ctx.clock.now = new Date(2026, 11, 4, 9, 41, 26)
            const names = ["hourText", "clockWeekday"]
            const values = ["09", "FRIDAY"]
            const fontSizes = [114, 18] // Truncate at 800 logical px, as the legacy int bindings did.
            absent("clockMinuteSecond")
            for (let i = 0; i < names.length; ++i) {
                const glyph = region(names[i]).obj as GlassText
                verify(glyph !== null, names[i])
                compare(glyph.text, values[i])
                compare(glyph.font.pixelSize, fontSizes[i])
                compare(glyph.backdrop, scenery)
                compare(glyph.Glass.tintOpacity, 0.45)
                compare(glyph.Glass.edgeOpacity, 0.40)
                compare(glyph.Glass.adaptiveMode, Glass.Shadow)
            }
            theme.clockGlassTint = 0.72
            theme.numberShadowRadius = 7
            theme.numberShadowOffsetY = -3
            theme.numberShadowOpacity = 0
            for (const name of names) {
                const glyph = region(name).obj as GlassText
                compare(glyph.Glass.tintOpacity, 0.72)
                verify(glyph.Glass.dropShadow)
                compare(glyph.Glass.shadowRadius, 7)
                compare(glyph.Glass.shadowOffsetY, -3)
                compare(glyph.Glass.shadowOpacity, 0)
            }
            for (const name of ["clockDate", "userName"]) {
                const label = region(name).obj
                compare(Qt.alpha(label.color, 1), "#ffffff")
                verify(label.color.a >= 0.85)
                compare(label.style, Text.Normal)
                compare(label.layer.effect !== null, true)
            }
        }

        function test_clockwork_status_and_enter_key() {
            load("Clockwork.qml")
            const field = region("inputRow")
            const caption = region("statusText").obj
            compare(caption.opacity, 0, "Clockwork omits the separate idle password prompt")
            compare(caption.text, "")
            visibleMessage("waitingForKey", "WAITING FOR KEY")

            ctx.auth.inProgress = true
            ctx.auth.status = ctx.labels.authenticating
            verify(!region("waitingForKey").obj.visible)
            ctx.auth.inProgress = false
            ctx.auth.status = ctx.labels.prompt
            visibleMessage("waitingForKey", "WAITING FOR KEY")

            theme.focusInput()
            keyClick(Qt.Key_A)
            tryCompare(ctx.auth.input, "text", "a")
            visibleMessage("enterKeyText", "ENTER KEY")

            ctx.auth.inProgress = true
            ctx.auth.status = ctx.labels.authenticating
            visibleMessage("statusText", ctx.labels.authenticating)
            close(region("inputRow").y, field.y, "status does not move the input row")
            ctx.auth.inProgress = false
            ctx.auth.isError = true
            ctx.auth.status = ctx.labels.authFailed
            visibleMessage("statusText", ctx.labels.authFailed)
        }

        // ---- Regression: unchanged d43 surfaces ----
        function test_macintosh_unchanged_structure() {
            load("Macintosh.qml")
            // d44 does not touch Macintosh: it still cold-loads, exposes the
            // focus hook, and embeds exactly one shared input core.
            verify(typeof theme.focusInput === "function", "macintosh focus hook")
            var cores = []
            collectCores(theme, cores)
            compare(cores.length, 1, "macintosh embeds exactly one AuthField core")
        }

        function test_macintosh_bundled_clock_data() {
            return [{tag: "1080p", w: 1920, h: 1080, size: 302},
                    {tag: "800p", w: 1280, h: 800, size: 224},
                    {tag: "1080p at 2x", w: 960, h: 540, size: 151},
                    {tag: "800p at 2x", w: 640, h: 400, size: 112},
                    {tag: "capped", w: 2560, h: 1440, size: 340}]
        }

        function test_macintosh_bundled_clock(data) {
            load("Macintosh.qml", data.w, data.h)
            ctx._clockTimer.stop()
            ctx.clock.now = new Date(2026, 11, 3, 20, 58)
            const clock = region("macintoshClockGlass").obj as GlassMask
            const fontInfo = findChild(clock, "macintoshClockFont")
            tryCompare(fontInfo, "family", "Bebas Neue")
            compare(fontInfo.weight, Font.Normal)
            const date = region("macintoshDate")
            const digits = region("macintoshDigits")
            verify(date.obj.font.family.length > 0, "date family resolved before registering the clock")
            verify(date.obj.font.family !== fontInfo.family, "date does not use the clock face")
            compare(digits.obj.font.pixelSize, data.size)
            compare(digits.obj.text, "20:58")
            const login = region("macintoshLogin")
            verify(date.bottom <= digits.y, "date precedes digits without overlap")
            verify(digits.bottom + clock.Glass.shadowRadius + 1 < login.y, "padded clock ends before login")
            close(clock.Glass.edgeWidth, 1, "frost edge remains one logical pixel")
            insideSurface(clock, "date and clock")
            close(region("macintoshClockGlass").cx, data.w / 2, "date and clock centered")
        }

        function test_shared_status_caption_data() {
            return bundledThemes.filter(filename => ["Macintosh.qml", "Enfield.qml"].includes(filename))
                .map(filename => ({tag: filename, filename}))
        }

        function test_auth_state_geometry_data() {
            const buttons = {"Windows7.qml": "submitArrow", "MaterialYou.qml": "unlockPill",
                             "Enfield.qml": "submitArrow", "Clockwork.qml": "enterKey"}
            const rows = []
            for (const filename of bundledThemes) {
                for (const wrapped of [false, true]) {
                    rows.push({tag: filename + (wrapped ? "-wrapped" : "-default"), filename, wrapped,
                               controls: ["authField", "statusText"].concat(buttons[filename] ?? [])})
                }
            }
            return rows
        }

        // Measure layout positions, not the intentional Translate shake.
        function layoutBounds(item) {
            let x = 0, y = 0
            for (let node = item; node !== theme; node = node.parent) {
                x += node.x
                y += node.y
            }
            return Qt.rect(x, y, item.width, item.height)
        }

        function test_auth_state_geometry(data) {
            if (data.wrapped) {
                ctx.labels.authenticating = "Checking your password\nPlease wait for authentication"
                ctx.labels.authFailed = "That password did not match\nPlease check your input and try again"
            }
            load(data.filename, data.wrapped ? 492 : 1280, 768)
            const items = data.controls.map(name => region(name).obj)
            waitForRendering(theme)
            const expected = items.map(layoutBounds)
            for (const state of ["checking", "wrong password", "idle"]) {
                ctx.auth.inProgress = state === "checking"
                ctx.auth.isError = state === "wrong password"
                ctx.auth.status = ctx.auth.inProgress ? ctx.labels.authenticating
                    : ctx.auth.isError ? ctx.labels.authFailed : ctx.labels.prompt
                wait(0) // process polish; compare geometry, not animation timing
                for (let i = 0; i < items.length; i++)
                    compare(layoutBounds(items[i]), expected[i], data.controls[i] + " in " + state)
            }
        }

        function test_caption_idle_text() {
            const caption = captionComponent.createObject(root, {context: ctx}) as LockModule.AuthStatusCaption
            verify(caption !== null)
            theme = caption // cleanup destroys the consumer before its context
            ctx.labels.prompt = "Localized default prompt"
            ctx.auth.status = ctx.labels.prompt
            compare(caption.text, ctx.labels.prompt)

            caption.idleText = "Locked"
            compare(caption.text, "Locked")
            ctx.auth.status = ""
            compare(caption.text, "Locked")

            caption.idleText = ""
            ctx.auth.status = ctx.labels.prompt
            compare(caption.text, "")
            verify(caption.visible && caption.opacity === 0 && caption.height > 0,
                   "empty caption still reserves its layout slot")
            ctx.auth.inProgress = true
            compare(caption.text, ctx.labels.prompt)
            ctx.auth.inProgress = false
            ctx.auth.isError = true
            compare(caption.text, ctx.labels.prompt)
            ctx.auth.isError = false
            ctx.auth.status = "Token code:"
            compare(caption.text, "Token code:")
            verify(caption.visible)
        }

        function test_shared_status_caption(data) {
            load(data.filename)
            const field = region("authField")
            const caption = visibleMessage("statusText", ctx.labels.prompt)
            verify(region("statusText").y >= field.bottom - 0.75, "caption follows the password field")
            verify(caption.font.pixelSize >= 9 && caption.font.pixelSize <= 12)
            verify(caption.font.pixelSize < field.obj.fontPixelSize)
            compare(caption.opacity, 0.8)
            ctx.auth.inProgress = true
            ctx.auth.status = ctx.labels.authenticating
            visibleMessage("statusText", ctx.labels.authenticating)
            compare(caption.opacity, 0.8)
            ctx.auth.inProgress = false
            ctx.auth.isError = true
            ctx.auth.status = ctx.labels.authFailed
            visibleMessage("statusText", ctx.labels.authFailed)
            compare(caption.opacity, 1)
            compare(caption.font.weight, Font.DemiBold)
            compare(caption.color, caption.errorColor)
        }

        function collectCores(item, out) {
            for (let i = 0; i < item.children.length; i++) {
                const c = item.children[i]
                if (c && c.objectName === "authField")
                    out.push(c)
                collectCores(c, out)
            }
        }
    }
}
