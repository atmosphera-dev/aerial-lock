pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Fonts.js" as Fonts

ColumnLayout {
    id: root

    readonly property alias features: applied.features
    readonly property alias editing: field.activeFocus
    readonly property var parsed: Fonts.parseFeatures(field.text)
    onParsedChanged: if (parsed !== null) applied.features = parsed

    QtObject {
        id: applied
        property var features: ({})
    }

    Label { text: "OpenType features" }
    TextField {
        id: field
        objectName: "featureField"
        Layout.fillWidth: true
        Accessible.name: "OpenType features"
        placeholderText: "zero=0, ss01=1"
    }
    Label {
        Layout.fillWidth: true
        visible: root.parsed === null
        text: "Invalid feature. Last valid settings still apply."
        elide: Text.ElideRight
    }
    RowLayout {
        CheckBox {
            text: "Disable zero feature"
            enabled: root.parsed !== null
            checked: root.features.zero === 0
            onToggled: field.text = Fonts.setFeature(root.features, "zero", checked ? 0 : undefined)
        }
        CheckBox {
            text: "Tabular digits"
            enabled: root.parsed !== null
            checked: root.features.tnum === 1
            onToggled: field.text = Fonts.setFeature(root.features, "tnum", checked ? 1 : undefined)
        }
    }
}
