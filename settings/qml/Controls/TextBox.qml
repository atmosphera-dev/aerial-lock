import QtQuick
import QtQuick.Controls as C

C.ScrollView {
    id: root
    property string label: ""
    property string error: ""
    property alias text: edit.text
    property alias placeholderText: edit.placeholderText
    property alias readOnly: edit.readOnly
    readonly property bool inputMethodComposing: edit.inputMethodComposing
    readonly property bool editorActiveFocus: edit.activeFocus
    signal draftChanged()
    signal editingFinished()
    signal compositionChanged()
    function moveFocus(forward) {
        const target = edit.nextItemInFocusChain(forward)
        if (target) target.forceActiveFocus(forward ? Qt.TabFocusReason : Qt.BacktabFocusReason)
    }
    implicitHeight: 90
    contentWidth: availableWidth
    clip: false
    contentItem.clip: true

    background: FieldSurface {
        controlEnabled: root.enabled
        hasError: root.error.length > 0
        ink: edit.color
        hovered: edit.hovered
        pressed: feedbackPress.pressed
        focusVisible: edit.activeFocus && edit.focusReason !== Qt.MouseFocusReason
        ringShown: edit.activeFocus
    }
    C.TextArea {
        id: edit
        objectName: "textBoxEditor"
        Accessible.name: root.label
        Accessible.description: root.error
        color: enabled ? Viewfinder.ink : Viewfinder.disabledInk
        placeholderTextColor: enabled ? Viewfinder.ink2 : Viewfinder.disabledInk
        hoverEnabled: true
        selectByMouse: true
        textFormat: TextEdit.PlainText
        wrapMode: TextEdit.Wrap
        Keys.onTabPressed: root.moveFocus(true)
        Keys.onBacktabPressed: root.moveFocus(false)
        padding: 14
        font.family: Viewfinder.bodyFamily
        font.pixelSize: 15
        background: null
        onTextChanged: root.draftChanged()
        onInputMethodComposingChanged: root.compositionChanged()
        onActiveFocusChanged: if (!activeFocus) root.editingFinished()
        TapHandler { id: feedbackPress; gesturePolicy: TapHandler.DragThreshold }
    }
}
