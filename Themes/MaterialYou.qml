import QtQuick
import QtQuick.Layouts
import Qt5Compat.GraphicalEffects
import AerialLock.Services
import AerialLock.Lock as LockModule

// MaterialYou (d44) — faithful adaptation of the qylock material-you
// reference (Darkkal44/qylock @ f6561e2, MIT per its metadata; see
// Themes/ATTRIBUTION.md) over Aerial's video: the light variant's
// composition — stacked bold clock + date pill left, QUICK SETTINGS grid
// and the notification-style auth card right — in a lavender/plum tonal
// palette (the user explicitly allowed hue flexibility; layout and shapes
// are the reference's).
//
// Intentional deviations (d44 plan): the video stays visible under a light
// veil so the light composition keeps its contrast; quick-settings tiles
// use context.power and unbacked selectors are absent; the card grows
// when a real PAM message needs wrapping room; native AuthField masking
// ("•" per the reference) instead of a custom editor; no entrance
// animation (input is never delayed). Compact stacking (d44 §9.1): the two
// groups stack vertically on narrow/portrait surfaces.
FocusScope {
    id: root

    required property LockContext context
    LockModule.ClockFontFace {
        id: clockFace
        catalogue: root.context.clock.fontCatalogue
        themeId: "MaterialYou"
        requestedFamily: root.context.clock.fontChoice
    }
    readonly property int authWriterToken: field.writerToken
    property Item backdrop: null

    focus: true

    readonly property real s: Math.max(1, height) / 768

    FontLoader {
        id: gsans
        source: LockModule.ThemeAssets.fontFile("google-sans/GoogleSans-VariableFont_GRAD,opsz,wght.ttf")
    }
    readonly property string uiFont: gsans.name !== "" ? gsans.name : "Roboto, Inter, sans-serif"
    readonly property bool previewFontsReady: clockFace.ready && (gsans.status === FontLoader.Ready || gsans.status === FontLoader.Error)
    readonly property list<Item> detailsOccupied: [clockCol, quickSettingsLabel, powerArea, card]
    readonly property var detailsCenterAnchor: ({item: quickSettingsLabel.visible ? quickSettingsLabel : card,
        widthItem: card, side: "above", align: "center"})
    readonly property var detailsStyle: ({family: uiFont, pixelSize: 13 * s, ink: inkDark,
        overflowFill: cardSurface})

    // Lavender/plum tonal hierarchy mirroring the reference's contrast.
    // d45: when the video background yields a sensed accent color, the
    // whole tonal hierarchy rotates to its hue — lightness relations are
    // preserved (light surfaces stay light, dark inks stay dark), the way
    // Material You's wallpaper monet works (user-approved full re-tint).
    // Unsensed (no video / gray frame / grab failure) → the static
    // lavender palette below, unchanged. errorText is never re-tinted:
    // errors must read as errors.
    readonly property color seed: root.context.video.accent
    readonly property bool seeded: seed.a > 0

    function tone(baseHex) {
        return LockModule.AccentTone.tone(baseHex, seed.hslHue, seed.hslSaturation)
    }

    readonly property color inkDark: seeded ? tone("#35243F") : "#35243F"
    readonly property color inkMid: seeded ? tone("#4E3A5E") : "#4E3A5E"
    readonly property color accentSurface: seeded ? tone("#E9DFF5") : "#E9DFF5"
    readonly property color cardSurface: seeded ? tone("#F4EEF9") : "#F4EEF9"
    readonly property color fieldSurface: seeded ? tone("#E7DCF2") : "#E7DCF2"
    readonly property color muted: seeded ? tone("#9383A6") : "#9383A6"
    readonly property color fieldText: "#2C1F38"
    readonly property color pressedFill: seeded ? tone("#2A1D33") : "#2A1D33"
    readonly property color errorText: "#B83A5E"
    readonly property color userPillSurface: seeded ? tone("#F9F5FC") : "#F9F5FC"

    function focusInput() {
        if (context.power.confirmationRequired) powerArea.focusFirst()
        else field.focusField()
    }

    // Light veil: the light composition keeps its contrast hierarchy over
    // Aerial's (arbitrarily dark) video, which still plays beneath.
    Rectangle {
        anchors.fill: parent
        color: "#F2ECF7"
        opacity: 0.5
    }

    // A single presentation transform fits the actual, message-sized group.
    // Reserve a notice lane on either side of its centered height so its
    // existing center and proportions stay intact, including while hovering.
    Item {
        id: composition
        anchors.centerIn: parent
        width: group.implicitWidth
        height: group.implicitHeight
        scale: Math.max(0, Math.min(1,
            (root.width - 40 * root.s) / Math.max(1, width),
            (root.height - 40 * root.s)
                / Math.max(1, height + 52 * root.s)))
    }

    readonly property bool stacked: width < clockCol.implicitWidth + rightCol.implicitWidth
                                    + 96 * s + 40 * s

    GridLayout {
        id: group
        objectName: "group"
        parent: composition
        anchors.centerIn: parent
        columns: root.stacked ? 1 : 2
        columnSpacing: 96 * root.s
        rowSpacing: 24 * root.s

        // ---- Left: stacked clock + date pill ----
        Column {
            id: clockCol
            objectName: "clockCol"
            spacing: 24 * root.s
            Layout.alignment: Qt.AlignHCenter | Qt.AlignVCenter
            // d45 structural lane: the column's width is a design constant,
            // never rendered text — Google Sans digits are proportional
            // (measured: "00" ≈ 180s at 140s), so a content-sized column
            // let the wall clock move the centered group's geometry.
            Layout.minimumWidth: 190 * root.s
            Layout.preferredWidth: 190 * root.s
            Layout.maximumWidth: 190 * root.s

            Column {
                spacing: -24 * root.s
                anchors.right: parent.right
                width: parent.width
                Text {
                    objectName: "clockHours"
                    anchors.right: parent.right
                    text: root.context.clock.hours
                    textFormat: Text.PlainText
                    font.family: clockFace.family
                    font.pixelSize: 140 * root.s
                    font.weight: clockFace.weight
                    font.styleName: clockFace.styleName
                    font.variableAxes: clockFace.axes
                    color: root.inkDark
                }
                Text {
                    objectName: "clockMinutes"
                    anchors.right: parent.right
                    text: root.context.clock.minutes
                    textFormat: Text.PlainText
                    font.family: clockFace.family
                    font.pixelSize: 140 * root.s
                    font.weight: clockFace.weight
                    font.styleName: clockFace.styleName
                    font.variableAxes: clockFace.axes
                    color: root.inkMid
                }
            }

            Text {
                objectName: "clockMeridiem"
                anchors.right: parent.right
                text: root.context.clock.use12Hour ? root.context.clock.meridiem : ""
                textFormat: Text.PlainText
                visible: text.length > 0
                color: root.inkDark
                font.family: root.uiFont
                font.pixelSize: 15 * root.s
                font.bold: true
            }

            // The pill still sizes to its text, but only WITHIN the lane —
            // clamped and elided so no locale's date string can push the
            // structure.
            Rectangle {
                objectName: "clockDatePill"
                anchors.right: parent.right
                width: Math.min(dateText.implicitWidth + 32 * root.s, parent.width)
                height: 44 * root.s
                radius: 22 * root.s
                color: root.accentSurface
                Text {
                    id: dateText
                    anchors.centerIn: parent
                    width: Math.min(implicitWidth, parent.width - 24 * root.s)
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    text: root.context.clock.longDate.toUpperCase()
                    textFormat: Text.PlainText
                    font.family: root.uiFont
                    font.pixelSize: 11 * root.s
                    font.bold: true
                    font.letterSpacing: 1 * root.s
                    color: root.inkDark
                }
            }
        }

        // ---- Right: quick settings + notification-style auth card ----
        Column {
            id: rightCol
            objectName: "rightCol"
            spacing: 24 * root.s
            Layout.alignment: Qt.AlignHCenter | Qt.AlignVCenter

            Text {
                id: quickSettingsLabel
                text: "QUICK SETTINGS"
                visible: powerArea.visible
                font.family: root.uiFont
                font.pixelSize: 11 * root.s
                font.bold: true
                font.letterSpacing: 1.5 * root.s
                color: root.muted
            }

            LockModule.PowerActionControls {
                id: powerArea
                objectName: "powerArea"
                context: root.context
                width: 376 * root.s
                property int retainedRows: 2
                readonly property int rows: Math.max(1, Math.ceil(availableActions.length / 2))
                height: active ? Math.max(retainedRows * 76 * root.s + (retainedRows - 1) * 16 * root.s, activeState.implicitHeight)
                        : availableActions.length ? rows * 76 * root.s + (rows - 1) * 16 * root.s : 0
                visible: active || availableActions.length > 0
                onActiveChanged: { if (active) retainedRows = rows }
                focusControl: function(index) { activeState.focusControl(index) }
                actions: [
                    {action: "powerOff", label: powerTile.sublabel, name: "powerTile", available: root.context.power.canPowerOff, icon: powerTile.iconSource},
                    {action: "reboot", label: rebootTile.sublabel, name: "rebootTile", available: root.context.power.canReboot, icon: rebootTile.iconSource},
                    {action: "suspend", label: sleepTile.sublabel, name: "sleepTile", available: root.context.power.canSuspend, icon: sleepTile.iconSource}
                ]
            GridLayout {
                id: settingsGrid
                objectName: "settingsGrid"
                anchors.fill: parent
                visible: !powerArea.active
                columns: 2
                columnSpacing: 16 * root.s
                rowSpacing: 16 * root.s

                MyTile {
                    id: powerTile
                    objectName: "powerTile"
                    visible: root.context.power.canPowerOff && root.context.power.enabled
                    label: root.context.labels.powerTitlePower.toUpperCase()
                    sublabel: root.context.labels.powerOff.toUpperCase()
                    Layout.columnSpan: !root.context.power.canReboot && !root.context.power.canSuspend ? 2 : 1
                    Layout.fillWidth: true
                    iconSource: "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='black' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'><path d='M18.36 6.64a9 9 0 1 1-12.73 0'/><line x1='12' y1='2' x2='12' y2='12'/></svg>"
                    onActivated: powerArea.activate("powerOff")
                }
                MyTile {
                    id: rebootTile
                    objectName: "rebootTile"
                    visible: root.context.power.canReboot && root.context.power.enabled
                    label: root.context.labels.powerTitleReboot.toUpperCase()
                    sublabel: root.context.labels.powerReboot.toUpperCase()
                    Layout.columnSpan: !root.context.power.canSuspend && powerArea.availableActions.length % 2 === 1 ? 2 : 1
                    Layout.fillWidth: true
                    iconSource: "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='black' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'><polyline points='23 4 23 10 17 10'/><path d='M20.49 15a9 9 0 1 1-2.12-9.36L23 10'/></svg>"
                    onActivated: powerArea.activate("reboot")
                }
                MyTile {
                    id: sleepTile
                    objectName: "sleepTile"
                    visible: root.context.power.canSuspend && root.context.power.enabled
                    label: root.context.labels.powerTitleSleep.toUpperCase()
                    sublabel: root.context.labels.powerSuspend.toUpperCase()
                    Layout.columnSpan: powerArea.availableActions.length % 2 === 1 ? 2 : 1
                    Layout.fillWidth: true
                    iconSource: "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='black' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'><path d='M21 12.79A9 9 0 1 1 11.21 3 7 7 0 0 0 21 12.79z'/></svg>"
                    onActivated: powerArea.activate("suspend")
                }
            }
                LockModule.PowerActionMaterial {
                    id: activeState
                    anchors.fill: parent
                    visible: powerArea.active
                    unit: root.s
                    compact: powerArea.retainedRows === 1
                    fontFamily: root.uiFont
                    message: powerArea.message
                    controls: powerArea.controls
                    selectedIcon: powerArea.selected.icon || ""
                    actionLabel: powerArea.selected.label
                    confirming: powerArea.confirming
                    waiting: powerArea.waiting
                    failed: powerArea.failed
                    inkDark: root.inkDark
                    inkMid: root.inkMid
                    accentSurface: root.accentSurface
                    cardSurface: root.cardSurface
                    fieldSurface: root.fieldSurface
                    errorText: root.errorText
                    onActivate: function(action) { powerArea.activate(action) }
                    onNavigate: function(direction) { powerArea.navigate(direction) }
                }
            }

            // Notification-style auth card; grows when a real PAM message
            // needs wrapping room rather than clipping instructions.
            Rectangle {
                id: card
                objectName: "card"
                width: 376 * root.s
                height: Math.max(180 * root.s, cardCol.implicitHeight + 40 * root.s)
                radius: 32 * root.s
                color: root.cardSurface
                transform: Translate { id: cardShake }

                Column {
                    id: cardCol
                    objectName: "cardCol"
                    anchors { left: parent.left; right: parent.right; top: parent.top; margins: 20 * root.s }
                    spacing: 12 * root.s

                    Row {
                        width: parent.width
                        spacing: 8 * root.s
                        Item {
                            width: 12 * root.s
                            height: 12 * root.s
                            anchors.verticalCenter: parent.verticalCenter
                            Image {
                                id: lockIcon
                                source: "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='black' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'><rect x='3' y='11' width='18' height='11' rx='2' ry='2'/><path d='M7 11V7a5 5 0 0 1 10 0v4'/></svg>"
                                anchors.fill: parent
                                sourceSize.width: 24 * root.s
                                sourceSize.height: 24 * root.s
                                visible: false
                            }
                            ColorOverlay {
                                anchors.fill: lockIcon
                                source: lockIcon
                                color: root.muted
                            }
                        }
                        Text {
                            text: "SYSTEM UI"
                            font.family: root.uiFont
                            font.pixelSize: 10 * root.s
                            font.bold: true
                            font.letterSpacing: 1 * root.s
                            color: root.muted
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Text {
                            text: "•  now"
                            font.family: root.uiFont
                            font.pixelSize: 10 * root.s
                            color: root.muted
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }

                    LockModule.LockMessage {
                        context: root.context
                        width: parent.width
                        horizontalAlignment: Text.AlignLeft
                        font.family: root.uiFont
                        font.pixelSize: (root.stacked ? 18 : 12) * root.s
                        color: root.inkDark
                    }

                    // Field: 336x52s pill.
                    Rectangle {
                        id: fieldFrame
                        objectName: "fieldFrame"
                        width: parent.width
                        height: 52 * root.s
                        radius: 26 * root.s
                        color: root.fieldSurface
                        border.width: field.hasActiveFocus ? 2 * root.s : 0
                        border.color: root.context.auth.isError ? root.errorText
                            : (field.hasActiveFocus ? root.inkDark : "transparent")
                        Behavior on border.color { ColorAnimation { duration: 150 } }

                        Text {
                            objectName: "slotMessageText"
                            anchors.centerIn: parent
                            width: parent.width - 40 * root.s
                            elide: Text.ElideRight
                            horizontalAlignment: Text.AlignHCenter
                            visible: root.context.auth.input.text.length === 0
                                && statusCaption.idle
                            text: "PASSWORD REQUIRED"
                            textFormat: Text.PlainText
                            font.family: root.uiFont
                            font.pixelSize: 11 * root.s
                            font.bold: true
                            font.letterSpacing: 1.5 * root.s
                            color: root.muted
                        }

                        LockModule.AuthField {
                            id: field
                            objectName: "authField"
                            anchors { fill: parent; leftMargin: 20 * root.s; rightMargin: 20 * root.s }
                            context: root.context
                            textColor: root.fieldText
                            fontFamily: root.uiFont
                            fontPixelSize: 18 * root.s
                            fontLetterSpacing: 6 * root.s
                            horizontalAlignment: TextInput.AlignHCenter
                            maskCharacter: "•"
                        }
                    }

                    LockModule.AuthStatusCaption {
                        id: statusCaption
                        width: parent.width
                        context: root.context
                        idleText: ""
                        fieldFontPixelSize: field.fontPixelSize
                        font.family: root.uiFont
                        normalColor: root.inkMid
                        errorColor: root.errorText
                    }

                    // Working UNLOCK fills the card's bottom row.
                    Row {
                        width: parent.width
                        spacing: 12 * root.s

                        Item {
                            id: unlockPill
                            objectName: "unlockPill"
                            width: parent.width
                            height: 38 * root.s

                            Rectangle {
                                anchors.fill: parent
                                radius: 19 * root.s
                                color: unlockMouse.pressed ? root.pressedFill
                                    : (unlockMouse.containsMouse && !root.context.auth.inProgress ? root.inkMid : root.inkDark)
                                opacity: root.context.auth.inProgress ? 0.55 : 1.0
                                scale: root.context.auth.inProgress ? 1.0
                                    : (unlockMouse.pressed ? 0.95 : (unlockMouse.containsMouse ? 1.02 : 1.0))
                                Behavior on color { ColorAnimation { duration: 150 } }
                                Behavior on scale { NumberAnimation { duration: 150; easing.type: Easing.OutBack } }

                                Row {
                                    anchors.centerIn: parent
                                    spacing: 6 * root.s
                                    Text {
                                        text: "UNLOCK"
                                        font.family: root.uiFont
                                        font.pixelSize: 10 * root.s
                                        font.bold: true
                                        font.letterSpacing: 1.5 * root.s
                                        color: root.accentSurface
                                        anchors.verticalCenter: parent.verticalCenter
                                    }
                                    Text {
                                        text: "➔"
                                        font.family: root.uiFont
                                        font.pixelSize: 11 * root.s
                                        color: root.accentSurface
                                        anchors.verticalCenter: parent.verticalCenter
                                        transform: Translate {
                                            x: unlockMouse.containsMouse && !root.context.auth.inProgress ? 3 * root.s : 0
                                            Behavior on x { NumberAnimation { duration: 150; easing.type: Easing.OutQuad } }
                                        }
                                    }
                                }

                                // MouseArea never takes keyboard focus: a
                                // click cannot steal the editor's focus
                                // mid-composition.
                                MouseArea {
                                    id: unlockMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: root.context.auth.inProgress ? Qt.ArrowCursor : Qt.PointingHandCursor
                                    onClicked: field.submit()
                                }
                                Accessible.role: Accessible.Button
                                Accessible.name: "Unlock"
                            }
                        }
                    }
                }
            }
        }
    }

    // Nonblocking failure feedback: card shake, returns to rest.
    Connections {
        target: root.context.auth
        function onIsErrorChanged() {
            if (root.context.auth.isError)
                cardShakeAnim.start()
        }
    }
    SequentialAnimation {
        id: cardShakeAnim
        NumberAnimation { target: cardShake; property: "x"; to: 15 * root.s; duration: 50 }
        NumberAnimation { target: cardShake; property: "x"; to: -15 * root.s; duration: 50 }
        NumberAnimation { target: cardShake; property: "x"; to: 15 * root.s; duration: 50 }
        NumberAnimation { target: cardShake; property: "x"; to: -15 * root.s; duration: 50 }
        NumberAnimation { target: cardShake; property: "x"; to: 0; duration: 50 }
    }

    // Reference tile styling over the shared intent/focus control.
    component MyTile: LockModule.PowerActionButton {
        id: tileButton
        property string sublabel: ""
        property string iconSource: ""
        implicitWidth: 180 * root.s
        implicitHeight: 76 * root.s
        Layout.preferredWidth: implicitWidth
        Layout.preferredHeight: implicitHeight
        Rectangle {
            anchors.fill: parent
            radius: 38 * root.s
            color: root.accentSurface
            border.width: tileButton.activeFocus ? 2 * root.s : 0
            border.color: root.inkDark
        }

        Row {
            anchors { fill: parent; leftMargin: 16 * root.s; rightMargin: 16 * root.s }
            spacing: 12 * root.s

            Rectangle {
                width: 48 * root.s
                height: 48 * root.s
                radius: 24 * root.s
                color: "#D9C9EB"
                anchors.verticalCenter: parent.verticalCenter
                Image {
                    id: tileIcon
                    source: iconSource
                    anchors.centerIn: parent
                    width: 20 * root.s
                    height: 20 * root.s
                    sourceSize.width: 40 * root.s
                    sourceSize.height: 40 * root.s
                    visible: false
                }
                ColorOverlay {
                    anchors.fill: tileIcon
                    source: tileIcon
                    color: root.inkDark
                }
            }

            Column {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2 * root.s
                Text {
                    text: label
                    textFormat: Text.PlainText
                    font.family: root.uiFont
                    font.pixelSize: 12 * root.s
                    font.bold: true
                    color: root.inkDark
                }
                Text {
                    text: sublabel
                    textFormat: Text.PlainText
                    font.family: root.uiFont
                    font.pixelSize: 9 * root.s
                    color: root.inkMid
                }
            }
        }

    }
}
