import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts

ColumnLayout {
    id: root
    property string label: ""
    property string error: ""
    property alias text: edit.text
    property alias placeholderText: edit.placeholderText
    property alias readOnly: edit.readOnly
    signal textEdited()
    signal accepted()
    spacing: 5
    Txt { Layout.fillWidth: true; visible: text.length > 0; text: root.label; weight: Font.DemiBold }
    C.TextField {
        id: edit
        objectName: "fieldEditor"
        Layout.fillWidth: true
        Layout.preferredHeight: Viewfinder.controlHeight
        Accessible.name: root.label
        color: enabled ? Viewfinder.ink : Viewfinder.disabledInk
        placeholderTextColor: enabled ? Viewfinder.ink2 : Viewfinder.disabledInk
        hoverEnabled: true
        selectByMouse: true
        leftPadding: 14
        rightPadding: 14
        font.family: Viewfinder.bodyFamily
        font.pixelSize: 15
        onTextEdited: root.textEdited()
        onAccepted: root.accepted()
        // Passive observation: native TextField retains click/selection ownership.
        TapHandler { id: feedbackPress; gesturePolicy: TapHandler.DragThreshold }
        background: Rectangle {
            id: surface
            radius: 9
            color: edit.enabled ? Viewfinder.raised : Viewfinder.disabledFill
            border.width: 1
            border.color: root.error ? (edit.enabled ? Viewfinder.rec : Viewfinder.disabledError)
                                    : (edit.enabled ? Viewfinder.line : Viewfinder.disabledLine)
            StateLayer {
                surfaceRadius: surface.radius
                outlineWidth: surface.border.width
                ink: edit.color
                hovered: edit.hovered
                pressed: feedbackPress.pressed
                focusVisible: edit.activeFocus && edit.focusReason !== Qt.MouseFocusReason
            }
            FocusRing { shown: edit.activeFocus }
        }
    }
    Txt { Layout.fillWidth: true; visible: text.length > 0; text: root.error; color: Viewfinder.rec; font.pixelSize: 13 }
}
