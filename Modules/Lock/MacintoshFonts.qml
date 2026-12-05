pragma Singleton
import QtQuick

QtObject {
    id: root

    readonly property string clockFamily: clockFace.name
    // Registering an application font can change how Qt resolves an empty
    // family. Snapshot that resolution once, before loading the clock face,
    // not once per output or when the clock face is already registered.
    readonly property string dateFamily: resolvedDateFamily
    property string resolvedDateFamily: ""
    property FontInfo dateFace: FontInfo { font: Qt.font({ family: "" }) }
    property FontInfo systemFace: FontInfo { font: Qt.font({ family: "sans-serif" }) }
    property FontLoader clockFace: FontLoader {}

    Component.onCompleted: {
        const originalFamily = root.dateFace.family
        root.clockFace.source = Qt.resolvedUrl("../../Themes/fonts/bebasneue/BebasNeue-Regular.ttf")
        // Qt's application font registry outlives a QML engine. A reload
        // must not adopt the clock face that an earlier engine registered.
        root.resolvedDateFamily = originalFamily && originalFamily !== root.clockFamily
            ? originalFamily : root.systemFace.family
    }
}
