pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Fonts.js" as Fonts

Button {
    id: root

    property int requestedWeight: Font.Bold
    property var features: ({})
    readonly property alias catalog: fontCatalog
    readonly property alias browsing: menu.visible
    readonly property string family: selected?.family ?? ""
    readonly property int weight: Fonts.snapWeight(requestedWeight, weights)
    readonly property string styleName: selected ? Fonts.styleName(selected, weight) : ""
    readonly property var axes: selected?.variable ? { wght: weight } : ({})

    readonly property var selected: fontCatalog.rows[list.currentIndex] ?? fontCatalog.rows[0]
    readonly property var weights: selected?.weights ?? [Font.Normal]

    function reset(defaultWeight: int) {
        list.currentIndex = 0
        requestedWeight = defaultWeight
    }

    FontCatalog { id: fontCatalog }

    text: selected?.label ?? "Loading fonts..."
    enabled: selected !== undefined
    Accessible.name: "Clock font: " + text + ", weight " + weight
    leftPadding: 12
    rightPadding: 0
    onClicked: menu.open()
    contentItem: RowLayout {
        spacing: 8
        Label {
            Layout.fillWidth: true
            text: root.text
            textFormat: Text.PlainText
            elide: Text.ElideRight
        }
        Label { text: String(root.weight) }
        Item {
            Layout.preferredWidth: root.height
            Layout.fillHeight: true
            Image {
                anchors.centerIn: parent
                source: "chevron.svg"
                width: 16
                height: width
                rotation: root.browsing ? -90 : 90
            }
        }
    }

    Popup {
        id: menu
        width: root.width
        height: Math.min(472, (Overlay.overlay?.height ?? 496) - 24)
        y: root.height
        margins: 12
        padding: 6
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onOpened: list.forceActiveFocus()

        contentItem: ColumnLayout {
            spacing: 6

            Label {
                text: "Clock fonts"
                font.bold: true
                Layout.margins: 8
            }

            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: fontCatalog.rows
                currentIndex: 0
                keyNavigationEnabled: true
                activeFocusOnTab: true
                onCurrentIndexChanged: if (menu.visible && currentIndex >= 0)
                    positionViewAtIndex(currentIndex, ListView.Contain)

                ScrollBar.vertical: ScrollBar { id: scrollBar; policy: ScrollBar.AlwaysOn }

                delegate: ColumnLayout {
                    id: sectionRow
                    required property int index
                    required property var modelData
                    width: list.width - scrollBar.width
                    spacing: 0

                    Label {
                        visible: sectionRow.index === 0
                            || fontCatalog.rows[sectionRow.index - 1]?.group !== sectionRow.modelData.group
                        text: sectionRow.modelData.group
                        leftPadding: 12
                        topPadding: 8
                        bottomPadding: 4
                        font.bold: true
                    }

                    ItemDelegate {
                        id: row
                        readonly property int sampleWeight: Fonts.snapWeight(root.requestedWeight, sectionRow.modelData.weights)
                        Layout.fillWidth: true
                        padding: 12
                        highlighted: list.currentIndex === sectionRow.index
                        Accessible.name: sectionRow.modelData.label
                        focusPolicy: Qt.NoFocus
                        onClicked: {
                            list.currentIndex = sectionRow.index
                            list.forceActiveFocus()
                        }
                        contentItem: RowLayout {
                            spacing: 12
                            Label {
                                Layout.fillWidth: true
                                text: sectionRow.modelData.label
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                            }
                            Label {
                                text: "0123456789:"
                                font.family: sectionRow.modelData.family
                                font.weight: row.sampleWeight
                                font.styleName: Fonts.styleName(sectionRow.modelData, row.sampleWeight)
                                font.variableAxes: sectionRow.modelData.variable ? { wght: row.sampleWeight } : ({})
                                font.features: root.features
                                font.pixelSize: 19
                            }
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.margins: 8
                spacing: 8

                Label { text: "Weight" }
                Slider {
                    id: weightSlider
                    objectName: "clockWeightSlider"
                    Layout.fillWidth: true
                    Accessible.name: "Clock weight"
                    Accessible.description: String(root.weight)
                    readonly property int intervals: root.weights.length - 1
                    enabled: intervals > 0
                    from: 0
                    to: 1
                    stepSize: 1 / Math.max(1, intervals)
                    snapMode: Slider.SnapAlways
                    value: root.weights.indexOf(root.weight) * stepSize
                    onMoved: root.requestedWeight = root.weights[Math.round(value / stepSize)]
                }
                Label {
                    Layout.preferredWidth: 30
                    horizontalAlignment: Text.AlignRight
                    text: String(root.weight)
                }
            }
        }
    }
}
