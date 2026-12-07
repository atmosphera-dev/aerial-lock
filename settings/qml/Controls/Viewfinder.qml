pragma Singleton
import QtQuick
import InterActive.Foundation as IA

QtObject {
    readonly property bool dark: IA.Appearance.scheme === "dark"
    readonly property bool reducedMotion: IA.Appearance.reducedMotion
    readonly property color desktopAccent: IA.Appearance.colors.accent
    readonly property color accent: dark ? desktopAccent : Qt.hsla(desktopAccent.hslHue, 0.85, 0.40, 1)
    readonly property color accentInk: dark ? Qt.hsla(desktopAccent.hslHue, 1, 0.14, 1) : "#ffffff"
    readonly property color bg: dark ? "#101215" : "#e3e6e9"
    readonly property color panel: dark ? "#191c20" : "#f4f5f6"
    readonly property color raised: dark ? "#24282d" : "#ffffff"
    readonly property color raisedHover: dark ? "#2d3238" : "#eef0f2"
    readonly property color line: dark ? "#30353b" : "#ccd1d6"
    readonly property color track: dark ? "#3a4047" : "#b9c0c7"
    readonly property color ink: dark ? "#eef1f3" : "#111417"
    readonly property color ink2: dark ? "#a3acb4" : "#4f5860"
    readonly property color ink3: dark ? "#6c757d" : "#8a939b"
    readonly property color rec: dark ? "#ff5147" : "#d9342a"
    readonly property color ok: dark ? "#5fd38d" : "#1f8a4c"
    readonly property color amber: dark ? "#f5b041" : "#b9770e"
    readonly property color focus: dark ? "#ffffff" : "#111417"
    readonly property color disabledFill: dark ? "#202428" : "#e6e9eb"
    readonly property color disabledInk: dark ? "#838b92" : "#616a73"
    readonly property color disabledLine: dark ? "#3b434b" : "#aeb6bd"
    readonly property color disabledTrack: dark ? "#30363c" : "#c5ccd2"
    readonly property color disabledAccent: Qt.tint(panel, Qt.rgba(accent.r, accent.g, accent.b, .42))
    readonly property color disabledAccentInk: dark ? "#d5dce2" : "#203746"
    readonly property color disabledError: dark ? "#986263" : "#9b5652"
    readonly property string headingFamily: "Barlow Condensed"
    readonly property string bodyFamily: "IBM Plex Sans"
    readonly property int inset: 24
    readonly property int controlHeight: 48
    readonly property int radius: 14
    readonly property int compactWidth: 760
    readonly property int orbit: 52

    function stateLayer(ink: color, enabled: bool, hovered: bool, pressed: bool,
                        focusVisible: bool, dragged: bool): color {
        const alpha = !enabled ? 0 : dragged ? .16 : pressed ? .12 : focusVisible ? .12 : hovered ? .08 : 0
        return Qt.rgba(ink.r, ink.g, ink.b, alpha)
    }
}
