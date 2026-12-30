pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts
import AerialLock.Settings
import "../../Modules/Lock/ClockFonts.js" as Fonts
import "../../Modules/Lock/BackgroundChain.js" as Chain
import "../../Modules/Lock" as LockModule
import "Controls" as VF
import "Controls/PickerColors.js" as Colors

ViewPage {
    id: root
    required property SettingsController controller
    readonly property var controls: controller.controls
    readonly property var idleNotice: controller.notices.idle
    readonly property bool randomTheme: controls.randomTheme?.on ?? false
    readonly property var themes: controller.themes.rows
    readonly property string fixedTheme: controls.theme?.value ?? "Macintosh.qml"
    property string randomPreviewTheme: ""
    property string themeActionMessage: ""
    readonly property string selectedTheme: randomTheme ? randomPreviewTarget() : fixedTheme
    readonly property var selectedRow: themes.find(theme => theme.name === selectedTheme)
    readonly property bool drawsClock: !selectedRow || controller.themeDrawsClock(selectedRow.path)
    readonly property string selectedTitle: selectedRow?.title ?? selectedTheme
    readonly property string randomPreviewTitle: selectedTitle.length > 0
        ? qsTr("Random - previewing %1").arg(selectedTitle) : qsTr("Random")
    property bool live: true
    property date clockTime: wallClock.now
    property date sampleTime: new Date()
    property date fontSampleTime: new Date()
    property real savedIdleSeconds: 300
    readonly property var idleTimeout: controls["idle.timeoutSeconds"] ?? ({})
    readonly property real idleSeconds: idleTimeout.value ?? 0
    readonly property var monitorSleep: controller.monitorSleep
    readonly property var monitorTimeout: controls["lockScreen.monitorSleep.seconds"] ?? ({})
    readonly property var catalogue: controller.themes.clockFonts
    readonly property var selectedFixture: preview(selectedTheme)
    readonly property var fontTiles: Fonts.fontTiles(catalogue)
    readonly property string currentFont: Fonts.selectedFontTile(selectedTheme, controller.clockFontChoices, catalogue)
    readonly property string defaultFont: Fonts.selectedFontTile(selectedTheme, {}, catalogue)
    readonly property string fontSpecimen: localizedSpecimen(fontSampleTime)
    readonly property string fontReference: localizedSpecimen(new Date(2026, 0, 1, 12, 58))
    readonly property color backgroundColor: controls.backgroundColor?.color ?? "black"
    readonly property string fallbackMode: controls.fallbackBackground?.value?.mode ?? ""
    readonly property bool detailsEnabled: controls["lockScreen.details.enabled"]?.on ?? true
    readonly property string messageText: controls["lockScreen.message.text"]?.value ?? ""
    readonly property string messageShow: controls["lockScreen.message.show"]?.value ?? "always"
    readonly property var backgroundFacts: controls.fallbackBackground ?? ({})
    readonly property var videoFacts: Chain.previewVideoFacts(controller.videoInventory)
    readonly property bool playVideo: controls["lockScreen.video.enabled"]?.on ?? true
    readonly property bool playOnBattery: controls["lockScreen.video.onBattery"]?.on ?? true
    readonly property bool stillOnBattery: controls["lockScreen.video.stillOnBattery"]?.on ?? false
    readonly property var chain: Chain.resolve({start: fallbackMode, videoEnabled: playVideo, videoOnBattery: playOnBattery,
        videoStillOnBattery: stillOnBattery,
        power: controller.backgroundPower, clipsReady: videoFacts.clipsReady, localOnly: videoFacts.localOnly,
        stillReady: !!videoFacts.still.stillPath, wallpaperReady: !!String(backgroundFacts.wallpaperUrl ?? ""),
        imageReady: !!String(backgroundFacts.imageUrl ?? ""), imagePath: backgroundFacts.value?.imagePath ?? ""})
    readonly property bool usesVideoPreview: chain.video === "plays" || chain.video === "battery-stills"
    readonly property bool backgroundWritable: controller.panel === "settings" && !controller.reconnecting
        && !backgroundFacts.pending && !controls.backgroundColor?.pending && !controls["lockScreen.video.enabled"]?.pending
        && !controls["lockScreen.video.onBattery"]?.pending && !controls["lockScreen.video.stillOnBattery"]?.pending
        && !controls["lockScreen.matchDesktopAppearance"]?.pending
    readonly property var videoSample: controller.videoPreviewClip(videoFacts.video.assetKey ?? "")
    readonly property var stillSample: controller.videoPreviewClip(videoFacts.still.assetKey ?? "")
    readonly property var pictureKinds: ["still", "desktop", "image", "solid"]
    readonly property var pictureTitles: [qsTr("Video still"), qsTr("Desktop wallpaper"), qsTr("Image"), qsTr("Color")]

    function fileImage(path: string): url {
        return path ? "file://" + path.split("/").map(encodeURIComponent).join("/") : ""
    }
    function pictureUrl(kind: string): url {
        if (kind === "still") return fileImage(videoFacts.still.stillPath ?? "")
        if (kind === "desktop") return backgroundFacts.wallpaperUrl ?? ""
        if (kind === "image") return backgroundFacts.imageUrl ?? ""
        return ""
    }
    function perspective(fixture: var): var {
        const video = root.usesVideoPreview
        const showsStill = chain.picture === "still"
        const chosen = video ? videoFacts.video : showsStill ? videoFacts.still : ({})
        const detail = video ? videoSample : showsStill ? stillSample : ({})
        const backdrop = video && (detail.poster || chosen.stillPath) ? (detail.poster || fileImage(chosen.stillPath))
            : pictureUrl(chain.picture)
        return Object.assign({}, fixture, {backdrop, hasVideo: video || showsStill,
            message: {text: root.messageText, show: root.messageShow},
            clipName: chosen.name ?? "", sourceName: chosen.sourceName ?? "", poi: {text: detail.posterCaption ?? ""}})
    }
    function stepDetail(kind: string): string {
        if (kind === "still") return qsTr("First displayable frame of a downloaded clip")
        if (kind === "desktop") return qsTr("From Atmosphera")
        if (kind === "image") return backgroundFacts.imageName ?? ""
        return Colors.detail(backgroundColor)
    }
    function skipCopy(reason: string): string {
        switch (reason) {
        case "local-no-still": return qsTr("Local videos do not have saved stills")
        case "no-still": return qsTr("No still for this clip yet")
        case "no-wallpaper": return qsTr("No supported wallpaper")
        case "no-image": return qsTr("No image chosen")
        case "unreadable": return qsTr("Can't read %1").arg(backgroundFacts.imageName ?? "")
        default: return qsTr("No clips downloaded yet")
        }
    }
    function stepStatus(step: var): string {
        const detail = stepDetail(step.kind)
        const value = (step.kind === "image" || step.kind === "solid") && detail ? ": " + detail : ""
        switch (step.state) {
        case "shows": return qsTr("Shows now") + value
        case "until-video": return qsTr("Until the video starts")
        case "until-stills": return qsTr("Until video stills load")
        case "not-used": return qsTr("Not used") + value
        case "skipped": return skipCopy(step.reason)
        default: return detail
        }
    }
    function moveBackgroundChoice(index: int, key: int): void {
        const move = key === Qt.Key_Home ? "first" : key === Qt.Key_End ? "last" : key === Qt.Key_Up ? "previous" : "next"
        const next = Chain.nextPictureIndex(index, pictureKinds.length, move)
        const candidate = pictureOptions.itemAt(next) as VF.ChainStep
        if (!candidate || index === next) return
        candidate.focusChoice()
        // Moving through the group does not launch the portal. A click or
        // Space on the empty Image row requests the chooser explicitly.
        if (pictureKinds[next] !== "image" || !!backgroundFacts.value?.imagePath)
            controller.chooseFallbackBackground(pictureKinds[next])
    }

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
            resetTheme.themeVersion = row.version
            resetTheme.open()
        } else if (!controller.copyBuiltinTheme(row.name)) {
            themeActionMessage = qsTr("Could not create an edited copy of %1.").arg(row.title)
        }
    }
    function preview(theme: string): var {
        // Read the notify-backed dependencies before querying the projection.
        if (!controls.theme || !themes.some(row => row.name === theme)) return ({})
        return perspective(controller.themePreview(theme, sampleTime))
    }
    function localizedSpecimen(at: date): string {
        // Observe the applied locale and time mode, even without a live theme scene.
        if (!controls["formats.clock"]) return ""
        return controller.clockFontSample(at)
    }
    function updatePreviewTime(): void {
        if (live) sampleTime = clockTime
    }
    function refreshWhenVisible(): void {
        if (!root.visible) return
        wallClock.refresh()
        root.controller.refreshWallpaper()
        root.controller.refreshVideoInventory()
        root.controller.refreshMonitorSleep()
    }
    onClockTimeChanged: updatePreviewTime()
    onLiveChanged: updatePreviewTime()
    Component.onCompleted: sampleTime = clockTime
    // Wallpaper refresh emits changed; do not re-enter the visibility binding.
    onVisibleChanged: {
        if (root.visible) Qt.callLater(root.refreshWhenVisible)
        else root.controller.flushMessageDraft()
    }
    Timer { interval: 5000; running: root.visible; repeat: true; onTriggered: root.controller.refreshVideoInventory() }
    onIdleSecondsChanged: if (idleSeconds > 0) savedIdleSeconds = idleSeconds
    function idleDuration(seconds: real): string {
        const minutes = Math.floor(seconds / 60)
        const remainder = seconds % 60
        if (minutes === 0) return qsTr("%1 s").arg(controller.formatNumber(remainder))
        const wholeMinutes = qsTr("%1 min").arg(controller.formatNumber(minutes))
        return remainder ? qsTr("%1 %2 s").arg(wholeMinutes).arg(controller.formatNumber(remainder)) : wholeMinutes
    }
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
        objectName: "messagePanel"
        Layout.fillWidth: true
        VF.Readout { text: qsTr("Message"); Layout.fillWidth: true }
        VF.TextBox {
            id: messageBox
            objectName: "messageTextBox"
            Layout.fillWidth: true
            label: qsTr("Message")
            placeholderText: qsTr("Authorized users only")
            text: root.messageText
            readOnly: root.controller.panel !== "settings" || root.controller.reconnecting
            error: root.controls["lockScreen.message.text"]?.error ?? ""
            onDraftChanged: {
                if (text !== root.messageText)
                    root.controller.updateMessageDraft(text, inputMethodComposing)
            }
            onCompositionChanged: {
                root.controller.updateMessageDraft(text, inputMethodComposing)
                if (!editorActiveFocus || !root.visible) root.controller.flushMessageDraft()
            }
            onEditingFinished: root.controller.flushMessageDraft()
        }
        VF.SaveError { objectName: "messageTextSaveError"; text: root.controls["lockScreen.message.text"]?.error ?? "" }
        GridLayout {
            Layout.fillWidth: true
            columns: root.compact ? 2 : 3
            columnSpacing: 8
            rowSpacing: 6
            enabled: root.controller.panel === "settings" && !root.controller.reconnecting
            C.ButtonGroup { id: messageGroup }
            Repeater {
                model: [
                    {value: "off", title: qsTr("Off")},
                    {value: "always", title: qsTr("Always")},
                    {value: "with-field", title: qsTr("With password box")},
                    {value: "typing", title: qsTr("While typing")},
                    {value: "after-failure", title: qsTr("After a wrong password")}
                ]
                VF.ChoiceTile {
                    required property var modelData
                    objectName: "messageShow_" + modelData.value
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: modelData.title
                    C.ButtonGroup.group: messageGroup
                    checked: root.messageShow === modelData.value
                    onClicked: root.controller.edit("lockScreen.message.show", modelData.value)
                }
            }
        }
        VF.SaveError { objectName: "messageShowSaveError"; text: root.controls["lockScreen.message.show"]?.error ?? "" }
    }
    LockPanel {
        objectName: "backgroundPanel"
        Layout.fillWidth: true
        VF.Readout { text: qsTr("Background"); Layout.fillWidth: true }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            enabled: root.backgroundWritable
            VF.SwitchCell {
                objectName: "viewPlayVideo"; Layout.fillWidth: true; divider: false
                glyph: "film"; title: qsTr("Play video"); detail: qsTr("Videos play behind the clock")
                checked: root.playVideo
                onToggled: checked => root.controller.edit("lockScreen.video.enabled", checked)
            }
            VF.SwitchCell {
                objectName: "viewPlayVideoOnBattery"; Layout.fillWidth: true; divider: false
                enabled: root.playVideo && !root.stillOnBattery; glyph: "battery-medium"; title: qsTr("Play video on battery")
                detail: root.stillOnBattery ? qsTr("Video stills are used on battery")
                    : root.controller.backgroundPower === "battery" ? qsTr("Now: on battery")
                    : root.controller.backgroundPower === "ac" ? qsTr("Now: AC power") : qsTr("Power source unknown")
                checked: root.playOnBattery
                onToggled: checked => root.controller.edit("lockScreen.video.onBattery", checked)
            }
            VF.SwitchCell {
                objectName: "viewStillOnBattery"; Layout.fillWidth: true; divider: false
                enabled: root.playVideo; glyph: "image"; title: qsTr("Show video stills on battery")
                detail: qsTr("Step through a still frame for each caption segment on battery")
                checked: root.stillOnBattery
                onToggled: checked => root.controller.edit("lockScreen.video.stillOnBattery", checked)
            }
            VF.SwitchCell {
                objectName: "viewMatchDesktopAppearance"; Layout.fillWidth: true; divider: true
                glyph: "moon"; title: qsTr("Match videos to desktop appearance")
                detail: qsTr("Night videos in dark mode, daytime videos in light mode")
                checked: root.controls["lockScreen.matchDesktopAppearance"]?.on ?? false
                onToggled: checked => root.controller.edit("lockScreen.matchDesktopAppearance", checked)
            }
            VF.SettingRow {
                id: chainHeading
                objectName: "fallbackBackgroundRow"
                Layout.fillWidth: true
                divider: false; glyph: "image"; title: qsTr("What the lock shows")
                detail: qsTr("The first step that can show is used. Pick the first picture.")
                error: root.backgroundFacts.error || root.controls.backgroundColor?.error || root.controls["lockScreen.video.enabled"]?.error
                    || root.controls["lockScreen.video.onBattery"]?.error || root.controls["lockScreen.video.stillOnBattery"]?.error
                    || root.controls["lockScreen.matchDesktopAppearance"]?.error || ""
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Accessible.role: Accessible.Grouping
                Accessible.name: qsTr("What the lock shows")
                VF.ChainStep {
                    Layout.fillWidth: true
                    step: "video"; title: qsTr("Video"); glyph: "film"; selectable: false; first: true
                    laneInset: chainHeading.laneInset; laneGap: chainHeading.laneGap; iconWidth: chainHeading.iconWidth
                    showing: root.usesVideoPreview
                    dimmed: root.chain.video === "off" || root.chain.video === "battery"
                    skipped: root.chain.video === "no-clips"
                    lineAfter: !showing
                    thumbnail: root.videoSample.poster ?? ""
                    status: root.chain.video === "battery-stills" ? qsTr("Stills on battery")
                        : showing ? qsTr("Shows now") : root.chain.video === "off" ? qsTr("Off")
                        : root.chain.video === "battery" ? qsTr("Off on battery") : qsTr("No clips downloaded yet")
                }
                Repeater {
                    id: pictureOptions
                    model: root.pictureKinds
                    VF.ChainStep {
                        id: row
                        required property int index
                        required property string modelData
                        readonly property var stateFact: root.chain.steps[index]
                        readonly property int visibleIndex: root.pictureKinds.indexOf(root.chain.picture)
                        Layout.fillWidth: true
                        step: modelData; title: root.pictureTitles[index]
                        glyph: ["film", "monitor", "image", "palette"][index]
                        laneInset: chainHeading.laneInset; laneGap: chainHeading.laneGap; iconWidth: chainHeading.iconWidth
                        selected: root.fallbackMode === modelData
                        tabStop: selected; dimmed: stateFact.state === "not-used"; skipped: stateFact.state === "skipped"
                        showing: stateFact.state === "shows"
                        untilVideo: stateFact.state === "until-video" || stateFact.state === "until-stills"
                        last: index === root.pictureKinds.length - 1
                        lineBefore: !root.usesVideoPreview && index <= visibleIndex
                        lineAfter: !root.usesVideoPreview && index < visibleIndex
                        thumbnail: modelData === "still" ? (root.stillSample.poster ?? "") : root.pictureUrl(modelData)
                        swatch: modelData === "solid" ? root.backgroundColor : "transparent"
                        status: root.stepStatus(stateFact)
                        actionGlyph: modelData === "image" ? "folder" : modelData === "solid" ? "palette" : ""
                        actionLabel: modelData === "image" ? qsTr("Choose image") : qsTr("Change color")
                        onChosen: root.controller.chooseFallbackBackground(modelData)
                        onNavigate: key => root.moveBackgroundChoice(index, key)
                        onActionRequested: reason => {
                            if (row.step === "image") root.controller.chooseImage()
                            else colorDrawer.openFor(root.backgroundColor, root.selectedFixture, reason)
                        }
                    }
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
                                fixture: visible ? root.preview(themeTile.modelData.name) : ({})
                                backgroundColor: root.backgroundColor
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
        visible: root.drawsClock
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
                value: root.idleDuration(root.idleSeconds || root.savedIdleSeconds)
                canDecrement: root.idleTimeout.canDecrease ?? false
                canIncrement: root.idleTimeout.canIncrease ?? false
                onStepped: direction => root.controller.stepIdleTimeout(direction)
            }
            VF.Switch {
                objectName: "lockWhenIdle"
                checked: root.idleSeconds > 0
                Accessible.name: "Lock when idle"
                onToggled: root.controller.edit("idle.timeoutSeconds", checked ? root.savedIdleSeconds : 0)
            }
        }
        VF.SettingRow {
            objectName: "monitorSleepRow"
            Layout.fillWidth: true
            title: qsTr("Turn off monitors while locked")
            glyph: "monitor"
            error: root.controls["lockScreen.monitorSleep.enabled"]?.error || root.monitorTimeout.error || ""
            detail: root.monitorSleep.available ? qsTr("Aerial plays this long, then the monitors sleep") : root.monitorSleep.reason
            contentOpacity: root.monitorSleep.available ? 1 : 0.5
            keepDetailReadable: true
            enabled: root.monitorSleep.available
            Accessible.name: title
            Accessible.description: detail
            VF.Stepper {
                objectName: "monitorSleepTimeout"
                value: root.idleDuration(root.monitorTimeout.value ?? 600)
                canDecrement: root.monitorTimeout.canDecrease ?? false
                canIncrement: root.monitorTimeout.canIncrease ?? false
                onStepped: direction => root.controller.stepMonitorSleep(direction)
            }
            VF.Switch {
                objectName: "monitorSleepEnabled"
                checked: root.monitorSleep.available && (root.controls["lockScreen.monitorSleep.enabled"]?.on ?? false)
                Accessible.name: qsTr("Turn off monitors while locked")
                Accessible.description: root.monitorSleep.reason
                onToggled: root.controller.edit("lockScreen.monitorSleep.enabled", checked)
            }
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
        // The version on disk when the question was asked; only that one is deleted.
        property string themeVersion: ""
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
                    if (!root.controller.removeUserTheme(resetTheme.themeName, resetTheme.themeVersion))
                        root.themeActionMessage = qsTr("Could not reset %1.").arg(resetTheme.themeTitle)
                    resetTheme.close()
                }
            }
        ]
    }
    ViewColorPicker {
        id: colorDrawer
        objectName: "colorDrawer"
        session: root.controller.colorSession
        catalogue: root.catalogue
        recentColors: root.controller.recentColors.colors
    }
}
