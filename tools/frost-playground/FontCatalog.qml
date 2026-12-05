pragma ComponentBehavior: Bound
import QtQuick
import QtQml.Models
import "Fonts.js" as Fonts

Item {
    id: root
    visible: false

    readonly property var rows: Fonts.availableFamilies(registration.loaded)
    readonly property int readyCount: Object.keys(registration.loaded).length

    QtObject {
        id: registration
        property var loaded: ({})

        function update(path: string, family: string) {
            if (family)
                loaded = Object.assign({}, loaded, { [path]: family })
        }
    }

    Instantiator {
        model: Fonts.sourcePaths()
        delegate: FontLoader {
            id: face
            required property string modelData
            source: Qt.resolvedUrl("fonts/" + modelData)
            onStatusChanged: if (status === FontLoader.Ready) registration.update(face.modelData, face.name)
        }
    }
}
