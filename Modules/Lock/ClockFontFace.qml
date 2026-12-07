import QtQuick
import "ClockFonts.js" as Fonts

FontLoader {
    id: root

    required property var catalogue
    // Optional for compatibility with existing custom themes that supply their own default.
    property string themeId: ""
    property bool useThemeFace: true
    property string requestedFamily: ""
    property int requestedWeight: Font.Normal
    property string defaultFamily: ""
    property url defaultSource

    readonly property bool bundled: themeId !== "" && useThemeFace
    readonly property var descriptor: bundled ? Fonts.themeClockFace(themeId, requestedFamily, catalogue)
        : Fonts.face(catalogue, requestedFamily, requestedWeight)
    readonly property bool selected: descriptor.file !== ""
    readonly property string fallbackFamily: bundled ? descriptor.fallback : defaultFamily
    readonly property string family: root.name || (bundled && fallbackFamily.includes(",")
        ? Fonts.installedFamily(fallbackFamily, Qt.fontFamilies()) : fallbackFamily) || ClockFonts.dateFamily
    readonly property int weight: bundled || selected ? descriptor.weight : requestedWeight
    readonly property string styleName: selected ? descriptor.style : ""
    readonly property var axes: selected ? descriptor.axes : ({})

    // Resolve the system date face before registering the selected clock face.
    source: {
        if (!ClockFonts.dateFamily) return ""
        if (root.selected) return Qt.resolvedUrl("../../Themes/fonts/" + root.descriptor.file)
        return root.defaultSource
    }
}
