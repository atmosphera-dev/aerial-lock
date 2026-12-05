pragma ComponentBehavior: Bound
import QtQuick
import "Services" as Services
import "Themes" as Themes

Item {
    id: root

    property Item backdrop: null
    property int themeIndex: 0
    property string authState: "idle"
    property var clockAppearance: ({})
    property int taskbarBlurOverride: -1
    property var numberShadowOverrides: ({})
    property var clockGlassTintOverride: null
    readonly property bool hasFrostControls: themeIndex === 0
    readonly property bool hasTaskbarControls: sourceIsWindows7()
    readonly property int taskbarBlurRadius: effectiveTaskbarBlurRadius()
    readonly property bool hasNumberShadowControls: root.choices[root.themeIndex]?.component === clockwork
    readonly property Themes.Clockwork clockworkTheme: themeLoader.item as Themes.Clockwork
    readonly property int clockPixelSize: {
        const theme = themeLoader.item as Themes.Macintosh
        return theme ? theme.clockPixelSize : 0
    }
    readonly property var choices: [
        { label: "Macintosh", component: macintosh },
        { label: "Windows 7", component: windows7 },
        { label: "Material You", component: materialYou },
        { label: "Enfield", component: enfield },
        { label: "Clockwork", component: clockwork }
    ]

    function sourceIsWindows7(): bool {
        return root.choices[root.themeIndex]?.component === windows7
    }

    function effectiveTaskbarBlurRadius(): int {
        const theme = themeLoader.item as Themes.Windows7
        return theme ? theme.taskbarBlurRadius : 0
    }

    function resetClockworkValues() {
        root.clockGlassTintOverride = null
        root.numberShadowOverrides = ({})
    }

    Services.LockContext {
        id: fixture
        function updateClock() {
            const sample = new Date(2026, 11, 4, 9, 41, 26)
            fixture.clock.now = sample
            fixture.clock.time = sample.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
            fixture.clock.date = sample.toLocaleDateString(Qt.locale(), Locale.ShortFormat)
        }
    }
    Binding { target: fixture.session; property: "loginName"; value: "Alex" }
    Binding { target: fixture.auth; property: "inProgress"; value: root.authState === "busy" }
    Binding { target: fixture.auth; property: "isError"; value: root.authState === "error" }
    Binding {
        target: fixture.auth
        property: "status"
        value: fixture.auth.inProgress ? fixture.labels.authenticating
            : fixture.auth.isError ? fixture.labels.authFailed : fixture.labels.prompt
    }

    Component {
        id: macintosh
        Themes.Macintosh { context: fixture; backdrop: root.backdrop; clockAppearance: root.clockAppearance }
    }
    Component {
        id: windows7
        Themes.Windows7 {
            context: fixture
            backdrop: root.backdrop
            Binding on taskbarBlurRadius {
                when: root.taskbarBlurOverride >= 0
                value: root.taskbarBlurOverride
            }
        }
    }
    Component { id: materialYou; Themes.MaterialYou { context: fixture; backdrop: root.backdrop } }
    Component { id: enfield; Themes.Enfield { context: fixture; backdrop: root.backdrop } }
    Component {
        id: clockwork
        Themes.Clockwork {
            context: fixture
            backdrop: root.backdrop
            Binding on numberShadowRadius {
                when: root.numberShadowOverrides.numberShadowRadius !== undefined
                value: root.numberShadowOverrides.numberShadowRadius ?? 0
            }
            Binding on numberShadowOffsetY {
                when: root.numberShadowOverrides.numberShadowOffsetY !== undefined
                value: root.numberShadowOverrides.numberShadowOffsetY ?? 0
            }
            Binding on numberShadowOpacity {
                when: root.numberShadowOverrides.numberShadowOpacity !== undefined
                value: root.numberShadowOverrides.numberShadowOpacity ?? 0
            }
            Binding on clockGlassTint {
                when: root.clockGlassTintOverride !== null
                value: root.clockGlassTintOverride ?? 0
            }
        }
    }

    Loader {
        id: themeLoader
        objectName: "themePreviewLoader"
        anchors.fill: parent
        sourceComponent: root.choices[root.themeIndex]?.component ?? null
    }
}
