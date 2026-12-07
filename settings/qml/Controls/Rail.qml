pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Rectangle {
    id: root
    property bool compact: false
    property url logo
    property var pages: []
    property int currentPage: 0
    property bool reconnecting: false
    signal selected(int page)
    signal closeRequested()
    implicitWidth: Math.max(compact ? 84 : 104, Math.ceil(hintLabel.implicitWidth) + 2 * column.inset)
    color: Viewfinder.panel
    ColumnLayout {
        id: column
        readonly property int inset: 8
        anchors.fill: parent
        anchors.margins: inset
        spacing: root.compact ? 3 : 6
        ColumnLayout {
            Layout.fillWidth: true
            Layout.topMargin: 5
            spacing: 3
            Item {
                Layout.fillWidth: true
                implicitHeight: root.compact ? 30 : 36
                Image {
                    objectName: "railLogo"
                    anchors.centerIn: parent
                    height: parent.height
                    width: height
                    source: root.logo
                    fillMode: Image.PreserveAspectFit
                }
            }
            Readout { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: "Aerial"; visible: !root.compact; font.pixelSize: 23 }
        }
        Flickable {
            id: viewport
            objectName: "railNavigationViewport"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            contentWidth: width
            contentHeight: navigation.implicitHeight
            clip: true
            interactive: contentHeight > height
            onInteractiveChanged: if (!interactive) contentY = 0
            flickableDirection: Flickable.VerticalFlick
            boundsBehavior: Flickable.StopAtBounds

            function reveal(top: real, height: real): void {
                if (interactive) contentY = Math.max(top + height - viewport.height, Math.min(contentY, top))
            }

            Column {
                id: navigation
                width: viewport.width
                // Leave room for the orbit focus ring at the viewport edges.
                topPadding: 3
                bottomPadding: topPadding
                spacing: column.spacing
                Repeater {
                    objectName: "railNavigation"
                    model: root.pages
                    RailButton {
                        required property var modelData
                        objectName: "navigation-" + (modelData.key ?? modelData.index)
                        width: navigation.width
                        compact: root.compact
                        current: root.currentPage === modelData.index
                        text: modelData.title
                        glyph: modelData.glyph
                        onClicked: root.selected(modelData.index)
                        onVisualFocusChanged: if (visualFocus) viewport.reveal(y - navigation.topPadding, height + navigation.topPadding + navigation.bottomPadding)
                    }
                }
            }
        }
        ColumnLayout {
            objectName: "reconnectingIndicator"
            visible: root.reconnecting
            Layout.fillWidth: true
            Layout.bottomMargin: 8
            spacing: 6
            Accessible.name: "Reconnecting"
            Rectangle {
                objectName: "reconnectingDot"
                Layout.alignment: Qt.AlignHCenter
                implicitWidth: 9
                implicitHeight: implicitWidth
                radius: width / 2
                color: Viewfinder.amber
            }
            Readout {
                id: hintLabel
                objectName: "reconnectingLabel"
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: "Reconnecting"
                color: Viewfinder.ink2
                font.pixelSize: 13
            }
        }
        RailButton {
            id: closeButton
            objectName: "railClose"
            Layout.fillWidth: true
            compact: root.compact
            text: qsTr("Close")
            glyph: "x"
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Close window")
            onClicked: root.closeRequested()
            // Qt's default button keys include Space but not Return/Enter on Linux.
            Keys.onReturnPressed: event => { if (!event.isAutoRepeat) closeButton.clicked() }
            Keys.onEnterPressed: event => { if (!event.isAutoRepeat) closeButton.clicked() }
        }
    }
}
