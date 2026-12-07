pragma Singleton
import QtQuick

QtObject {
    id: root

    readonly property string clockFamily: clockFace.name
    readonly property string dateFamily: ClockFonts.dateFamily
    property ClockFontFace clockFace: ClockFontFace {
        catalogue: []
        themeId: "Macintosh"
    }
}
