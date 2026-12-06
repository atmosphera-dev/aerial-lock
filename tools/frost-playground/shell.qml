pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import GlassQml
import Quickshell
import "Backdrops.js" as Backdrops
import "Fonts.js" as Fonts
import "Values.js" as Values

ShellRoot {
    ApplicationWindow {
        id: window

        title: "Frosted clock playground"
        visible: true
        width: 1120
        height: 700
        minimumWidth: 780
        minimumHeight: 480
        onClosing: Qt.quit()

        property var adjustments: ({})

        function adjust(key: string, value: var) {
            const settings = Object.assign({}, window.adjustments)
            settings[key] = value
            window.adjustments = settings
        }

        ClockInspector { id: product }

        // The visible render belongs to ThemePreview. This hidden specimen
        // resolves font metadata and exposes the existing inspector/clipboard
        // keys while taking the material defaults from GlassQml.
        component ClockInspector: GlassText {
            id: specimen
            visible: false
            property var appearance: ({})
            readonly property string dateText: (appearance.showDate ?? true) ? "on" : ""
            readonly property int fontPixelSize: font.pixelSize
            readonly property string fontFamily: font.family
            readonly property int fontWeight: font.weight
            readonly property string fontStyleName: font.styleName
            readonly property var fontAxes: font.variableAxes
            readonly property var fontFeatures: font.features
            readonly property alias resolvedFont: resolved

            readonly property bool glassEnabled: specimen.Glass.frosted
            readonly property bool dropShadowEnabled: specimen.Glass.dropShadow
            readonly property int shadowRadius: specimen.Glass.shadowRadius
            readonly property int shadowOffsetY: specimen.Glass.shadowOffsetY
            readonly property real shadowOpacity: specimen.Glass.shadowOpacity
            readonly property color frostPigment: specimen.Glass.tintColor
            readonly property real frostOpacity: specimen.Glass.tintOpacity
            readonly property int frostBlurRadius: specimen.Glass.blurRadius
            readonly property real frostSaturationLift: specimen.Glass.saturationLift
            readonly property real frostBrightnessLift: specimen.Glass.brightnessLift
            readonly property color frostEdgePigment: specimen.Glass.edgeColor
            readonly property real frostEdgeOpacity: specimen.Glass.edgeOpacity
            readonly property real frostEdgeWidth: specimen.Glass.edgeWidth
            readonly property real tintShadeFactor: specimen.Glass.tintShade
            readonly property string adaptiveMode: appearance.adaptiveMode ?? "shadow"
            readonly property real adaptiveEdgeStrength: specimen.Glass.adaptiveEdgeStrength
            readonly property real adaptiveShadowStrength: specimen.Glass.adaptiveShadowStrength
            readonly property real adaptiveVibrancyStrength: specimen.Glass.adaptiveVibrancyStrength
            readonly property real adaptiveEdgeShadowStrength: specimen.Glass.adaptiveEdgeShadowStrength
            readonly property real adaptiveDarkenStrength: specimen.Glass.adaptiveDarkenStrength
            readonly property real adaptivePivot: specimen.Glass.adaptivePivot

            Glass.frosted: appearance.glassEnabled
            Glass.dropShadow: appearance.dropShadowEnabled
            Glass.shadowRadius: appearance.shadowRadius
            Glass.shadowOffsetY: appearance.shadowOffsetY
            Glass.shadowOpacity: appearance.shadowOpacity
            Glass.tintColor: appearance.frostPigment
            Glass.tintOpacity: appearance.frostOpacity
            Glass.blurRadius: appearance.frostBlurRadius
            Glass.saturationLift: appearance.frostSaturationLift
            Glass.brightnessLift: appearance.frostBrightnessLift
            Glass.edgeColor: appearance.frostEdgePigment ?? appearance.frostPigment
            Glass.edgeOpacity: appearance.frostEdgeOpacity
            Glass.edgeWidth: appearance.frostEdgeWidth
            Glass.tintShade: appearance.tintShadeFactor
            Glass.adaptiveEdgeStrength: appearance.adaptiveEdgeStrength
            Glass.adaptiveShadowStrength: appearance.adaptiveShadowStrength
            Glass.adaptiveVibrancyStrength: appearance.adaptiveVibrancyStrength
            Glass.adaptiveEdgeShadowStrength: appearance.adaptiveEdgeShadowStrength
            Glass.adaptiveDarkenStrength: appearance.adaptiveDarkenStrength
            Glass.adaptivePivot: appearance.adaptivePivot

            FontInfo { id: resolved; font: specimen.font }
        }

        BackdropLibrary { id: library }

        FolderDialog {
            id: folders
            title: "Choose a folder of background images"
            onAccepted: library.openFolder(selectedFolder)
        }

        Shortcut {
            sequence: "Left"
            enabled: !fontPicker.browsing && !adaptivePicker.popup.visible
                && !macPresetPicker.popup.visible
                && !themePicker.popup.visible && !authPicker.popup.visible
                && !featureControls.editing && !folders.visible && !colors.visible
            onActivated: library.step(-1)
        }
        Shortcut {
            sequence: "Right"
            enabled: !fontPicker.browsing && !adaptivePicker.popup.visible
                && !macPresetPicker.popup.visible
                && !themePicker.popup.visible && !authPicker.popup.visible
                && !featureControls.editing && !folders.visible && !colors.visible
            onActivated: library.step(1)
        }

        ColorDialog {
            id: colors
            property string setting
            title: setting === "frostPigment" ? "Tint color" : "Edge color"
            function openFor(key: string, initial: color) {
                setting = key
                selectedColor = initial
                open()
            }
            onAccepted: window.adjust(setting, String(selectedColor))
        }

        component Knob: RowLayout {
            id: knob
            required property string name
            required property real reading
            property alias from: slider.from
            property alias to: slider.to
            property alias step: slider.stepSize
            property int decimals: 0
            property string unit: ""
            signal adjusted(real reading)

            Layout.fillWidth: true
            Label { text: knob.name; Layout.preferredWidth: 102 }
            Slider {
                id: slider
                Layout.fillWidth: true
                value: knob.reading
                Keys.onShortcutOverride: event => {
                    if (event.modifiers === Qt.NoModifier && (event.key === Qt.Key_Left || event.key === Qt.Key_Right))
                        event.accepted = true
                }
                onMoved: knob.adjusted(Number(value.toFixed(knob.decimals)))
                Accessible.name: knob.name
            }
            Label {
                Layout.preferredWidth: 54
                horizontalAlignment: Text.AlignRight
                text: knob.reading.toFixed(knob.decimals) + knob.unit
            }
        }

        component PigmentButton: Button {
            required property string name
            required property color pigment
            text: name + " " + String(pigment)
        }

        component SceneArrow: Button {
            id: arrow
            required property bool previous
            Accessible.name: previous ? "Previous backdrop" : "Next backdrop"
            implicitHeight: 38
            implicitWidth: implicitHeight
            padding: 0
            contentItem: Item {
                Image {
                    anchors.centerIn: parent
                    width: 16
                    height: width
                    source: "chevron.svg"
                    mirror: arrow.previous
                }
            }
        }

        RowLayout {
            anchors.fill: parent
            spacing: 0

            Item {
                id: preview
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true

                Backdrop {
                    id: backdropSurface
                    anchors.fill: parent
                    entry: library.current
                }

                ThemePreview {
                    id: themePreview
                    anchors.fill: parent
                    backdrop: backdropSurface
                    themeIndex: themePicker.currentIndex
                    authState: authPicker.currentValue ?? "idle"
                    clockAppearance: Object.assign({}, window.adjustments, {
                        fontFamily: fontPicker.family || undefined,
                        fontWeight: fontPicker.weight,
                        fontStyleName: fontPicker.styleName,
                        fontAxes: fontPicker.axes,
                        fontFeatures: featureControls.features
                    })
                }

                // Inspector values use the shared defaults; the theme owns
                // layout and draws the only visible clock.
                ClockInspector {
                    id: clock
                    appearance: window.adjustments
                    font.pixelSize: themePreview.clockPixelSize
                    font.family: fontPicker.family
                    font.weight: fontPicker.weight
                    font.styleName: fontPicker.styleName
                    font.variableAxes: fontPicker.axes
                    font.features: featureControls.features
                }

                Label {
                    anchors.centerIn: parent
                    color: "white"
                    width: parent.width * 0.9
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    visible: text.length > 0
                    text: backdropSurface.error
                }
            }

            ScrollView {
                Layout.preferredWidth: 382
                Layout.fillHeight: true
                contentWidth: availableWidth
                contentHeight: inspector.implicitHeight
                clip: true

                ColumnLayout {
                    id: inspector
                    width: parent.width
                    spacing: 5

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.margins: 16
                        spacing: 7

                        Label { text: "Backdrop"; font.bold: true }
                        RowLayout {
                            Layout.fillWidth: true
                            SceneArrow { previous: true; onClicked: library.step(-1) }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    horizontalAlignment: Text.AlignHCenter
                                    font.bold: true
                                    elide: Text.ElideRight
                                    text: library.current.name
                                }
                                Label {
                                    Layout.fillWidth: true
                                    horizontalAlignment: Text.AlignHCenter
                                    elide: Text.ElideRight
                                    font.pixelSize: 12
                                    text: Backdrops.summary(library.currentIndex, library.entries.length,
                                        backdropSurface.luminance, backdropSurface.error)
                                }
                            }
                            SceneArrow { previous: false; onClicked: library.step(1) }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Button { text: "Choose image folder..."; onClicked: folders.open() }
                            Button {
                                text: backdropSurface.playing ? "Pause" : "Play"
                                visible: backdropSurface.isVideo
                                enabled: backdropSurface.canPlay
                                onClicked: backdropSurface.togglePlayback()
                            }
                        }

                        Label { text: "Lock theme"; font.bold: true; Layout.topMargin: 6 }
                        ComboBox {
                            id: themePicker
                            objectName: "previewThemePicker"
                            Layout.fillWidth: true
                            Accessible.name: "Lock theme"
                            textRole: "label"
                            model: themePreview.choices
                        }
                        Label { text: "Password status"; font.bold: true }
                        ComboBox {
                            id: authPicker
                            objectName: "previewAuthPicker"
                            Layout.fillWidth: true
                            Accessible.name: "Password status"
                            textRole: "label"
                            valueRole: "value"
                            model: [{ label: "Enter password", value: "idle" },
                                { label: "Authenticating...", value: "busy" },
                                { label: "Wrong password", value: "error" }]
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.margins: 16
                        Layout.topMargin: 0
                        spacing: 7
                        visible: themePreview.hasTaskbarControls

                        Label { text: "Taskbar glass"; font.bold: true }
                        Knob {
                            name: "Blur radius"
                            reading: themePreview.taskbarBlurRadius
                            from: 0
                            to: 64
                            step: 1
                            unit: " px"
                            onAdjusted: reading => themePreview.taskbarBlurOverride = reading
                        }
                        RowLayout {
                            Button {
                                text: "Reset to product values"
                                Layout.fillWidth: true
                                onClicked: themePreview.taskbarBlurOverride = -1
                            }
                            Button {
                                text: "Copy values"
                                Layout.fillWidth: true
                                onClicked: {
                                    const block = Values.serializeTaskbar(themePreview.taskbarBlurRadius,
                                        library.current.name, String(library.current.url ?? ""), backdropSurface.playing)
                                    Quickshell.clipboardText = block
                                    console.log("\n" + block)
                                }
                            }
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.margins: 16
                        Layout.topMargin: 0
                        spacing: 7
                        visible: themePreview.hasNumberShadowControls

                        Label { text: "Clockwork glass and shadow"; font.bold: true }
                        Knob {
                            name: "Glass tint"
                            reading: (themePreview.clockworkTheme?.clockGlassTint ?? 0) * 100
                            from: 0
                            to: 100
                            step: 1
                            unit: "%"
                            onAdjusted: reading => themePreview.clockGlassTintOverride = reading / 100
                        }
                        Repeater {
                            model: [
                                { key: "numberShadowRadius", label: "Shadow radius", min: 0, max: 16, scale: 1, unit: " px" },
                                { key: "numberShadowOffsetY", label: "Shadow Y offset", min: -12, max: 12, scale: 1, unit: " px" },
                                { key: "numberShadowOpacity", label: "Shadow alpha", min: 0, max: 100, scale: 100, unit: "%" }
                            ]
                            delegate: Knob {
                                required property var modelData
                                name: modelData.label
                                reading: (themePreview.clockworkTheme?.[modelData.key] ?? 0) * modelData.scale
                                from: modelData.min
                                to: modelData.max
                                step: 1
                                unit: modelData.unit
                                onAdjusted: reading => themePreview.numberShadowOverrides = Object.assign(
                                    {}, themePreview.numberShadowOverrides, { [modelData.key]: reading / modelData.scale })
                            }
                        }
                        RowLayout {
                            Button {
                                text: "Reset to product values"
                                Layout.fillWidth: true
                                onClicked: themePreview.resetClockworkValues()
                            }
                            Button {
                                text: "Copy values"
                                Layout.fillWidth: true
                                enabled: themePreview.clockworkTheme !== null
                                onClicked: {
                                    const block = Values.serializeClockwork(themePreview.clockworkTheme,
                                        library.current.name, String(library.current.url ?? ""), backdropSurface.playing)
                                    Quickshell.clipboardText = block
                                    console.log("\n" + block)
                                }
                            }
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.margins: 16
                        Layout.topMargin: 0
                        spacing: 7
                        visible: themePreview.hasFrostControls

                        Label { text: "Clock font"; font.bold: true }
                        FontPicker {
                            id: fontPicker
                            Layout.fillWidth: true
                            features: featureControls.features
                        }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            text: "Resolved: " + Fonts.resolvedDescription(clock.resolvedFont)
                        }
                        FontFeatures {
                            id: featureControls
                            Layout.fillWidth: true
                        }

                        ComboBox {
                            id: macPresetPicker
                            Layout.fillWidth: true
                            Accessible.name: "Mac Aerial presets"
                            displayText: "Load Mac Aerial preset..."
                            currentIndex: -1
                            textRole: "label"
                            valueRole: "value"
                            model: Values.macAerialPresets()
                            onActivated: {
                                window.adjustments = Values.macAerialPreset(currentValue)
                                fontPicker.reset(product.fontWeight)
                                currentIndex = -1
                            }
                        }

                        Label { text: "Frosted material"; font.bold: true; Layout.topMargin: 6 }
                        RowLayout {
                            CheckBox {
                                text: "Glass"
                                checked: clock.glassEnabled
                                onToggled: window.adjust("glassEnabled", checked)
                            }
                            CheckBox {
                                text: "Drop shadow"
                                checked: clock.dropShadowEnabled
                                onToggled: window.adjust("dropShadowEnabled", checked)
                            }
                        }
                        RowLayout {
                            PigmentButton {
                                name: "Tint"
                                pigment: clock.frostPigment
                                Layout.fillWidth: true
                                onClicked: colors.openFor("frostPigment", pigment)
                            }
                            PigmentButton {
                                name: "Edge"
                                pigment: clock.frostEdgePigment
                                Layout.fillWidth: true
                                onClicked: colors.openFor("frostEdgePigment", pigment)
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "Adaptive mode"; Layout.preferredWidth: 102 }
                            ComboBox {
                                id: adaptivePicker
                                Layout.fillWidth: true
                                Accessible.name: "Adaptive mode"
                                textRole: "label"
                                valueRole: "value"
                                model: Values.adaptiveModes()
                                currentValue: clock.adaptiveMode
                                onActivated: window.adjust("adaptiveMode", currentValue)
                            }
                            Button {
                                text: "Use preset"
                                enabled: clock.adaptiveMode !== "off"
                                onClicked: window.adjustments = Object.assign({}, window.adjustments,
                                    Values.adaptivePreset(clock.adaptiveMode, product))
                            }
                        }

                        Knob {
                            readonly property string strengthKey: Values.adaptiveMode(clock.adaptiveMode).strengthKey ?? ""
                            enabled: strengthKey.length > 0
                            name: "Strength"
                            reading: (strengthKey ? clock[strengthKey] : 0) * 100
                            from: 0
                            to: 100
                            step: 1
                            unit: "%"
                            onAdjusted: reading => window.adjust(strengthKey, reading / 100)
                        }

                        Knob {
                            enabled: clock.adaptiveMode !== "off"
                            name: "Luma pivot"
                            reading: clock.adaptivePivot * 100
                            from: 0
                            to: 100
                            step: 1
                            unit: "%"
                            onAdjusted: reading => window.adjust("adaptivePivot", reading / 100)
                        }

                        Repeater {
                            model: [
                                { key: "frostOpacity", label: "Tint alpha",
                                    min: 0, max: 100, step: 1, scale: 100, digits: 0, unit: "%" },
                                { key: "frostBlurRadius", label: "Blur radius",
                                    min: 0, max: 64, step: 1, scale: 1, digits: 0, unit: " px" },
                                { key: "frostSaturationLift", label: "Saturation lift",
                                    min: -100, max: 100, step: 1, scale: 100, digits: 0, unit: "%" },
                                { key: "frostBrightnessLift", label: "Brightness lift",
                                    min: -25, max: 25, step: 0.5, scale: 100, digits: 1, unit: "%" },
                                { key: "frostEdgeOpacity", label: "Edge alpha",
                                    min: 0, max: 100, step: 1, scale: 100, digits: 0, unit: "%" },
                                { key: "frostEdgeWidth", label: "Edge width",
                                    min: 0, max: 6, step: 0.25, scale: 1, digits: 2, unit: " px" },
                                { key: "tintShadeFactor", label: "Tint shade",
                                    min: 0.5, max: 2.5, step: 0.05, scale: 1, digits: 2, unit: "x" },
                                { key: "fontPixelSize", label: "Clock size",
                                    min: 24, max: 420, step: 1, scale: 1, digits: 0, unit: " px" },
                                { key: "shadowRadius", label: "Shadow radius",
                                    min: 0, max: 32, step: 1, scale: 1, digits: 0, unit: " px" },
                                { key: "shadowOffsetY", label: "Shadow Y offset",
                                    min: -16, max: 16, step: 1, scale: 1, digits: 0, unit: " px" },
                                { key: "shadowOpacity", label: "Shadow alpha",
                                    min: 0, max: 100, step: 1, scale: 100, digits: 0, unit: "%" }
                            ]
                            delegate: Knob {
                                required property var modelData
                                name: modelData.label
                                reading: clock[modelData.key] * modelData.scale
                                from: modelData.min
                                to: modelData.max
                                step: modelData.step
                                decimals: modelData.digits
                                unit: modelData.unit
                                onAdjusted: reading => window.adjust(modelData.key, reading / modelData.scale)
                            }
                        }

                        CheckBox {
                            text: "Show date"
                            checked: clock.dateText.length > 0
                            onToggled: window.adjust("showDate", checked)
                        }

                        Label { text: "Presets"; font.bold: true; Layout.topMargin: 6 }
                        RowLayout {
                            Repeater {
                                model: [10, 20, 30, 78]
                                Button {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    text: modelData === 78 ? "78% (old)" : modelData + "%"
                                    onClicked: window.adjustments = Values.presetAdjustments(modelData)
                                }
                            }
                        }
                        RowLayout {
                            Button {
                                text: "Reset to product values"
                                Layout.fillWidth: true
                                onClicked: window.adjustments = ({})
                            }
                            Button {
                                text: "Copy values"
                                Layout.fillWidth: true
                                onClicked: {
                                    const block = Values.serialize(clock, library.current.name,
                                        String(library.current.url ?? ""), backdropSurface.playing)
                                    Quickshell.clipboardText = block
                                    console.log("\n" + block)
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
