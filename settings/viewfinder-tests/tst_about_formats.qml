import QtQuick
import QtTest
import AerialLock.SettingsTest
import "../qml" as UI
import "../qml/Controls" as VF

Item {
    id: root
    width: 816
    height: 760
    property bool showOverview: false
    UI.ViewAbout { id: about; anchors.fill: parent; controller: Harness; visible: !root.showOverview }
    UI.ViewOverview { id: overview; anchors.fill: parent; controller: Harness; visible: root.showOverview }
    TestCase {
        name: "ViewfinderAboutFormats"
        when: windowShown
        function cleanup() { root.width = 816; root.showOverview = false; Harness.restoreOverviewFixture() }
        function test_rejected_format_save_has_feedback() {
            root.showOverview = true
            const drawer = findChild(overview, "viewFormatsDrawer")
            const key = "formats.sizes"
            const saved = Harness.saved(key)
            drawer.open()
            try {
                tryCompare(drawer, "opened", true)
                Harness.edit(key, "invalid units")
                tryVerify(() => Harness.controls[key].error.length > 0)
                const feedback = findChild(drawer.contentItem, "formatSizesSaveError")
                verify(feedback !== null)
                verify(feedback.visible)
                compare(feedback.text, Harness.controls[key].error)
                compare(Harness.saved(key), saved)
            } finally {
                Harness.edit(key, saved || "decimal")
                tryVerify(() => Harness.controls[key].error.length === 0)
                drawer.close()
                tryCompare(drawer, "visible", false)
            }
        }
        function luminance(color) {
            const toLinear = value => value <= .04045 ? value / 12.92 : Math.pow((value + .055) / 1.055, 2.4)
            return .2126 * toLinear(color.r) + .7152 * toLinear(color.g) + .0722 * toLinear(color.b)
        }
        function test_subtitle_contrast() {
            for (const dark of [false, true]) {
                verify(Harness.appearance(dark))
                tryCompare(VF.Viewfinder, "dark", dark)
                const label = findChild(about, "aboutSubtitle")
                const surface = findChild(about, "aboutSubtitleSurface")
                compare(label.color, VF.Viewfinder.ink2)
                const a = luminance(label.color), b = luminance(surface.color)
                verify((Math.max(a, b) + .05) / (Math.min(a, b) + .05) >= 4.5)
            }
            verify(Harness.appearance(false))
        }
        function test_package_revision_fits() {
            const version = "0.5.0rc2.r36.gdef8d9c"
            Harness.publishOverviewFixture({ Version: version }, [], [], true)
            const label = findChild(about, "aboutRelease")
            const actual = "Aerial " + version
            for (const width of [556, 816]) {
                root.width = width
                tryCompare(label, "text", actual)
                tryVerify(() => label.width > 0 && label.contentWidth <= label.width && !label.truncated)
                compare(label.lineCount, 1)
            }
        }
        function test_about_shows_whole_file_diagnostic_and_folder() {
            Harness.publishOverviewFixture({ SettingsDiagnostics: [
                { severity: "error", code: "MalformedJson", file: "config.json", line: 3, column: 2 }
            ] }, [], [], true)
            const diagnostic = findChild(about, "aboutConfigurationDiagnostic")
            verify(diagnostic.visible)
            compare(diagnostic.text, "config.json: MalformedJson at line 3, column 2")
            verify(!findChild(about, "overview-config"))
            verify(!findChild(about, "openFormats"))
            verify(!findChild(about, "overview-tray"))
            verify(!findChild(about, "overviewRestart"))
            root.showOverview = true
            const folder = findChild(overview, "overview-config")
            verify(folder.enabled)
            compare(folder.text, "Open folder")
        }
        function test_formats_applied_and_read_back() {
            root.showOverview = true
            const open = findChild(overview, "openFormats")
            overview.openAppPanel()
            tryVerify(() => open.mapToItem(root, 0, open.height / 2).y < root.height)
            mouseClick(open)
            const drawer = findChild(overview, "viewFormatsDrawer")
            tryCompare(drawer, "opened", true)
            const clock = findChild(drawer.contentItem, "formatClock")
            clock.forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Right)
            tryVerify(() => Harness.formats.clock === "12" && Harness.saved("formats.clock") === "12")
            const sizes = findChild(drawer.contentItem, "formatSizes")
            sizes.forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Right)
            tryVerify(() => Harness.formats.size.endsWith("GiB") && Harness.saved("formats.sizes") === "binary")
            const regions = Harness.regions("de_DE")
            compare(regions.length, 1)
            Harness.edit("formats.region", regions[0].id)
            tryVerify(() => Harness.formats.locale === "de_DE" && Harness.saved("formats.region") === "de_DE")
            verify(Harness.formats.number.includes(","))
            keyClick(Qt.Key_Escape)
            tryCompare(drawer, "opened", false)
        }
        function test_regions_keep_distinct_serbian_scripts() {
            const rows = Harness.regions("Serbian")
            const latin = rows.find(row => row.id === "sr_Latn_RS")
            const cyrillic = rows.find(row => row.id === "sr_RS")
            verify(latin && cyrillic)
            verify(latin.title.includes("Latin"))
            verify(cyrillic.title.includes("Cyrillic"))
            const prior = Harness.formats.region
            try {
                Harness.edit("formats.region", latin.id)
                tryCompare(Harness.formats, "region", latin.id)
                compare(Harness.saved("formats.region"), "sr_Latn_RS")
            } finally {
                Harness.edit("formats.region", prior)
                tryVerify(() => Harness.formats.region === prior)
            }
        }
    }
}
