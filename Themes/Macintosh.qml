import QtQuick
import GlassQml
import AerialLock.Services
import AerialLock.Lock as LockModule

// Macintosh (d40) — the default whole-surface theme, modern macOS
// composition over Aerial's video: centered long date above a very large
// frosted clock near the top; login name, compact field and status near the
// bottom (d45: no avatar — user-directed removal). Shared columns/anchors
// carry the alignment — no fixed panel offsets; sizes clamp to the
// available surface.
//
// The digits are translucent: blurred scenery inside crisp glyph
// silhouettes (a GlassMask over the surface-local backdrop); outside
// scenery stays sharp. With no backdrop, the same tint coats the glyphs.
FocusScope {
    id: root

    required property LockContext context
    readonly property int authWriterToken: field.writerToken
    property Item backdrop: null
    // Clock appearance is independent of the lock's session and auth state.
    // A caller may supply a visual treatment; the locker uses these defaults.
    property var clockAppearance: ({})
    readonly property alias clockPixelSize: digits.font.pixelSize
    readonly property list<Item> detailsOccupied: [clockGlass, loginPanel, message]
    readonly property var detailsStyle: ({family: LockModule.ClockFonts.dateFamily,
        pixelSize: Math.max(12, Math.round(vmin * 0.022))})

    focus: true

    function focusInput() { field.focusField() }

    readonly property real vmin: Math.max(1, Math.min(width, height))

    function defaultClockSize(): int {
        return Math.round(Math.min(root.vmin * 0.28, 340))
    }

    function clockAdaptiveMode(mode: string): int {
        switch (mode) {
        case "off": return Glass.Off
        case "edge": return Glass.Edge
        case "shadow": return Glass.Shadow
        case "vibrancy": return Glass.Vibrancy
        case "edge-shadow": return Glass.EdgeShadow
        case "darken-fill": return Glass.DarkenFill
        default: return Glass.Off
        }
    }

    // Date above the clock, both centered on the surface's vertical axis.
    GlassMask {
        id: clockGlass
        objectName: "macintoshClockGlass"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: Math.round(root.height * 0.10)
        backdrop: root.backdrop
        Glass.frosted: root.clockAppearance.glassEnabled
        Glass.dropShadow: root.clockAppearance.dropShadowEnabled
        Glass.shadowRadius: root.clockAppearance.shadowRadius
        Glass.shadowOffsetY: root.clockAppearance.shadowOffsetY
        Glass.shadowOpacity: root.clockAppearance.shadowOpacity
        Glass.tintColor: root.clockAppearance.frostPigment
        Glass.tintOpacity: root.clockAppearance.frostOpacity
        Glass.tintShade: root.clockAppearance.tintShadeFactor
        Glass.blurRadius: root.clockAppearance.frostBlurRadius
        Glass.saturationLift: root.clockAppearance.frostSaturationLift
        Glass.brightnessLift: root.clockAppearance.frostBrightnessLift
        Glass.edgeColor: root.clockAppearance.frostEdgePigment ?? root.clockAppearance.frostPigment
        Glass.edgeOpacity: root.clockAppearance.frostEdgeOpacity
        Glass.edgeWidth: root.clockAppearance.frostEdgeWidth
        Glass.adaptiveMode: root.clockAdaptiveMode(root.clockAppearance.adaptiveMode ?? "shadow")
        Glass.adaptiveEdgeStrength: root.clockAppearance.adaptiveEdgeStrength
        Glass.adaptiveShadowStrength: root.clockAppearance.adaptiveShadowStrength
        Glass.adaptiveVibrancyStrength: root.clockAppearance.adaptiveVibrancyStrength
        Glass.adaptiveEdgeShadowStrength: root.clockAppearance.adaptiveEdgeShadowStrength
        Glass.adaptiveDarkenStrength: root.clockAppearance.adaptiveDarkenStrength
        Glass.adaptivePivot: root.clockAppearance.adaptivePivot

        Column {
            spacing: Math.round(root.height * 0.012)

            Text {
                objectName: "macintoshDate"
                anchors.horizontalCenter: parent.horizontalCenter
                visible: text.length > 0
                text: (root.clockAppearance.showDate ?? true) ? root.context.clock.longDate : ""
                textFormat: Text.PlainText
                renderType: Text.CurveRendering
                color: clockGlass.contentColor
                font.family: LockModule.ClockFonts.dateFamily
                font.pixelSize: Math.round(Math.min(root.vmin * 0.034, 36))
            }

            Text {
                id: digits
                objectName: "macintoshDigits"
                anchors.horizontalCenter: parent.horizontalCenter
                text: root.context.clock.timeText
                textFormat: Text.PlainText
                renderType: Text.CurveRendering
                color: clockGlass.contentColor
                font.family: root.clockAppearance.fontFamily ?? clockFace.family
                font.pixelSize: root.clockAppearance.fontPixelSize ?? root.defaultClockSize()
                font.weight: root.clockAppearance.fontWeight ?? clockFace.weight
                font.styleName: root.clockAppearance.fontStyleName ?? clockFace.styleName
                font.variableAxes: root.clockAppearance.fontAxes ?? clockFace.axes
                font.features: root.clockAppearance.fontFeatures ?? ({})
            }

            FontInfo {
                objectName: "macintoshClockFont"
                font: digits.font
            }
        }
    }

    LockModule.ClockFontFace {
        id: clockFace
        catalogue: root.context.clock.fontCatalogue
        themeId: "Macintosh"
        useThemeFace: !root.clockAppearance.fontFamily
        requestedFamily: useThemeFace ? root.context.clock.fontChoice : ""
    }
    readonly property bool previewFontsReady: clockFace.ready

    Item {
        id: messageLane
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: Math.max(Math.round(root.height * 0.08), message.visible ? message.height : 0)

        LockModule.LockMessage {
            id: message
            anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter }
            context: root.context
            maximumWidth: root.width * 0.5
            topPadding: Math.round(root.vmin * 0.02)
            bottomPadding: Math.round(root.vmin * 0.02)
            font.family: LockModule.ClockFonts.dateFamily
            font.pixelSize: Math.max(12, Math.round(root.vmin * 0.02))
            style: Text.Raised
            styleColor: "#b3000000"
        }
    }

    // Bottom cluster: name, compact field, status — one centered column;
    // every row shares the column's centerline. (d45: no avatar — the
    // userpic read poorly; user-directed removal.)
    Column {
        id: loginPanel
        objectName: "macintoshLogin"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: messageLane.top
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
