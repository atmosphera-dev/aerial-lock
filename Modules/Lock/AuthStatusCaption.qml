pragma ComponentBehavior: Bound
import QtQuick
import AerialLock.Services

Text {
    id: root

    required property LockContext context
    required property real fieldFontPixelSize
    // Null keeps the projected prompt; an empty string omits it.
    property var idleText: null
    property color normalColor: root.context.colors.text
    property color errorColor: root.context.colors.textError
    property real minimumHeight: 0
    readonly property bool idle: root.isIdleStatus()

    function isIdleStatus(): bool {
        const auth = root.context.auth
        return !auth.inProgress && !auth.isError && !auth.awaitingResponse
            && (auth.status.length === 0 || auth.status === root.context.labels.prompt)
    }

    function captionHeight(): real {
        // Measure all controller labels independently of the current state.
        // Longer PAM instructions can still wrap in full.
        return Math.max(root.minimumHeight, root.implicitHeight,
                        idleMeasure.implicitHeight, checkingMeasure.implicitHeight, errorMeasure.implicitHeight)
    }

    objectName: "statusText"
    text: root.idleText !== null && root.idle ? root.idleText : root.context.auth.status
    textFormat: Text.PlainText
    height: root.captionHeight()
    wrapMode: Text.Wrap
    horizontalAlignment: Text.AlignHCenter
    font.pixelSize: Math.max(9, Math.min(12, Math.round(root.fieldFontPixelSize * 0.7)))
    font.weight: root.context.auth.isError ? Font.DemiBold : Font.Normal
    color: root.context.auth.isError ? root.errorColor : root.normalColor
    opacity: text.length === 0 ? 0 : root.context.auth.isError ? 1 : 0.8

    component CaptionMeasure: Text {
        visible: false
        width: root.width
        textFormat: Text.PlainText
        wrapMode: root.wrapMode
        font.family: root.font.family
        font.pixelSize: root.font.pixelSize
        style: root.style
    }

    CaptionMeasure {
        id: idleMeasure
        text: root.idleText ?? root.context.labels.prompt
    }
    CaptionMeasure {
        id: checkingMeasure
        text: root.context.labels.authenticating
    }
    CaptionMeasure {
        id: errorMeasure
        text: root.context.labels.authFailed
        font.weight: Font.DemiBold
    }
}
