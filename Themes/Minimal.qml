pragma ComponentBehavior: Bound
import QtQuick
import GlassQml
import AerialLock.Services
import AerialLock.Lock as LockModule

FocusScope {
    id: root

    required property LockContext context
    readonly property int authWriterToken: field.writerToken
    property Item backdrop: null
    readonly property bool previewFontsReady: true
    readonly property real vmin: Math.min(width, height)
    readonly property bool fieldVisible: LockModule.MinimalPolicy.fieldVisible({
        textLength: root.context.auth.input.text.length,
        composing: root.context.auth.input.compositionActive
    })
    readonly property list<Item> detailsOccupied: statusCaption.opacity > 0
        ? [fieldFrame, statusCaption] : [fieldFrame]
    readonly property var detailsStyle: ({
        family: LockModule.ClockFonts.dateFamily,
        pixelSize: Math.max(12, Math.round(vmin * 0.022))
    })

    focus: true

    function focusInput() { field.focusField() }

    Column {
        id: loginPanel
        objectName: "minimalLogin"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Math.round(root.height * 0.08)
        spacing: Math.round(root.vmin * 0.016)

        Item {
            id: fieldFrame
            objectName: "minimalFieldFrame"
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.round(Math.min(root.width * 0.5, 280))
            height: root.context.panel.fieldHeight
            readonly property real pillRadius: height / 2
            // The round ends, but never more than half of the frame's width.
            readonly property real textInset: Math.min(Math.round(pillRadius), Math.floor(width / 4))

            Loader {
                objectName: "minimalFieldGlass"
                anchors.fill: parent
                active: root.fieldVisible && root.backdrop !== null

                sourceComponent: GlassSurface {
                    backdrop: root.backdrop
                    radius: fieldFrame.pillRadius
                    Glass.adaptiveMode: Glass.Off
                    Glass.tintColor: "#000000"
                    Glass.tintOpacity: 0.28
                    Glass.blurRadius: 16
                    Glass.edgeColor: field.hasActiveFocus
                        ? root.context.colors.fieldBorderFocused : root.context.colors.fieldBorder
                    Glass.edgeWidth: 1
                }
            }

            Rectangle {
                objectName: "minimalFieldFallback"
                anchors.fill: parent
                visible: root.fieldVisible && root.backdrop === null
                radius: fieldFrame.pillRadius
                color: root.context.colors.fieldFill
                border.width: 1
                border.color: field.hasActiveFocus
                    ? root.context.colors.fieldBorderFocused : root.context.colors.fieldBorder
            }

            LockModule.AuthField {
                id: field
                objectName: "authField"
                anchors {
                    fill: parent
                    leftMargin: fieldFrame.textInset
                    rightMargin: fieldFrame.textInset
                }
                // Keep the native editor visible to Qt so it can take focus at idle.
                opacity: root.fieldVisible ? 1 : 0
                context: root.context
            }
        }

        LockModule.AuthStatusCaption {
            id: statusCaption
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(root.width * 0.8, 420)
            context: root.context
            idleText: ""
            fieldFontPixelSize: field.fontPixelSize
            style: Text.Raised
            styleColor: "#b3000000"
        }
    }
}
