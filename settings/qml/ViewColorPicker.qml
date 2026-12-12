pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import InterActive.Components as IA
import "Controls" as VF
import "Controls/PickerColors.js" as Colors

VF.Drawer {
    id: picker
    property color saved: "black"
    property color draft: "black"
    property var previewFixture: ({})
    property var catalogue: []
    property var recentColors: []
    property int openingFocusReason: Qt.OtherFocusReason
    readonly property color shownColor: Colors.hex(draft)
    readonly property bool dirty: visible && !Qt.colorEqual(shownColor, saved)
    readonly property var channels: ["hex", "rgbRed", "rgbGreen", "rgbBlue"]
    readonly property bool invalid: channels.some(key => !!model.fields[key]?.error)
    readonly property int singleWidth: 450
    readonly property int compactWidth: 640
    readonly property int widePreviewWidth: singleWidth - 2 * VF.Viewfinder.inset - 102 - previewRow.spacing
    readonly property int singleHeight: 66 + VF.Viewfinder.controlHeight + 4 * VF.Viewfinder.inset +
        Math.round(widePreviewWidth * 9 / 16) + plane.implicitHeight + hueStrip.implicitHeight +
        hexField.implicitHeight + 2 * 32 + leftColumn.spacingForSingle + pickerGrid.rowSpacing + rightColumn.spacingForSingle + swatchRows.singleRowSpacing
    readonly property bool twoColumn: parent !== null && parent.width >= 600 && height < singleHeight
    title: qsTr("Background color")
    preferredWidth: twoColumn ? compactWidth : singleWidth
    signal chosen(string hex)

    function clearFields(): void {
        for (const key of channels) model.revert(key)
    }
    function selectColor(next: color): void {
        clearFields()
        draft = next
    }
    function openFor(value: color, fixture: var, reason: int): void {
        saved = Qt.rgba(value.r, value.g, value.b, 1)
        selectColor(saved)
        previewFixture = Object.assign({}, fixture, { backdrop: "" })
        openingFocusReason = reason
        open()
    }
    function apply(): void {
        // A click on Done can precede the editor's implicit focus-out commit.
        for (const key of channels) model.commit(key)
        if (invalid) return
        chosen(Colors.hex(draft))
        close()
    }
    onOpened: plane.forceActiveFocus(openingFocusReason)
    onClosed: clearFields()

    IA.ColorEditState {
        id: model
        colorValue: picker.draft
        planeModel: IA.ColorEditState.Hsv
        opaque: true
        onColorEdited: value => picker.draft = value
    }

    component ChannelField: VF.Field {
        id: field
        required property string channel
        inlineError: true
        text: model.fields[channel]?.text ?? ""
        error: model.fields[channel]?.error ?? ""
        onTextEdited: {
            model.setDraft(channel, field.text)
            // Full hex updates live. Shorthand is only interpreted on commit.
            if (channel === "hex" ? /^#?[0-9a-fA-F]{6}$/.test(field.text.trim())
                                  : /^[0-9]+$/.test(field.text.trim()) && Number(field.text) <= 255)
                model.commit(channel)
        }
        onEditingFinished: if (picker.opened) model.commit(channel)
        onEscapeRequested: event => {
            if (model.pending(channel)) {
                model.revert(channel)
                event.accepted = true
            }
        }
    }
    GridLayout {
        id: pickerGrid
        objectName: "colorPickerBody"
        Layout.fillWidth: true
        columns: picker.twoColumn ? 2 : 1
        columnSpacing: VF.Viewfinder.inset
        rowSpacing: 14
        ColumnLayout {
            id: leftColumn
            readonly property int singleSpacing: 14
            readonly property int spacingForSingle: 2 * singleSpacing
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            Layout.preferredWidth: picker.twoColumn ? 300 : -1
            Layout.maximumWidth: picker.twoColumn ? 300 : Number.POSITIVE_INFINITY
            spacing: picker.twoColumn ? 10 : singleSpacing
            RowLayout {
                id: previewRow
                Layout.fillWidth: true
                spacing: 12
                VF.Panel {
                    id: previewPanel
                    objectName: "colorPickerPreview"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredWidth: 1
                    Layout.preferredHeight: Math.round(width * 9 / 16)
                    color: picker.shownColor
                    Accessible.role: Accessible.Graphic
                    Accessible.name: qsTr("Lock screen preview in %1").arg(Colors.hex(picker.draft))
                    VF.RoundedClip {
                        anchors.fill: parent
                        anchors.margins: previewPanel.border.width
                        radius: previewPanel.radius - previewPanel.border.width
                        ViewThemePreview {
                            objectName: "colorPickerThemePreview"
                            anchors.fill: parent
                            visible: picker.visible
                            fixture: picker.previewFixture
                            catalogue: picker.catalogue
                            backgroundColor: picker.shownColor
                            Accessible.ignored: true
                        }
                    }
                }
                VF.ColorCompare {
                    Layout.preferredWidth: picker.twoColumn ? 92 : 102
                    Layout.maximumWidth: Layout.preferredWidth
                    Layout.fillHeight: true
                    saved: picker.saved
                    draft: picker.shownColor
                    onRestore: { picker.selectColor(picker.saved); plane.forceActiveFocus(Qt.OtherFocusReason) }
                }
            }
            VF.ColorPlane {
                id: plane
                objectName: "colorPlane"
                Layout.fillWidth: true
                Layout.preferredHeight: picker.twoColumn ? 112 : implicitHeight
                hue: model.hue
                saturation: model.hsvSaturation
                value: model.value
                onPositionEdited: (s, v) => model.editPlaneHsv(s, v)
            }
            VF.HueStrip {
                id: hueStrip
                objectName: "hueStrip"
                Layout.fillWidth: true
                value: model.hue
                onHueEdited: hue => model.editHue(hue)
            }
        }
        ColumnLayout {
            id: rightColumn
            readonly property int spacingForSingle: 14
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            spacing: picker.twoColumn ? 10 : spacingForSingle
            GridLayout {
                Layout.fillWidth: true
                columns: picker.twoColumn ? 3 : 4
                columnSpacing: 8
                rowSpacing: picker.twoColumn ? 6 : 8
                ChannelField {
                    id: hexField
                    objectName: "hexField"
                    Layout.fillWidth: true
                    Layout.columnSpan: picker.twoColumn ? 3 : 1
                    channel: "hex"
                    label: qsTr("Hex")
                }
                Repeater {
                    model: [["rgbRed", qsTr("Red")], ["rgbGreen", qsTr("Green")], ["rgbBlue", qsTr("Blue")]]
                    ChannelField {
                        required property var modelData
                        objectName: modelData[0]
                        Layout.preferredWidth: picker.twoColumn ? -1 : 64
                        Layout.fillWidth: picker.twoColumn
                        channel: modelData[0]
                        label: modelData[1]
                    }
                }
            }
            GridLayout {
                id: swatchRows
                readonly property int singleRowSpacing: 10
                Layout.fillWidth: true
                columns: picker.twoColumn ? 1 : 2
                columnSpacing: 12
                rowSpacing: picker.twoColumn ? 2 : singleRowSpacing
                VF.Txt { Layout.preferredWidth: picker.twoColumn ? -1 : 82; text: qsTr("Dark tones"); weight: Font.DemiBold }
                VF.SwatchGroup {
                    objectName: "darkTones"
                    title: qsTr("Dark tones")
                    swatches: Colors.darkTones
                    swatchSize: picker.twoColumn ? 28 : 32
                    current: picker.shownColor
                    onPicked: value => picker.selectColor(value)
                }
                VF.Txt { Layout.topMargin: picker.twoColumn ? 4 : 0; text: qsTr("Recent"); weight: Font.DemiBold }
                VF.SwatchGroup {
                    objectName: "recentColors"
                    title: qsTr("Recent")
                    swatches: Array.from(picker.recentColors, value => ({ value }))
                    swatchSize: picker.twoColumn ? 28 : 32
                    current: picker.shownColor
                    emptyText: qsTr("Colors you choose appear here")
                    onPicked: value => picker.selectColor(value)
                }
            }
        }
    }
    footer: [
        VF.Button { objectName: "cancelColor"; text: qsTr("Cancel"); onClicked: picker.close() },
        VF.Button {
            objectName: "applyColor"
            kind: "primary"
            glyph: "check"
            text: qsTr("Done")
            enabled: !picker.invalid
            Accessible.description: picker.invalid ? qsTr("Fix the color value first") : ""
            onClicked: picker.apply()
        }
    ]
}
