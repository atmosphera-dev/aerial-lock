pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import AerialLock.Settings
import "Controls" as VF

VF.Drawer {
    id: root
    required property SettingsController controller
    readonly property var formats: controller.formats
    readonly property var controls: controller.controls
    property bool chooseRegion: false
    title: "Formats"
    onOpened: { chooseRegion = formats.region.length > 0; search.text = "" }
    VF.Panel {
        Layout.fillWidth: true
        color: VF.Viewfinder.raised
        implicitHeight: examples.implicitHeight + 24
        GridLayout {
            id: examples
            anchors.fill: parent
            anchors.margins: 12
            columns: 2; uniformCellWidths: true; columnSpacing: 12; rowSpacing: 6
            Repeater {
                model: [["Time", root.formats.time], ["Date", root.formats.date], ["Size", root.formats.size], ["Number", root.formats.number]]
                ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true; Layout.minimumWidth: 0; spacing: 0
                    VF.Txt { Layout.fillWidth: true; text: modelData[0]; color: VF.Viewfinder.ink2; font.pixelSize: 12 }
                    VF.Readout { Layout.fillWidth: true; text: modelData[1] ?? "" }
                }
            }
        }
    }
    VF.Readout { text: "Region format"; font.pixelSize: 19 }
    VF.ChoiceTile {
        Layout.fillWidth: true
        text: "Use system format"; detail: "Follow the region formats from your desktop"; glyph: "monitor"
        checked: !root.chooseRegion
        onClicked: { root.chooseRegion = false; root.controller.edit("formats.region", "") }
    }
    VF.ChoiceTile {
        Layout.fillWidth: true
        text: "Choose a region"; detail: root.formats.region ? root.formats.localeLabel : "Pick a region format for Aerial only"; glyph: "globe"
        checked: root.chooseRegion
        onClicked: root.chooseRegion = true
    }
    VF.Field { id: search; objectName: "formatRegionSearch"; Layout.fillWidth: true; visible: root.chooseRegion; label: "Find a region"; placeholderText: "Search regions" }
    ListView {
        id: regionList
        visible: root.chooseRegion
        Layout.fillWidth: true
        Layout.preferredHeight: 168
        clip: true
        model: visible ? root.controller.regions(search.text) : []
        boundsBehavior: Flickable.StopAtBounds
        delegate: VF.Button {
            required property var modelData
            width: regionList.width
            small: true; kind: "quiet"
            text: modelData.title
            glyph: root.formats.region && modelData.id === root.formats.locale ? "check" : "globe"
            onClicked: root.controller.edit("formats.region", modelData.id)
        }
    }
    VF.SaveError { text: root.controls["formats.region"]?.error ?? "" }
    VF.SettingRow {
        Layout.fillWidth: true
        title: "Clock"; divider: false
        VF.Dial {
            objectName: "formatClock"
            readonly property var tokens: ["system", "12", "24"]
            choices: ["System", "12-hour", "24-hour"]
            currentIndex: tokens.indexOf(root.formats.clock)
            onSelected: index => root.controller.edit("formats.clock", tokens[index])
        }
    }
    VF.SaveError { text: root.controls["formats.clock"]?.error ?? "" }
    VF.SettingRow {
        Layout.fillWidth: true
        title: "Sizes"; divider: false
        VF.Dial {
            objectName: "formatSizes"
            choices: ["GB", "GiB"]
            currentIndex: root.formats.sizes === "binary" ? 1 : 0
            onSelected: index => root.controller.edit("formats.sizes", index === 1 ? "binary" : "decimal")
        }
    }
    VF.SaveError { objectName: "formatSizesSaveError"; text: root.controls["formats.sizes"]?.error ?? "" }
    VF.Txt { Layout.fillWidth: true; text: "Used in Aerial and by the lock screen clock and date."; font.pixelSize: 13; color: VF.Viewfinder.ink2 }
    VF.Button { Layout.alignment: Qt.AlignRight; text: "Done"; glyph: "check"; kind: "primary"; onClicked: root.close() }
}
