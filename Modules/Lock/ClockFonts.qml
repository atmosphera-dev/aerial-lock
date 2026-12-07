pragma Singleton
import QtQuick

QtObject {
    id: root

    readonly property string dateFamily: resolvedDateFamily
    property string resolvedDateFamily: "sans-serif"
    property FontInfo dateFace: FontInfo { font: Qt.font({ family: "" }) }
    property FontInfo systemFace: FontInfo { font: Qt.font({ family: "sans-serif" }) }

    // Capture the system face before ClockFontFace registers any app font.
    Component.onCompleted: {
        const original = root.dateFace.family
        // Application font registration can outlive a QML engine.
        resolvedDateFamily = original && original !== "Bebas Neue" ? original : root.systemFace.family
    }
}
