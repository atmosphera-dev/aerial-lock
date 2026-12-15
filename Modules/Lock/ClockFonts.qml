pragma Singleton
import QtQuick

QtObject {
    id: root

    readonly property string dateFamily: resolvedDateFamily
    property string resolvedDateFamily: "sans-serif"
    property FontInfo systemFace: FontInfo { font: Qt.font({ family: "sans-serif" }) }

    function applicationDateFamily(): string {
        const original = Application.font.family
        // Application font registration can outlive a QML engine.
        return original && original !== "Bebas Neue" ? original : root.systemFace.family
    }

    // Capture the system face before ClockFontFace registers any app font.
    Component.onCompleted: resolvedDateFamily = applicationDateFamily()
}
