import QtQuick
import QtQuick.Shapes

Item {
    id: root
    property real radius: Viewfinder.radius
    default property alias content: source.data

    Item { id: source; anchors.fill: parent }
    ShaderEffectSource {
        id: texture
        anchors.fill: parent
        sourceItem: source
        hideSource: true
        visible: false
    }
    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeWidth: -1
            fillItem: texture
            PathRectangle { width: root.width; height: root.height; radius: root.radius }
        }
    }
}
