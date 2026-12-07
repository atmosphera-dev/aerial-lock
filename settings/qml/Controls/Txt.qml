import QtQuick

Text {
    id: root
    property int weight: Font.Normal
    color: Viewfinder.ink
    font.family: Viewfinder.bodyFamily
    font.pixelSize: 15
    font.weight: weight
    font.variableAxes: ({ wght: root.weight })
    textFormat: Text.PlainText
    elide: Text.ElideRight
    wrapMode: Text.NoWrap
    maximumLineCount: 1
}
