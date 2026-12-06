pragma ComponentBehavior: Bound
import QtQuick
import QtTest
import GlassQml
import ".." as Playground
import "../Values.js" as Values

Item {
    id: root
    width: 960
    height: 640

    Rectangle { id: scenery; anchors.fill: parent; color: "#526b81" }
    Playground.ThemePreview { id: preview; anchors.fill: parent; backdrop: scenery }

    TestCase {
        name: "FrostThemePreview"
        when: windowShown

        function test_themesAndStatuses() {
            compare(preview.choices.map(option => option.label),
                ["Macintosh", "Windows 7", "Material You", "Enfield", "Clockwork"])
            const loader = findChild(preview, "themePreviewLoader")
            for (let index = 0; index < preview.choices.length; index++) {
                preview.themeIndex = index
                tryCompare(loader, "status", Loader.Ready)
                const theme = loader.item
                compare(theme.backdrop, scenery)
                const status = findChild(theme, "statusText")
                const field = findChild(theme, "authField")
                verify(status !== null)
                for (const state of ["idle", "busy", "error"]) {
                    preview.authState = state
                    const label = preview.choices[index].label
                    const idleStatus = label === "Windows 7" ? "Locked"
                        : ["Material You", "Clockwork"].includes(label) ? "" : "Enter password"
                    compare(status.text, state === "idle" ? idleStatus : state === "busy"
                        ? "Authenticating..." : "Authentication failed")
                    compare(status.visible && status.opacity > 0, state !== "idle" || idleStatus.length > 0)
                    compare(field.inputBusy, state === "busy")
                }
                compare(theme.context.session.loginName, "Alex")
                compare(Qt.formatTime(theme.context.clock.now, "hh:mm:ss"), "09:41:26")
                compare(preview.hasFrostControls, index === 0)
                compare(preview.hasTaskbarControls, index === 1)
            }
            preview.authState = "idle"
        }

        function test_clockAppearanceReachesMacintosh() {
            preview.themeIndex = 0
            const clock = findChild(preview, "macintoshClockGlass") as GlassMask
            const date = findChild(clock, "macintoshDate")
            verify(clock !== null)
            verify(clock.Glass.frosted)
            preview.clockAppearance = { glassEnabled: false, frostOpacity: 0.6, showDate: false }
            compare(clock.Glass.frosted, false)
            compare(clock.Glass.tintOpacity, 0.6)
            compare(date.text, "")
            preview.clockAppearance = { glassEnabled: false, frostOpacity: 0.6, shadowRadius: 8 }
            wait(1) // allow any replaced delegates to be destroyed
            compare(clock.Glass.tintOpacity, 0.6)
            compare(clock.Glass.shadowRadius, 8)
            preview.clockAppearance = { frostOpacity: 0.9 }
            compare(clock.Glass.tintOpacity, 0.9)
            preview.clockAppearance = ({})
            verify(clock.Glass.frosted)
            compare(clock.Glass.tintOpacity, 0.25)
            verify(date.text.length > 0)
        }

        function test_taskbarBlurTracksWindows7() {
            preview.themeIndex = 1
            const bar = findChild(preview, "footerBar") as GlassSurface
            verify(bar !== null)
            compare(preview.taskbarBlurRadius, 24)
            compare(bar.Glass.blurRadius, 24)
            preview.taskbarBlurOverride = 0
            compare(preview.taskbarBlurRadius, 0)
            compare(bar.Glass.blurRadius, 0)
            preview.taskbarBlurOverride = 40
            compare(preview.taskbarBlurRadius, 40)
            compare(bar.Glass.blurRadius, 40)
            preview.themeIndex = 0
            verify(!preview.hasTaskbarControls)
            preview.themeIndex = 1
            compare(preview.taskbarBlurRadius, 40)
            preview.taskbarBlurOverride = -1
            compare(preview.taskbarBlurRadius, 24)
        }

        function test_clockSizeTracksTheTheme() {
            preview.themeIndex = 0
            preview.clockAppearance = ({})
            tryCompare(preview, "clockPixelSize", 179)
            const digits = findChild(preview, "macintoshDigits")
            preview.clockAppearance = {fontPixelSize: 420}
            tryCompare(preview, "clockPixelSize", 420)
            compare(digits.font.pixelSize, preview.clockPixelSize)
            verify(Values.serialize({fontPixelSize: preview.clockPixelSize, dateText: ""}, "Test backdrop", "", false)
                .includes("fontPixelSize: 420\n"))
            preview.clockAppearance = ({})
            tryCompare(preview, "clockPixelSize", 179)
        }

        function test_clockworkShadowTracksPreview() {
            preview.themeIndex = 4
            verify(preview.hasNumberShadowControls)
            const theme = preview.clockworkTheme
            verify(theme !== null)
            compare(theme.numberShadowRadius, 4)
            compare(theme.numberShadowOffsetY, 2)
            compare(theme.numberShadowOpacity, 0.60)
            preview.numberShadowOverrides = {numberShadowRadius: 12, numberShadowOffsetY: -2, numberShadowOpacity: 0}
            compare(theme.numberShadowRadius, 12)
            compare(theme.numberShadowOffsetY, -2)
            compare(theme.numberShadowOpacity, 0)
            preview.numberShadowOverrides = ({})
            compare(theme.numberShadowRadius, 4)
            compare(theme.numberShadowOffsetY, 2)
            compare(theme.numberShadowOpacity, 0.60)
            preview.themeIndex = 0
            verify(!preview.hasNumberShadowControls)
            compare(preview.clockworkTheme, null)
        }

        function test_clockworkGlassTracksPreview() {
            preview.themeIndex = 4
            const theme = preview.clockworkTheme
            const wheelGlass = findChild(theme, "wheelGlass") as GlassSurface
            verify(wheelGlass !== null)
            compare(theme.clockGlassTint, 0.45)
            compare(wheelGlass.Glass.tintOpacity, 0.45)
            preview.clockGlassTintOverride = 0
            compare(theme.clockGlassTint, 0)
            compare(wheelGlass.Glass.tintOpacity, 0)
            preview.clockGlassTintOverride = 0.72
            compare(theme.clockGlassTint, 0.72)
            compare(wheelGlass.Glass.tintOpacity, 0.72)
            preview.numberShadowOverrides = {numberShadowOpacity: 0}
            compare(wheelGlass.Glass.shadowOpacity, 0)
            preview.resetClockworkValues()
            compare(theme.clockGlassTint, 0.45)
            compare(wheelGlass.Glass.tintOpacity, 0.45)
            compare(wheelGlass.Glass.shadowOpacity, 0.60)
            compare(theme.numberShadowOpacity, 0.60)
        }
    }
}
