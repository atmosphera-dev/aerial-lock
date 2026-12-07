import QtQuick
import QtQuick.Layouts

SettingRow {
    id: root
    property alias checked: toggle.checked
    signal toggled(bool checked)
    divider: false
    Switch {
        id: toggle
        Accessible.name: root.title
        onToggled: root.toggled(checked)
    }
}
