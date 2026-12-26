pragma ComponentBehavior: Bound
import QtQuick
import AerialLock.Services
import "MessagePolicy.js" as MessagePolicy

Text {
    id: root

    required property LockContext context
    property bool fieldVisible: true
    property real maximumWidth: parent ? parent.width : 0
    readonly property var facts: ({
        text: root.context.message.text,
        show: root.context.message.show,
        fieldVisible: root.fieldVisible,
        textLength: root.context.auth.input.text.length,
        composing: root.context.auth.input.compositionActive,
        passwordRejected: root.context.auth.passwordRejected
    })
    readonly property bool reserved: MessagePolicy.reserved(root.facts)
    readonly property bool shown: MessagePolicy.shown(root.facts)

    objectName: "lockMessage"
    visible: root.reserved
    opacity: root.shown ? 1 : 0
    Accessible.ignored: !root.shown
    Accessible.role: Accessible.StaticText
    text: MessagePolicy.displayText(root.context.message.text)
    textFormat: Text.PlainText
    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
    maximumLineCount: 4
    elide: Text.ElideRight
    width: Math.min(Math.ceil(implicitWidth), maximumWidth)
    color: root.context.colors.text
    horizontalAlignment: Text.AlignHCenter
}
