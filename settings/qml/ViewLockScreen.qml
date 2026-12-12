pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts
import AerialLock.Settings
import "../../Modules/Lock/ClockFonts.js" as Fonts
import "../../Modules/Lock" as LockModule
import "Controls" as VF

ViewPage {
    id: root
    required property SettingsController controller
    readonly property var controls: controller.controls
    readonly property var idleNotice: controller.notices.idle
    readonly property bool randomTheme: controls.randomTheme?.on ?? false
    readonly property var themes: randomTheme ? controller.themes.bundledRows : controller.themes.rows
    readonly property string fixedTheme: controls.theme?.value ?? "Macintosh.qml"
    property string randomPreviewTheme: ""
    property string themeActionMessage: ""
    readonly property string selectedTheme: randomTheme ? randomPreviewTarget() : fixedTheme
    readonly property var selectedRow: themes.find(theme => theme.name === selectedTheme)
    readonly property string selectedTitle: selectedRow?.title ?? selectedTheme
    readonly property string randomPreviewTitle: selectedTitle.length > 0
        ? qsTr("Random - previewing %1").arg(selectedTitle) : qsTr("Random")
    property bool live: true
    property date clockTime: wallClock.now
    property date sampleTime: new Date()
    property date fontSampleTime: new Date()
    property int savedMinutes: 5
    readonly property int minutes: Math.floor((controls["idle.timeoutSeconds"]?.value ?? 0) / 60)
    readonly property var catalogue: controller.themes.clockFonts
    readonly property var selectedFixture: preview(selectedTheme)
    readonly property var fontTiles: Fonts.fontTiles(catalogue)
    readonly property string currentFont: Fonts.selectedFontTile(selectedTheme, controller.clockFontChoices, catalogue)
    readonly property string defaultFont: Fonts.selectedFontTile(selectedTheme, {}, catalogue)
    readonly property string fontSpecimen: localizedSpecimen(fontSampleTime)
    readonly property string fontReference: localizedSpecimen(new Date(2026, 0, 1, 12, 58))
    readonly property color backgroundColor: controls.backgroundColor?.color ?? "black"
    readonly property bool detailsEnabled: controls["lockScreen.details.enabled"]?.on ?? true

    function randomPreviewTarget(): string {
        if (themes.some(theme => theme.name === randomPreviewTheme)) return randomPreviewTheme
        if (themes.some(theme => theme.name === fixedTheme)) return fixedTheme
        return themes[0]?.name ?? ""
    }
    function activateTheme(theme: string): void {
        if (randomTheme) randomPreviewTheme = theme
        else controller.edit("theme", theme)
    }
    function editOrResetTheme(row: var): void {
        themeActionMessage = ""
        if (row.userCopy) {
            resetTheme.themeName = row.name
            resetTheme.themeTitle = row.title
            resetTheme.open()
        } else if (!controller.copyBuiltinTheme(row.name)) {
            themeActionMessage = qsTr("Could not create an edited copy of %1.").arg(row.title)
        }
    }
    function preview(theme: string): var {
        // Read the notify-backed dependencies before querying the projection.
        if (!controls.theme) return ({})
        return controller.themePreview(theme, sampleTime)
    }
    function localizedSpecimen(at: date): string {
        // Observe the applied locale and time mode, even without a live theme scene.
        if (!controls["formats.clock"]) return ""
        return controller.clockFontSample(at)
    }
    function updatePreviewTime(): void {
        if (live) sampleTime = clockTime
    }
    onClockTimeChanged: updatePreviewTime()
    onLiveChanged: updatePreviewTime()
    Component.onCompleted: sampleTime = clockTime
    onVisibleChanged: if (visible) {
        wallClock.refresh()
        controller.refreshWallpaper()
    }
    onMinutesChanged: if (minutes > 0) savedMinutes = Math.min(60, minutes)
    Timer {
        id: wallClock
        property date now: new Date()
        interval: 1000; running: root.visible; repeat: true
        function refresh(): void {
            const current = new Date()
            const minute = Math.floor(current.getTime() / 60000)
            if (minute !== Math.floor(root.fontSampleTime.getTime() / 60000)) root.fontSampleTime = current
            if (minute !== Math.floor(now.getTime() / 60000)) now = current
        }
        onTriggered: refresh()
    }
    component LockPanel: VF.Panel {
        id: panel
        property alias sectionItems: items.data
        default property alias itemsData: items.data
        implicitHeight: items.implicitHeight + 32
        ColumnLayout { id: items; anchors.fill: parent; anchors.margins: 16; spacing: 8 }
    }
    component DetailsRow: ColumnLayout {
        id: row
        required property string element
        required property string title
        readonly property string key: "lockScreen.details." + element
        readonly property bool shown: root.controls[key + ".show"]?.on ?? true
        readonly property string position: root.controls[key + ".position"]?.value ?? ""
        spacing: 4

        VF.SwitchCell {
            objectName: "detailsSwitch_" + row.element
            Layout.fillWidth: true
            title: row.title
            checked: row.shown
            onToggled: checked => root.controller.edit(row.key + ".show", checked)
        }
        VF.SaveError { text: root.controls[row.key + ".show"]?.error ?? "" }
        VF.Panel {
            Layout.fillWidth: true
            implicitHeight: positions.implicitHeight + 16
            color: VF.Viewfinder.raised
            enabled: row.shown
            GridLayout {
                id: positions
                anchors.fill: parent
                anchors.margins: 8
                columns: 3
                rows: 3
                columnSpacing: 4
                rowSpacing: 4
                C.ButtonGroup { id: group }
                Repeater {
                    model: [
                        {value: "top-left", title: qsTr("Top left"), row: 0, column: 0},
                        {value: "top-right", title: qsTr("Top right"), row: 0, column: 2},
                        {value: "center", title: qsTr("Centre"), row: 1, column: 1},
                        {value: "bottom-left", title: qsTr("Bottom left"), row: 2, column: 0},
                        {value: "bottom-right", title: qsTr("Bottom right"), row: 2, column: 2}
                    ]
                    VF.ChoiceTile {
                        required property var modelData
                        objectName: "detailsPosition_" + row.element + "_" + modelData.value
                        Layout.row: modelData.row
                        Layout.column: modelData.column
                        Layout.fillWidth: true
                        Layout.minimumWidth: implicitWidth
                        Layout.preferredHeight: 32
                        Accessible.name: qsTr("%1: %2").arg(row.title).arg(modelData.title)
                        C.ButtonGroup.group: group
                        checked: modelData.value === row.position
                        C.ToolTip.visible: hovered || activeFocus
                        C.ToolTip.text: modelData.title
                        onClicked: root.controller.edit(row.key + ".position", modelData.value)
                    }
                }
            }
        }
        VF.SaveError {
            objectName: row.element === "name" ? "detailNameSaveError" : "detailCaptionSaveError"
            text: root.controls[row.key + ".position"]?.error ?? ""
        }
    }
    component FontTile: VF.Button {
        id: tile
        required property LockModule.ClockFontFace face
        required property string choice
        required property bool themeDefault
        required property string specimen
        required property string reference
        readonly property string resolvedFamily: fontInfo.family
        readonly property bool faceReady: !face.descriptor.file || !!face.name
        implicitHeight: Math.ceil(referenceText.implicitHeight + caption.implicitHeight + defaultLabel.implicitHeight
            + copy.spacing * 2 + topPadding + bottomPadding)
        implicitWidth: Math.ceil(Math.max(referenceText.implicitWidth, caption.implicitWidth, defaultLabel.implicitWidth)
            + leftPadding + rightPadding)
        kind: "tile"
        surfaceRadius: 8
        padding: 8
        leftPadding: padding
        rightPadding: padding
        Accessible.role: Accessible.RadioButton
        Accessible.name: themeDefault ? qsTr("%1 (theme default)").arg(text) : text
        Accessible.checkable: true
        Accessible.checked: selected
        FontInfo { id: fontInfo; font: sample.font }
        Text {
            id: referenceText
            visible: false
            font: sample.font
            text: tile.reference
            textFormat: Text.PlainText
        }
        contentItem: Item {
            Column {
                id: copy
                width: parent.width
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Text {
                    id: sample
                    objectName: "clockFontSpecimen"
                    width: parent.width
                    font.family: tile.face.family
                    font.variableAxes: tile.face.axes
                    font.styleName: tile.face.styleName
                    font.weight: tile.face.weight
                    font.pixelSize: 24
                    // A wider time (e.g. a longer localized AM marker) can still fit
                    // without making the grid change width or eliding any characters.
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 1
                    text: tile.specimen
                    color: tile.foreground
                    textFormat: Text.PlainText
                    horizontalAlignment: Text.AlignHCenter
                }
                VF.Txt {
                    id: caption
                    objectName: "clockFontLabel"
                    width: parent.width
                    text: tile.text
                    color: tile.selected ? tile.foreground : VF.Viewfinder.ink2
                    elide: Text.ElideNone
                    font.pixelSize: 10
                    horizontalAlignment: Text.AlignHCenter
                }
                Item {
                    width: parent.width
                    height: defaultLabel.implicitHeight
                    VF.Txt {
                        id: defaultLabel
                        objectName: "clockFontDefault"
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: tile.themeDefault
                        text: qsTr("Default")
                        color: tile.selected ? tile.foreground : VF.Viewfinder.ink
                        font.pixelSize: 10
                        weight: Font.DemiBold
                    }
                }
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        VF.Readout { Layout.fillWidth: true; text: "Lock screen"; font.pixelSize: 40 }
        VF.Button {
            objectName: "viewLockNow"
            text: "Lock now"; glyph: "lock"; kind: "primary"
            enabled: root.controller.systemd.available && !root.controller.systemd.locking
            Accessible.description: root.controller.systemd.lockReason
            onClicked: root.controller.systemd.lockNow()
        }
    }
    VF.Txt { Layout.fillWidth: true; text: root.controller.systemd.lockReason; visible: text.length > 0; font.pixelSize: 13; color: VF.Viewfinder.ink2 }
    VF.SaveError { objectName: "themeSaveError"; text: root.controls.theme?.error ?? "" }
    LockPanel {
        Layout.fillWidth: true
        GridLayout {
            Layout.fillWidth: true; columns: root.compact ? 1 : 2; columnSpacing: 16; rowSpacing: 12
            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 420
                spacing: 4
                VF.Readout {
                    objectName: "randomPreviewTitle"
                    Layout.fillWidth: true
                    visible: root.randomTheme
                    text: root.randomPreviewTitle
                }
                VF.Panel {
                    id: previewPanel
                    Layout.fillWidth: true
                    Layout.preferredHeight: width * 0.625
                    color: root.backgroundColor
                    clip: true
                    ViewThemePreview {
                        objectName: "lockLivePreview"
                        anchors.fill: parent
                        fixture: root.selectedFixture
                        catalogue: root.catalogue
                        backgroundColor: root.backgroundColor
                    }
                    ViewThemeStill {
                        anchors.fill: parent
                        visible: root.selectedRow?.user ?? false
                        source: visible ? (root.selectedRow?.preview ?? "") : ""
                    }
                }
                VF.SwitchCell {
                    objectName: "lockPreviewClock"
                    Layout.fillWidth: true; title: qsTr("Lock screen preview"); detail: root.randomTheme ? "" : root.selectedTitle; checked: root.live
                    onToggled: checked => root.live = checked
                }
            }
            ColumnLayout {
                Layout.fillWidth: true; Layout.alignment: Qt.AlignTop; Layout.preferredWidth: 296
                spacing: 0
                VF.SwitchCell {
                    objectName: "viewVideoDetailsEnabled"
                    Layout.fillWidth: true
                    title: "Video details"
                    detail: "From the video's catalogue entry"
                    checked: root.detailsEnabled
                    onToggled: checked => root.controller.edit("lockScreen.details.enabled", checked)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    enabled: root.detailsEnabled && root.controller.panel === "settings"
                    DetailsRow { Layout.fillWidth: true; element: "name"; title: qsTr("Video name") }
                    DetailsRow { Layout.fillWidth: true; element: "caption"; title: qsTr("Caption") }
                }
            }
        }
    }
    LockPanel {
        Layout.fillWidth: true
        RowLayout {
            Layout.fillWidth: true
            VF.Readout { text: "Theme" }
            VF.Txt {
                objectName: "randomThemeChip"
                visible: root.randomTheme
                text: qsTr("Random")
                color: VF.Viewfinder.ink
                leftPadding: 8; rightPadding: 8
                topPadding: 3; bottomPadding: 3
                Rectangle { anchors.fill: parent; z: -1; radius: height / 2; color: VF.Viewfinder.raised }
            }
            Item { Layout.fillWidth: true }
        }
        GridLayout {
            Layout.fillWidth: true; columns: root.compact ? 3 : 5; columnSpacing: 8; rowSpacing: 6
            Repeater {
                model: root.themes
                VF.Button {
                    id: themeTile
                    required property var modelData
                    objectName: "viewTheme_" + modelData.name
                    selected: !root.randomTheme && root.selectedTheme === modelData.name
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredWidth: 1
                    padding: 4
                    leftPadding: 4
                    rightPadding: 4
                    kind: "quiet"
                    surfaceRadius: 8
                    implicitHeight: previewTile.implicitHeight + 8
                    text: modelData.title
                    Accessible.role: root.randomTheme ? Accessible.Button : Accessible.RadioButton
                    Accessible.checkable: !root.randomTheme
                    Accessible.checked: selected
                    contentItem: ColumnLayout {
                        id: previewTile
                        spacing: 2
                        Item {
                            Layout.fillWidth: true
                            Layout.preferredHeight: width * 0.625
                            clip: true
                            ViewThemePreview {
                                objectName: "themeLiveThumbnail"
                                anchors.fill: parent
                                catalogue: root.catalogue
                                fixture: visible && !themeTile.modelData.user ? root.preview(themeTile.modelData.name) : ({})
                                backgroundColor: root.backgroundColor
                            }
                            ViewThemeStill {
                                anchors.fill: parent
                                visible: themeTile.modelData.user
                                source: visible ? themeTile.modelData.preview : ""
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            VF.Readout { Layout.fillWidth: true; font.pixelSize: 16; horizontalAlignment: Text.AlignHCenter; text: themeTile.text }
                            VF.Button {
                                id: themeAction
                                objectName: "themeAction_" + themeTile.modelData.name
                                visible: themeTile.modelData.bundled
                                enabled: root.controller.panel === "settings"
                                kind: "quiet"
                                glyph: themeTile.modelData.userCopy ? "rotate-ccw" : "pencil"
                                implicitHeight: 28
                                Accessible.name: themeTile.modelData.userCopy
                                    ? qsTr("Reset %1").arg(themeTile.modelData.title)
                                    : qsTr("Edit %1").arg(themeTile.modelData.title)
                                C.ToolTip.visible: hovered
                                C.ToolTip.text: Accessible.name
                                onClicked: root.editOrResetTheme(themeTile.modelData)
                            }
                        }
                    }
                    onClicked: root.activateTheme(modelData.name)
                }
            }
        }
        VF.Txt {
            Layout.fillWidth: true
            visible: text.length > 0
            text: root.themeActionMessage
            color: VF.Viewfinder.rec
        }
        VF.SwitchCell {
            objectName: "viewRandomTheme"
            Layout.fillWidth: true
            enabled: root.controller.panel === "settings"
            title: qsTr("Random theme for each lock")
            checked: root.randomTheme
            onToggled: checked => root.controller.edit("randomTheme", checked)
        }
        VF.SaveError { text: root.controls.randomTheme?.error ?? "" }
    }
    LockPanel {
        Layout.fillWidth: true
        VF.Readout { Layout.fillWidth: true; text: "Clock font for " + root.selectedTitle }
        GridLayout {
            id: fontGrid
            objectName: "clockFontGrid"
            Layout.fillWidth: true
            // The panel allocates the width; old columns must not set its minimum.
            Layout.minimumWidth: 0
            columns: columnsFor(width, widestTile, columnSpacing, options.count)
            rowSpacing: 6
            columnSpacing: 6
            readonly property real widestTile: measureTiles()

            function measureTiles(): real {
                let widest = 0
                for (let i = 0; i < options.count; ++i)
                    widest = Math.max(widest, options.itemAt(i)?.implicitWidth ?? 0)
                return widest
            }

            function columnsFor(available: real, tile: real, gap: real, count: int): int {
                if (tile <= 0) return 1
                return Math.max(1, Math.min(count, Math.floor((available + gap) / (tile + gap))))
            }
            Repeater {
                id: options
                model: root.fontTiles
                FontTile {
                    id: fontTile
                    required property string modelData
                    readonly property var sampleFace: Fonts.fontTileSpecimen(choice, root.catalogue)
                    choice: modelData
                    objectName: "clockFont_" + choice
                    Layout.fillWidth: true
                    Layout.minimumWidth: fontGrid.widestTile
                    Layout.preferredWidth: fontGrid.widestTile
                    specimen: root.fontSpecimen
                    reference: root.fontReference
                    face: LockModule.ClockFontFace {
                        catalogue: root.catalogue
                        themeId: fontTile.sampleFace.theme
                        requestedFamily: fontTile.sampleFace.choice
                        requestedWeight: fontTile.sampleFace.weight
                        file: root.controller.clockFontFile(descriptor.file)
                    }
                    text: choice === "System font" ? qsTr("System font") : choice
                    selected: root.currentFont === choice
                    themeDefault: root.defaultFont === choice
                    onClicked: root.controller.setClockFont(root.selectedTheme,
                        Fonts.savedFontTile(root.selectedTheme, choice, root.catalogue))
                }
            }
        }
    }
    LockPanel {
        Layout.fillWidth: true
        VF.SwitchCell {
            objectName: "viewMatchDesktopAppearance"
            Layout.fillWidth: true
            title: qsTr("Match videos to desktop appearance")
            detail: qsTr("Night videos in dark mode, daytime videos in light mode")
            checked: root.controls["lockScreen.matchDesktopAppearance"]?.on ?? false
            onToggled: checked => root.controller.edit("lockScreen.matchDesktopAppearance", checked)
        }
        VF.SaveError { text: root.controls["lockScreen.matchDesktopAppearance"]?.error ?? "" }
        VF.SettingRow {
            objectName: "fallbackBackgroundRow"
            Layout.fillWidth: true
            title: "When no video is ready"; detail: root.controls.fallbackBackground?.description ?? ""; glyph: "image"
            VF.Dial {
                objectName: "fallbackBackground"
                choices: ["Wallpaper", "Image", "Color"]
                currentIndex: ["desktop", "image", "solid"].indexOf(root.controls.fallbackBackground?.value?.mode)
                onSelected: index => {
                    if (index === 2) colorDrawer.openForColor(root.controls.backgroundColor.value)
                    else root.controller.chooseFallbackBackground(["desktop", "image"][index])
                }
            }
        }
        VF.SwitchCell { objectName: "powerActions.enabled"; Layout.fillWidth: true; title: "Power buttons"; glyph: "power"; checked: root.controls["powerActions.enabled"]?.on ?? false; onToggled: checked => root.controller.edit("powerActions.enabled", checked) }
        VF.SettingRow {
            objectName: "idleNotice"
            Layout.fillWidth: true
            visible: !!root.idleNotice.id
            title: root.idleNotice.title ?? ""; detail: root.idleNotice.actionReason || root.idleNotice.message || ""; glyph: "circle-alert"
            VF.Button {
                objectName: "viewIdleAction"
                visible: !!root.idleNotice.actionLabel && !root.idleNotice.actionReason
                text: root.idleNotice.actionLabel ?? ""; small: true
                onClicked: root.controller.dispatchAction(root.idleNotice.actionId)
            }
        }
        VF.SettingRow {
            Layout.fillWidth: true
            title: "Lock when idle"; glyph: "timer"; detail: "aerial-idle locks after this long"
            VF.Stepper {
                objectName: "idleTimeout"
                value: root.controller.formatNumber(root.minutes || root.savedMinutes) + " min"
                canDecrement: root.minutes > 1
                canIncrement: root.minutes > 0 && root.minutes < 60
                onStepped: direction => root.controller.setIdleMinutes(root.minutes + direction)
            }
            VF.Switch { checked: root.minutes > 0; Accessible.name: "Lock when idle"; onToggled: root.controller.setIdleMinutes(checked ? root.savedMinutes : 0) }
        }
        Repeater {
            model: [["idle.lockOnSuspend", "Lock before sleep", "moon"], ["idle.respectInhibitors", "Wait while video plays", "film"],
                ["idle.logindLockUnlock", "Follow system lock requests", "lock"], ["ignoreLeadingSpaces", "Ignore leading spaces", "type"]]
            VF.SwitchCell {
                required property var modelData
                objectName: modelData[0]
                Layout.fillWidth: true
                title: modelData[1]; glyph: modelData[2]; checked: root.controls[modelData[0]]?.on ?? false
                onToggled: checked => root.controller.edit(modelData[0], checked)
            }
        }
    }
    VF.Drawer {
        id: resetTheme
        objectName: "resetThemeDrawer"
        property string themeName: ""
        property string themeTitle: ""
        title: qsTr("Reset %1?").arg(themeTitle)
        onOpened: cancelThemeReset.forceActiveFocus()
        VF.Txt {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            elide: Text.ElideNone
            maximumLineCount: 8
            text: qsTr("Your edited copy in ~/.config/aerial-lock/themes/ will be deleted and the built-in theme will be used again.")
        }
        footer: [
            VF.Button { id: cancelThemeReset; objectName: "cancelThemeReset"; text: qsTr("Cancel"); onClicked: resetTheme.close() },
            VF.Button {
                objectName: "confirmThemeReset"
                kind: "destructive"
                text: qsTr("Reset")
                onClicked: {
                    if (!root.controller.removeUserTheme(resetTheme.themeName))
                        root.themeActionMessage = qsTr("Could not reset %1.").arg(resetTheme.themeTitle)
                    resetTheme.close()
                }
            }
        ]
    }
    VF.Drawer {
        id: colorDrawer
        objectName: "colorDrawer"
        title: "Background color"
        readonly property var presets: [{ label: "Black", value: "#000000" },
            { label: "Graphite", value: "#1f2124" }, { label: "Midnight", value: "#101a33" }]
        property int selection: 0
        readonly property bool custom: selection === presets.length
        readonly property string draft: custom ? root.controller.canonicalColor(colorValue.text) : presets[selection].value

        function openForColor(value: string): void {
            const canonical = root.controller.canonicalColor(value)
            const matched = presets.findIndex(preset => preset.value === canonical)
            selection = matched < 0 ? presets.length : matched
            colorValue.text = canonical || value
            open()
        }

        VF.Dial {
            objectName: "backgroundColorPresets"
            Layout.fillWidth: true
            choices: colorDrawer.presets.map(preset => preset.label).concat(["Custom"])
            currentIndex: colorDrawer.selection
            onSelected: index => colorDrawer.selection = index
        }
        VF.Field { id: colorValue; objectName: "colorField"; Layout.fillWidth: true; visible: colorDrawer.custom; label: "Color"; placeholderText: "#000000" }
        RowLayout {
            Layout.fillWidth: true
            Rectangle {
                objectName: "colorSwatch"
                visible: !!colorDrawer.draft
                Layout.preferredWidth: 24; Layout.preferredHeight: 24
                radius: 4; border.width: 1; border.color: VF.Viewfinder.line
                color: colorDrawer.draft || "transparent"
            }
            VF.Txt {
                objectName: "colorReadout"
                Layout.fillWidth: true
                text: !colorDrawer.custom ? colorDrawer.presets[colorDrawer.selection].label
                    : colorDrawer.draft ? "Custom: " + colorDrawer.draft : "Enter a valid color, such as #000000."
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            VF.Button { objectName: "cancelColor"; text: "Cancel"; onClicked: colorDrawer.close() }
            VF.Button {
                objectName: "applyColor"
                kind: "primary"; text: "Use color"
                enabled: !!colorDrawer.draft
                onClicked: { root.controller.setColor(colorDrawer.draft); root.controller.chooseFallbackBackground("solid"); colorDrawer.close() }
            }
        }
    }
}
