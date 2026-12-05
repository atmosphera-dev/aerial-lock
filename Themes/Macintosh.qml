import QtQuick
import QtQml.Models
import "../Services"
import "../Modules/Lock" as LockModule

// Macintosh (d40) — the default whole-surface theme, modern macOS
// composition over Aerial's video: centered long date above a very large
// frosted clock near the top; login name, compact field and status near the
// bottom (d45: no avatar — user-directed removal). Shared columns/anchors
// carry the alignment — no fixed panel offsets; sizes clamp to the
// available surface.
//
// The digits are translucent: blurred scenery inside crisp glyph
// silhouettes (FrostedText over the surface-local backdrop); outside
// scenery stays sharp. With no backdrop, the same tint coats the glyphs.
FocusScope {
    id: root

    required property LockContext context
    readonly property int authWriterToken: field.writerToken
    property Item backdrop: null
    // Clock appearance is independent of the lock's session and auth state.
    // A caller may supply a visual treatment; the locker uses these defaults.
    property var clockAppearance: ({})
    readonly property alias clockPixelSize: clockText.fontPixelSize

    focus: true

    function focusInput() { field.focusField() }

    readonly property real vmin: Math.max(1, Math.min(width, height))

    function defaultClockSize(): int {
        return Math.round(Math.min(root.vmin * 0.28, 340))
    }

    // Date above the clock, both centered on the surface's vertical axis.
    LockModule.MacintoshFrostedText {
        id: clockText
        objectName: "macintoshClock"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: Math.round(root.height * 0.10)
        scenery: root.backdrop
        dateText: (root.clockAppearance.showDate ?? true) ? Qt.formatDate(root.context.clock.now, "dddd, MMMM d") : ""
        dateFontFamily: LockModule.MacintoshFonts.dateFamily
        dateFontPixelSize: Math.round(Math.min(root.vmin * 0.034, 36))
        lineSpacing: Math.round(root.height * 0.012)
        text: Qt.formatTime(root.context.clock.now, "hh:mm")
        fontPixelSize: root.defaultClockSize()
        fontFamily: LockModule.MacintoshFonts.clockFamily
        fontBold: false
    }

    Instantiator {
        readonly property var appearanceKeys: ["fontPixelSize", "fontFamily", "fontWeight", "fontStyleName", "fontAxes", "fontFeatures",
            "glassEnabled", "dropShadowEnabled", "shadowRadius", "shadowOffsetY", "shadowOpacity",
            "frostPigment", "frostOpacity", "frostBlurRadius", "frostSaturationLift", "frostBrightnessLift",
            "frostEdgePigment", "frostEdgeOpacity", "frostEdgeWidth", "tintShadeFactor", "adaptiveMode",
            "adaptiveEdgeStrength", "adaptiveShadowStrength", "adaptiveVibrancyStrength",
            "adaptiveEdgeShadowStrength", "adaptiveDarkenStrength", "adaptivePivot"]
        model: appearanceKeys
        delegate: Binding {
            id: override
            required property string modelData
            readonly property var overrideValue: root.clockAppearance[override.modelData]
            target: clockText
            property: override.modelData
            when: false

            function updateOverride() {
                if (overrideValue === undefined) {
                    when = false
                    return
                }
                value = overrideValue
                when = true
            }

            onOverrideValueChanged: updateOverride()
            Component.onCompleted: updateOverride()
        }
    }

    // Bottom cluster: name, compact field, status — one centered column;
    // every row shares the column's centerline. (d45: no avatar — the
    // userpic read poorly; user-directed removal.)
    Column {
        objectName: "macintoshLogin"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Math.round(root.height * 0.08)
        spacing: Math.round(root.vmin * 0.016)

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: text.length > 0
            text: root.context.session.loginName
            textFormat: Text.PlainText
            color: root.context.colors.text
            font.pixelSize: Math.round(Math.min(root.vmin * 0.026, 26))
        }

        // Field frame (theme-owned decoration) around the shared core.
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.round(Math.min(root.width * 0.5, 280))
            height: root.context.panel.fieldHeight
            radius: root.context.panel.fieldRadius
            color: root.context.colors.fieldFill
            border.width: 1
            border.color: field.hasActiveFocus
                ? root.context.colors.fieldBorderFocused
                : root.context.colors.fieldBorder

            LockModule.AuthField {
                id: field
                objectName: "authField"
                anchors { fill: parent; leftMargin: 12; rightMargin: 12 }
                context: root.context
            }
        }

        LockModule.AuthStatusCaption {
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(root.width * 0.8, 420)
            context: root.context
            fieldFontPixelSize: field.fontPixelSize
            style: Text.Raised
            styleColor: "#b3000000"
        }
    }
}
