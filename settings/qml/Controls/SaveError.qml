import QtQuick
import QtQuick.Layouts

Txt {
    Layout.fillWidth: true
    Layout.minimumWidth: 0
    visible: text.length > 0
    color: Viewfinder.rec
    wrapMode: Text.Wrap
    elide: Text.ElideNone
    maximumLineCount: 2147483647
}
