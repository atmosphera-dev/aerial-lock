import QtQuick
import QtQuick.Controls as C
import QtQuick.Window
import InterActive
import InterActive.Foundation as IA

IALabel {
    id: root
    readonly property int windowWidth: Window.width
    property string details: ""
    signal focused
    textFormat: Text.PlainText
    activeFocusOnTab: truncated || details.length > 0
    Accessible.role: Accessible.StaticText
    Accessible.name: text
    onActiveFocusChanged: { if (activeFocus) focused(); }
    HoverHandler { id: hover }
    C.ToolTip {
        id: tooltip
        objectName: "fullActivityTitle"
        parent: root
        x: 0
        text: root.details ? root.text + "\n" + root.details : root.text
        visible: root.activeFocusOnTab && (hover.hovered || root.activeFocus)
        width: Math.min(360, root.windowWidth - 2 * Insets.edge)
        popupType: C.Popup.Item
        background: Rectangle {
            color: IA.Appearance.colors.content
            border.color: IA.Appearance.colors.separator
            radius: IA.Appearance.metrics.popupRadius
        }
        contentItem: IALabel {
            text: tooltip.text
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            fontPixelSize: IA.Appearance.typography.supportingSize
        }
    }
}
