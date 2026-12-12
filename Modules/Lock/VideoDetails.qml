import QtQuick
import AerialLock.Services as Services

Column {
    id: root
    objectName: "videoDetails"

    required property Services.LockContext context
    property int alignment: Text.AlignLeft
    property real pixelSize: 14
    property string family: "sans-serif"
    property color ink: "white"
    property int shadowStyle: Text.Raised
    property color shadowColor: "#a0000000"
    // Themes that instantiate this component themselves still get the
    // historical Source line. The surface slot never opts into it.
    property bool includeSource: true
    property bool includeName: true
    property bool includeCaption: true
    spacing: Math.round(pixelSize / 4)
    width: naturalWidth

    // Text.visible includes the parent's visibility, so derive the root
    // visibility from the actual lines rather than their effective state.
    readonly property string clipName: includeName && context?.details.showName ? context.video.name : ""
    readonly property string caption: includeCaption && context?.details.showCaptions ? context.poi.text : ""
    readonly property string sourceName: includeSource && context?.details.showSource ? context.video.sourceName : ""
    readonly property bool hasContent: !!context?.details.enabled && context.video.hasVideo
        && !!(clipName || caption || sourceName)
    readonly property real naturalWidth: Math.max(clipName ? nameLine.implicitWidth : 0,
        caption ? captionLine.implicitWidth : 0, sourceName ? sourceLine.implicitWidth : 0)
    visible: hasContent

    DetailLine { id: nameLine; objectName: "videoDetailName"; text: root.clipName; font.weight: Font.DemiBold }
    DetailLine { id: captionLine; objectName: "videoDetailCaption"; text: root.caption }
    DetailLine { id: sourceLine; objectName: "videoDetailSource"; text: root.sourceName; opacity: 0.8 }

    component DetailLine: Text {
        width: root.width
        textFormat: Text.PlainText
        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        horizontalAlignment: root.alignment
        font.pixelSize: root.pixelSize
        font.family: root.family
        color: root.ink
        style: root.shadowStyle
        styleColor: root.shadowColor
        visible: text.length !== 0
    }
}
