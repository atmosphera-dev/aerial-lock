import QtQuick
import "Controls" as VF

VF.Switch {
    id: control
    required property bool applied
    signal toggleRequested(bool on)
    checked: applied

    function requestToggle(): void {
        const requested = checked
        checked = Qt.binding(() => control.applied)
        toggleRequested(requested)
    }
    onToggled: requestToggle()
}
