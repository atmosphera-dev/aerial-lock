pragma ComponentBehavior: Bound
import QtQuick

// The shared layer samples one crop for the whole native-scale glyph block.
FrostedLayer {
    id: root

    property string text: ""
    property int fontPixelSize: 96
    property string fontFamily: ""
    property bool fontBold: true
    property int fontWeight: fontBold ? Font.Bold : Font.Normal
    property real fontLetterSpacing: 0
    property string fontStyleName: ""
    property var fontAxes: ({})
    property var fontFeatures: ({})
    readonly property alias resolvedFont: clockFontInfo
    property string dateText: ""
    property string dateFontFamily: ""
    property int dateFontPixelSize: 24
    property int lineSpacing: 0

    implicitWidth: glyphs.implicitWidth
    implicitHeight: glyphs.implicitHeight

    maskContent: [
        Column {
            id: glyphs
            anchors.centerIn: parent
            spacing: root.lineSpacing

            component GlyphRun: Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: root.materialActive ? "white" : root.fallbackColor
                textFormat: Text.PlainText
                // Rasterize the glyph curves into the mask at output scale.
                // Enlarging Qt's default distance-field glyphs facets the rim.
                renderType: Text.CurveRendering
            }

            GlyphRun {
                objectName: "frostedDate"
                visible: text.length > 0
                text: root.dateText
                font.family: root.dateFontFamily
                font.pixelSize: root.dateFontPixelSize
            }

            GlyphRun {
                id: clockGlyph
                objectName: "frostedClock"
                text: root.text
                font.family: root.fontFamily
                font.pixelSize: root.fontPixelSize
                font.weight: root.fontWeight
                font.letterSpacing: root.fontLetterSpacing
                font.styleName: root.fontStyleName
                font.variableAxes: root.fontAxes
                font.features: root.fontFeatures
            }

            FontInfo {
                id: clockFontInfo
                font: clockGlyph.font
            }
        }
    ]
}
