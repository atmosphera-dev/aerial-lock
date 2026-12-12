import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts

ColumnLayout {
    id: root
    property string label: ""
    property string error: ""
    property bool inlineError: false
    property alias text: edit.text
    property alias placeholderText: edit.placeholderText
    property alias readOnly: edit.readOnly
    signal textEdited()
    signal accepted()
    signal editingFinished()
    signal escapeRequested(var event)
    spacing: 5
    Txt {
        objectName: "fieldLabel"
        Layout.fillWidth: true
        visible: root.label.length > 0 || (root.inlineError && root.error.length > 0)
        text: root.inlineError && root.error ? root.error : root.label
        color: root.inlineError && root.error ? Viewfinder.rec : Viewfinder.ink
        weight: Font.DemiBold
    }
    C.TextField {
        id: edit
        objectName: "fieldEditor"
        Layout.fillWidth: true
        Layout.preferredHeight: Viewfinder.controlHeight
        Accessible.name: root.label
        Accessible.description: root.inlineError ? root.error : ""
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
        onEditingFinished: root.editingFinished()
        Keys.onEscapePressed: event => {
            event.accepted = false
            if (!edit.inputMethodComposing) root.escapeRequested(event)
        }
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
            FocusRing { shown: edit.activeFocus && (!root.inlineError || edit.focusReason !== Qt.MouseFocusReason) }
        }
    }
    Txt { Layout.fillWidth: true; visible: !root.inlineError && text.length > 0; text: root.error; color: Viewfinder.rec; font.pixelSize: 13 }
}
