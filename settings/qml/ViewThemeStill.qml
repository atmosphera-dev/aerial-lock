import QtQuick

Item {
    id: root
    objectName: "themeThumbnail"
    property url source
    clip: true

    Image {
        objectName: "themePreviewImage"
        anchors.centerIn: parent
        // PreserveAspectFit also changes Qt's decode sizing. Fit the
        // already-bounded image at presentation time instead.
        readonly property real scaleToFit: Math.min(root.width / Math.max(1, implicitWidth),
                                                    root.height / Math.max(1, implicitHeight))
        width: implicitWidth * scaleToFit
        height: implicitHeight * scaleToFit
        source: root.source
        sourceSize: Qt.size(Math.max(1, Math.ceil(root.width * root.Screen.devicePixelRatio)),
                            Math.max(1, Math.ceil(root.height * root.Screen.devicePixelRatio)))
        visible: status === Image.Ready
    }
}
