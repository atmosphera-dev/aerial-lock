pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as C
import QtQuick.Effects
import QtQuick.Layouts

Item {
    id: root
    required property string step
    required property string title
    required property string status
    required property string glyph
    property url thumbnail
    property color swatch: "transparent"
    property bool selectable: true
    property bool selected: false
    property bool tabStop: false
    property bool dimmed: false
    property bool skipped: false
    property bool showing: false
    property bool untilVideo: false
    property bool first: false
    property bool last: false
    property bool lineBefore: false
    property bool lineAfter: false
    property string actionGlyph: ""
    property string actionLabel: ""
    property real laneInset: 16
    property real laneGap: 12
    property real iconWidth: 20
    readonly property real rowGap: 8
    signal chosen()
    signal actionRequested(int reason)
    signal navigate(int key)
    implicitHeight: tile.implicitHeight + rowGap

    function focusChoice(): void { tile.forceActiveFocus(Qt.TabFocusReason) }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: root.laneInset
        anchors.rightMargin: root.laneInset
        spacing: root.laneGap
        Item {
            Layout.preferredWidth: root.iconWidth
            Layout.fillHeight: true
            Rectangle {
                width: 2; visible: !root.first
                anchors { top: parent.top; bottom: parent.verticalCenter; horizontalCenter: parent.horizontalCenter }
                color: root.lineBefore ? Viewfinder.accent : Viewfinder.line
            }
            Rectangle {
                width: 2; visible: !root.last
                anchors { top: parent.verticalCenter; bottom: parent.bottom; horizontalCenter: parent.horizontalCenter }
                color: root.lineAfter ? Viewfinder.accent : Viewfinder.line
            }
            Rectangle {
                objectName: "chainNode_" + root.step
                anchors.centerIn: parent
                width: root.showing || root.untilVideo ? 14 : 10
                height: width; radius: width / 2
                border.width: 1
                border.color: root.showing || root.untilVideo || root.lineBefore ? Viewfinder.accent : Viewfinder.ink3
                color: root.showing ? Viewfinder.accent : Viewfinder.panel
            }
        }
        Button {
            id: tile
            objectName: "chainTile_" + root.step
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredHeight: implicitHeight
            implicitHeight: thumbnailBox.implicitHeight + topPadding + bottomPadding
            kind: root.selectable ? "tile" : "secondary"
            selected: root.selected
            property bool hadKeyboardFocus: false
            function restoreKeyboardFocusReason(): void {
                // Qt restores focus after re-enabling the tile with OtherFocusReason.
                // Keep the keyboard ring only if focus actually returned to this tile.
                if (activeFocus && hadKeyboardFocus && focusReason === Qt.OtherFocusReason)
                    focusReason = Qt.TabFocusReason
                hadKeyboardFocus = visualFocus
            }
            onVisualFocusChanged: if (enabled) hadKeyboardFocus = visualFocus
            onEnabledChanged: if (enabled) restoreKeyboardFocusReason()
            padding: 12
            leftPadding: padding
            rightPadding: padding
            focusPolicy: !root.selectable ? Qt.NoFocus : root.tabStop ? Qt.StrongFocus : Qt.ClickFocus
            hoverEnabled: root.selectable
            Accessible.role: root.selectable ? Accessible.RadioButton : Accessible.StaticText
            Accessible.name: root.selectable ? qsTr("Start with %1").arg(root.title) : root.title
            Accessible.description: root.skipped ? qsTr("Skipped: %1").arg(root.status) : root.status
            Accessible.checkable: root.selectable
            Accessible.checked: root.selected
            onClicked: if (root.selectable) root.chosen()
            Keys.onPressed: event => {
                if (root.selectable && [Qt.Key_Up, Qt.Key_Down, Qt.Key_Home, Qt.Key_End].includes(event.key)) {
                    root.navigate(event.key)
                    event.accepted = true
                }
            }
            contentItem: Item {
                Rectangle {
                    id: thumbnailBox
                    objectName: "chainThumb_" + root.step
                    implicitWidth: 64; implicitHeight: 40
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    width: implicitWidth; height: implicitHeight; radius: 6
                    color: root.swatch.a > 0 ? root.swatch : Viewfinder.panel
                    opacity: root.dimmed ? 0.45 : 1
                    Rectangle {
                        id: roundedMask
                        anchors.fill: parent
                        radius: thumbnailBox.radius
                        layer.enabled: picture.status === Image.Ready
                        visible: false
                    }
                    Image {
                        id: picture
                        anchors.fill: parent
                        source: root.thumbnail
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize: Qt.size(128, 80)
                        layer.enabled: status === Image.Ready
                        layer.effect: MultiEffect {
                            maskEnabled: true
                            maskSource: roundedMask
                        }
                    }
                    Icon {
                        anchors.centerIn: parent
                        visible: root.swatch.a === 0 && picture.status !== Image.Ready
                        glyph: root.glyph
                        color: Viewfinder.ink2
                    }
                }
                RowLayout {
                    anchors.left: thumbnailBox.right
                    anchors.leftMargin: tile.padding
                    anchors.right: parent.right
                    anchors.verticalCenter: thumbnailBox.verticalCenter
                    spacing: tile.padding
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 2
                    Txt {
                        Layout.fillWidth: true
                        text: root.title
                        weight: Font.DemiBold
                        color: root.dimmed ? Viewfinder.ink2 : Viewfinder.ink
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Icon { visible: root.skipped; size: 14; glyph: "circle-alert"; color: Viewfinder.amber }
                        Txt {
                            Layout.fillWidth: true
                            text: root.status
                            font.pixelSize: 13
                            weight: root.showing ? Font.DemiBold : Font.Normal
                            color: root.showing ? Viewfinder.accent : root.dimmed ? Viewfinder.ink3 : Viewfinder.ink2
                        }
                    }
                }
                Rectangle {
                    visible: root.selectable
                    implicitWidth: 18; implicitHeight: 18; radius: 9
                    color: "transparent"
                    border.color: root.selected ? Viewfinder.accent : Viewfinder.ink3
                    Rectangle {
                        anchors.centerIn: parent
                        width: 8; height: 8; radius: 4
                        visible: root.selected
                        color: Viewfinder.accent
                    }
                }
                }
            }
        }
        Item {
            Layout.preferredWidth: 40
            Layout.preferredHeight: 40
            Button {
                objectName: "chainAction_" + root.step
                anchors.fill: parent
                visible: root.actionGlyph.length > 0
                padding: 0
                kind: "ghost"
                glyph: root.actionGlyph
                Accessible.name: root.actionLabel
                C.ToolTip.visible: hovered || visualFocus
                C.ToolTip.text: root.actionLabel
                onClicked: root.actionRequested(visualFocus ? Qt.TabFocusReason : Qt.MouseFocusReason)
            }
        }
    }
}
