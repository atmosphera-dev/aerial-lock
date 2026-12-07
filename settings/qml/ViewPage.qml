import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts
import "Controls" as VF

C.ScrollView {
    id: root
    property bool compact: width < 600
    property alias bodyHeight: body.implicitHeight
    default property alias bodyItems: body.data
    signal nearEnd()
    clip: true
    contentWidth: availableWidth
    contentHeight: body.implicitHeight + 2 * VF.Viewfinder.inset
    C.ScrollBar.horizontal.policy: C.ScrollBar.AlwaysOff
    ColumnLayout {
        id: body
        x: VF.Viewfinder.inset
        y: VF.Viewfinder.inset
        width: Math.max(0, root.availableWidth - 2 * VF.Viewfinder.inset)
        spacing: 16
    }
    Connections {
        target: root.contentItem
        ignoreUnknownSignals: true
        function onAtYEndChanged() {
            const scroll = root.contentItem as Flickable
            if (scroll && scroll.contentY > 0 && scroll.atYEnd) root.nearEnd()
        }
    }
}
