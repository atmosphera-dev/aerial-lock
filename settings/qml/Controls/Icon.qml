import QtQuick
import InterActive.Foundation as IA

IA.Icon {
    id: root
    property string glyph: ""
    property int size: 20
    implicitWidth: size
    implicitHeight: size
    color: Viewfinder.ink
    source: glyph ? Qt.resolvedUrl("../icons/lucide/" + glyph + ".svg") : ""
}
