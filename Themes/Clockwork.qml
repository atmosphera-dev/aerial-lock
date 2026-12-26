import QtQuick
import GlassQml
import QtQuick.Effects
import AerialLock.Services
import AerialLock.Lock as LockModule

// Clockwork/Orbital (d44) — faithful adaptation of the qylock
// clockwork/orbital reference (Darkkal44/qylock @ f6561e2, GPLv3; see
// Themes/ATTRIBUTION.md) over Aerial's video: the two numbered 60-tick
// scales (minute R=320s, second R=480s) centered at x=40s and cropped by
// the screen edge, rotating so the current value sits at the reading axis;
// the empty reading pill with its divider; the 110s zero-padded hour left
// of it; the date/weekday column right of it; the top-right
// REBOOT/SHUTDOWN strip; and the right-aligned lower-right auth
// group with the borderless star-mask input, WAITING FOR KEY placeholder
// and real ENTER KEY submit.
//
// Intentional deviations (d44 plan): scale targets come from
// context.clock.now (1 Hz) with native Behavior interpolation — never a
// 16 ms wall-clock poll; no windup/sparks/flash sequences (they delayed
// the reference's doLogin); no user menu or fabricated session data;
// working power controls use context.power and username is a plain label; no opaque
// full-screen background paint (video/solid background shows through);
// native AuthField masking/caret instead of the reference's custom editor
// row. Compact stacking (d44 §9.1): on narrow surfaces the reading
// composition (pill-centered) sits above the centered auth column; rings
// crop further at the screen edges, which is intentional.
FocusScope {
    id: root

    required property LockContext context
    readonly property int authWriterToken: field.writerToken
    property Item backdrop: null
    property real numberShadowRadius: 4 // logical pixels
    property real numberShadowOffsetY: 2
    property real numberShadowOpacity: 0.60
    property real clockGlassTint: 0.45
    readonly property bool numberShadowActive: root.numberShadowOpacity > 0
        && root.GraphicsInfo.api !== GraphicsInfo.Software

    focus: true

    readonly property real s: Math.max(1, height) / 768
    readonly property real marginR: 80 * s
    readonly property list<Item> detailsOccupied: [wheelGlass, indicatorPill, hourText, minuteText,
        dateCol, loginPanel, actionsRow]
    readonly property var detailsCenterAnchor: ({item: dateCol, widthItem: dateCol, side: "below", align: "left"})
    readonly property var detailsStyle: ({pixelSize: 14 * s})

    FontLoader {
        id: outfitFont
        source: LockModule.ThemeAssets.fontFile("outfit/Outfit-Black.ttf")
    }
    readonly property string uiFont: outfitFont.name !== "" ? outfitFont.name : "sans-serif"
    readonly property bool previewFontsReady: clockFace.ready && (outfitFont.status === FontLoader.Ready || outfitFont.status === FontLoader.Error)
    LockModule.ClockFontFace {
        id: clockFace
        catalogue: root.context.clock.fontCatalogue
        themeId: "Clockwork"
        requestedFamily: root.context.clock.fontChoice
    }

    // White-based secondary ink keeps a slight hierarchy against the clock.
    readonly property color mainText: "#ffffff"
    readonly property color secondaryText: "#e6ffffff"
    readonly property color pillColor: "#080808"
    readonly property color pillBorder: "#1a1a1a"
    readonly property color pillInnerLine: "#222222"
    readonly property color inputWaitColor: "#888888"
    readonly property color errorColor: "#ff4444"

    function focusInput() {
        if (context.power.confirmationRequired) actionsRow.focusFirst()
        else field.focusField()
    }

    // ---- Scale rotation, ticked from the shared 1 Hz clock ----
    // Revolution counters + per-tick fractions: targets decrease
    // monotonically, wrapping steps them exactly one tick with no extra
    // revolution and no backward spin. The math reads only the counters and
    // the current fraction — never the animated presentation properties
    // (d43's floor-of-animated-value logic spun a full extra revolution per
    // tick under Behavior interpolation; caught in the d44 capture review).
    property real secondTarget: 0
    property real minuteTarget: 0
    property real secondAngle: secondTarget
    property real minuteAngle: minuteTarget
    property real _secRevs: 0
    property real _minRevs: 0
    property real _prevSec: -1
    property real _prevMin: -1
    property real _prevTime: -1
    property bool _snap: false

    // The clock stops while the monitor is off, and resumes with a gap.
    function clockResumed(previous: real, current: real): bool {
        return previous >= 0 && Math.abs(current - previous) > 2000
    }

    function updateScales() {
        var now = root.context.clock.now
        var sec = now.getSeconds() + now.getMilliseconds() / 1000
        var min = now.getMinutes() + now.getSeconds() / 60

        if (clockResumed(_prevTime, now.getTime())) {
            // Jump from any distance, even onto a nearby second.
            _snap = true
            _secRevs = 0
            _minRevs = 0
        } else if (_prevSec >= 0) {
            // Forward wrap across the 59.x -> 0.x boundary only.
            if (sec < _prevSec && _prevSec >= 50 && sec < 10)
                _secRevs += 360
            else if (Math.abs(sec - _prevSec) > 2)
                _snap = true     // clock correction: jump, don't animate
            if (min < _prevMin && _prevMin >= 59 && min < 1)
                _minRevs += 360
        }
        _prevSec = sec
        _prevMin = min
        _prevTime = now.getTime()

        secondTarget = -(_secRevs + (sec / 60) * 360)
        minuteTarget = -(_minRevs + (min / 60) * 360)
        _snap = false
    }

    Connections {
        target: root.context.clock
        function onNowChanged() { root.updateScales() }
    }
    Component.onCompleted: {
        // The initial state IS the time; no startup sweep.
        _snap = true
        root.updateScales()
        _snap = false
    }

    Behavior on secondAngle { NumberAnimation { duration: 300; easing.type: Easing.InOutCubic; } enabled: root.context.clock.animate && !root._snap }
    Behavior on minuteAngle { NumberAnimation { duration: 300; easing.type: Easing.InOutCubic; } enabled: root.context.clock.animate && !root._snap }

    // ---- Reading composition ----
    // Narrow mode (compact stacking, d44 §9.1): the hour+pill group is
    // centered horizontally, the date column moves below the pill, and the
    // auth column centers below; the rings crop further at the screen
    // edges, which is intentional. Wide keeps the reference's left-anchored
    // composition. The trigger is where the date column would leave the
    // surface (reading group right edge 830s plus margin).
    readonly property bool narrowOrbital: root.width < 870 * root.s
    // The intact hour..pill group spans [230s - hourWidth, 600s] of the
    // container; its center and the scale's fixed origin are bound from the
    // REAL hour width, so the group is centered exactly at any narrow width.
    readonly property real hourPillCenter: (230 * s - hourText.width + 600 * s) / 2
    readonly property real narrowScale: narrowOrbital
        ? Math.min(1, (root.width - 40 * root.s) / (370 * root.s + hourText.width))
        : 1

    Item {
        id: clockContainer
        objectName: "clockContainer"
        width: 800 * root.s
        anchors.top: root.narrowOrbital && customMessage.reserved ? actionsRow.bottom : parent.top
        anchors.bottom: root.narrowOrbital && customMessage.reserved ? loginPanel.top : parent.bottom
        clip: root.narrowOrbital && customMessage.reserved
        anchors.left: narrowOrbital ? undefined : parent.left
        anchors.horizontalCenter: narrowOrbital ? parent.horizontalCenter : undefined
        anchors.horizontalCenterOffset: narrowOrbital ? 400 * root.s - root.hourPillCenter : 0
        transform: Scale {
            origin.x: root.hourPillCenter
            origin.y: clockContainer.height / 2
            xScale: root.narrowScale
            yScale: root.narrowScale
        }

        readonly property real cx: 40 * root.s
        readonly property real cy: height * 0.5
        readonly property real minR: 320 * root.s
        readonly property real secR: 480 * root.s
        readonly property rect readingBounds: Qt.rect(indicatorPill.x, indicatorPill.y,
            indicatorPill.width, indicatorPill.height)
        readonly property real wheelExtent: Math.ceil(secR + 16 * root.s)
        readonly property rect wheelBounds: Qt.rect(cx - wheelExtent, cy - wheelExtent,
            wheelExtent * 2, wheelExtent * 2)

        function markOverlapsPill(mark: rect, degrees: real, pill: rect): bool {
            const radians = degrees * Math.PI / 180
            const c = Math.abs(Math.cos(radians))
            const s = Math.abs(Math.sin(radians))
            const halfW = (mark.width * c + mark.height * s) / 2
            const halfH = (mark.width * s + mark.height * c) / 2
            const cx = mark.x + mark.width / 2
            const cy = mark.y + mark.height / 2
            return cx + halfW >= pill.x && cx - halfW <= pill.x + pill.width
                && cy + halfH >= pill.y && cy - halfH <= pill.y + pill.height
        }

        function visibleWheelCrop(viewWidth: real, viewHeight: real, offset: real,
                                  originX: real, scale: real): rect {
            // Invert the narrow-mode transformation. Clip the stationary
            // effect to the viewport, not the two rotating mask textures.
            const left = Math.max(wheelBounds.x, originX + (-offset - originX) / scale)
            const right = Math.min(wheelBounds.x + wheelBounds.width, originX + (viewWidth - offset - originX) / scale)
            const top = Math.max(wheelBounds.y, cy - viewHeight / (2 * scale))
            const bottom = Math.min(wheelBounds.y + wheelBounds.height, cy + viewHeight / (2 * scale))
            return Qt.rect(Math.floor(left), Math.floor(top), Math.max(0, Math.ceil(right) - Math.floor(left)),
                Math.max(0, Math.ceil(bottom) - Math.floor(top)))
        }

        // Glass samples only the host's scenery, not either scale layer.
        GlassSurface {
            id: indicatorPill
            objectName: "readingPill"
            z: 1
            x: clockContainer.cx + 230 * root.s
            anchors.verticalCenter: parent.verticalCenter
            width: 330 * root.s
            height: 90 * root.s
            radius: 45 * root.s
            backdrop: root.backdrop
            Glass.adaptiveMode: Glass.Off
            Rectangle {
                x: 170 * root.s
                anchors.verticalCenter: parent.verticalCenter
                width: 1 * root.s
                height: 35 * root.s
                color: Qt.rgba(1, 1, 1, 0.22)
            }
        }

        // One stationary material samples the live scenery through the two
        // rotating wheel textures. Stack the whole pass above the pill when
        // the wheel envelope reaches it; no mark is reparented mid-rotation.
        GlassSurface {
            id: wheelGlass
            objectName: "wheelGlass"
            readonly property rect bounds: clockContainer.visibleWheelCrop(root.width, root.height,
                clockContainer.x, root.hourPillCenter, root.narrowScale)
            x: bounds.x
            y: bounds.y
            width: bounds.width
            height: bounds.height
            z: clockContainer.markOverlapsPill(clockContainer.wheelBounds, 0, clockContainer.readingBounds)
                ? 10 : 0
            backdrop: root.backdrop
            Glass.tintColor: root.mainText
            Glass.tintOpacity: root.clockGlassTint
            Glass.dropShadow: true
            Glass.shadowRadius: Math.round(root.numberShadowRadius)
            Glass.shadowOffsetY: Math.round(root.numberShadowOffsetY)
            Glass.shadowOpacity: root.numberShadowOpacity

            maskItem: Item {
                id: wheelMasks
                readonly property point wheelCenter: Qt.point(clockContainer.cx - wheelGlass.x,
                    clockContainer.cy - wheelGlass.y)
                ScaleRing {
                    objectName: "minuteScale"
                    rotation: root.minuteAngle
                    radius: clockContainer.minR
                    labelRadius: clockContainer.minR - 35 * root.s
                    majorW: 2 * root.s; majorH: 18 * root.s
                    minorW: 1 * root.s; minorH: 10 * root.s
                    labelSize: 22 * root.s
                    center: wheelMasks.wheelCenter
                    captureMask: wheelGlass.materialActive
                    ink: wheelGlass.contentColor
                    labelFamily: root.uiFont
                }
                ScaleRing {
                    objectName: "secondScale"
                    rotation: root.secondAngle
                    radius: clockContainer.secR
                    labelRadius: clockContainer.secR - 30 * root.s
                    majorW: 1.5 * root.s; majorH: 13 * root.s
                    minorW: 1 * root.s; minorH: 8 * root.s
                    labelSize: 16 * root.s
                    center: wheelMasks.wheelCenter
                    captureMask: wheelGlass.materialActive
                    ink: wheelGlass.contentColor
                    labelFamily: root.uiFont
                }
            }
        }

        // Hour, left of the pill.
        ClockGlassText {
            id: hourText
            objectName: "hourText"
            anchors.right: indicatorPill.left
            anchors.rightMargin: 40 * root.s
            anchors.verticalCenter: parent.verticalCenter
            text: root.context.clock.hours
            font.pixelSize: Math.trunc(110 * root.s)
            font.family: clockFace.family
            font.weight: clockFace.weight
            font.styleName: clockFace.styleName
            font.variableAxes: clockFace.axes
        }

        ClockShadowText {
            id: minuteText
            objectName: "clockMinutes"
            anchors.top: hourText.bottom
            anchors.horizontalCenter: hourText.horizontalCenter
            text: root.context.clock.minutes + (root.context.clock.meridiem ? " " + root.context.clock.meridiem : "")
            font.family: clockFace.family
            font.pixelSize: Math.round(18 * root.s)
            font.weight: clockFace.weight
            font.styleName: clockFace.styleName
            font.variableAxes: clockFace.axes
            color: root.secondaryText
        }

        // Date / weekday, right of the pill (below it in narrow mode).
        Column {
            id: dateCol
            objectName: "dateColumn"
            anchors.left: indicatorPill.right
            anchors.leftMargin: 110 * root.s
            anchors.verticalCenter: parent.verticalCenter
            spacing: 5 * root.s
            Item { width: 1; height: root.narrowOrbital ? 24 * root.s : 0 }
            ClockShadowText {
                objectName: "clockDate"
                text: root.context.clock.monthDay.toUpperCase()
                textFormat: Text.PlainText
                font.family: root.uiFont
                font.pixelSize: 13 * root.s
                font.letterSpacing: 4 * root.s
                color: root.secondaryText
            }
            ClockGlassText {
                objectName: "clockWeekday"
                text: root.context.clock.weekday.toUpperCase()
                font.pixelSize: Math.trunc(18 * root.s)
                font.letterSpacing: 8 * root.s
            }
        }

        states: State {
            name: "narrow"
            when: root.narrowOrbital
            AnchorChanges {
                target: dateCol
                anchors.left: undefined
                anchors.verticalCenter: undefined
                anchors.horizontalCenter: indicatorPill.horizontalCenter
                anchors.top: indicatorPill.bottom
            }
        }
    }

    LockModule.PowerActionControls {
        id: actionsRow
        objectName: "actionsRow"
        context: root.context
        anchors.right: parent.right
        anchors.rightMargin: root.marginR
        anchors.top: parent.top
        anchors.topMargin: 50 * root.s
        actions: [
            {action: "reboot", label: root.context.labels.powerTitleReboot, name: "rebootAction", available: root.context.power.canReboot},
            {action: "powerOff", label: root.context.labels.powerTitleShutdown, name: "shutdownAction", available: root.context.power.canPowerOff}
        ]
        visible: active || controls.length > 0
        width: Math.min(root.width - 2 * root.marginR, Math.max(actionButtons.implicitWidth, powerMessage.implicitWidth))
        height: Math.max(15 * root.s, actionButtons.height) + (powerMessage.visible ? powerMessage.implicitHeight + 12 * root.s : 0)
        focusControl: function(index) {
            var item = actionRepeater.itemAt(index)
            if (item) item.forceActiveFocus(Qt.TabFocusReason)
        }
        Row {
            id: actionButtons
            anchors.top: parent.top
            anchors.right: parent.right
            spacing: 25 * root.s
            Repeater {
                id: actionRepeater
                model: actionsRow.controls
                Row {
                    required property var modelData
                    required property int index
                    spacing: 25 * root.s
                    function focusControl() { control.focusControl() }
                    onActiveFocusChanged: { if (activeFocus) control.focusControl() }
                    Rectangle {
                        objectName: "powerSeparator"
                        width: 1 * root.s; height: 10 * root.s
                        color: root.pillBorder
                        anchors.verticalCenter: parent.verticalCenter
                        visible: index > 0
                    }
                    CwAction {
                        id: control
                        objectName: modelData.name
                        label: modelData.label
                        trapNavigation: actionsRow.confirming
                        onActivated: actionsRow.activate(modelData.action)
                        onNavigate: function(direction) { actionsRow.navigate(direction) }
                    }
                }
            }
        }
        ClockShadowText {
            id: powerMessage
            objectName: "powerMessage"
            anchors.right: parent.right
            anchors.top: actionButtons.bottom
            anchors.topMargin: 12 * root.s
            width: parent.width
            visible: text.length > 0
            text: actionsRow.waiting ? actionsRow.message.toUpperCase() : actionsRow.message
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignRight
            font.family: root.uiFont
            font.pixelSize: 10 * root.s
            font.letterSpacing: (actionsRow.waiting ? 3 : 2) * root.s
            color: actionsRow.failed ? root.errorColor : actionsRow.waiting ? root.mainText : root.secondaryText
        }
    }

    // ---- Lower-right auth group ----
    Column {
        id: loginPanel
        objectName: "authColumn"
        anchors.right: narrowOrbital ? undefined : parent.right
        anchors.rightMargin: narrowOrbital ? 0 : root.marginR
        anchors.horizontalCenter: narrowOrbital ? parent.horizontalCenter : undefined
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 80 * root.s
        width: Math.min(350 * root.s, root.width - 40 * root.s)
        spacing: 8 * root.s

        transform: Translate { id: shakeShift }

        LockModule.LockMessage {
            id: customMessage
            context: root.context
            width: parent.width
            horizontalAlignment: Text.AlignRight
            font.family: root.uiFont
            font.pixelSize: Math.max(12, 13 * root.s)
            color: root.secondaryText
            layer.enabled: root.numberShadowActive
            layer.effect: ClockShadow {}
        }

        // Plain login name, not a selector.
        Item {
            objectName: "loginName"
            width: parent.width
            height: 32 * root.s
            ClockShadowText {
                id: userNameDisp
                objectName: "userName"
                anchors.right: parent.right
                text: root.context.session.loginName.toUpperCase()
                textFormat: Text.PlainText
                font.family: root.uiFont
                font.pixelSize: 18 * root.s
                font.weight: Font.Bold
                font.letterSpacing: 8 * root.s
                color: root.secondaryText
            }
        }

        // Borderless star-mask input, right-aligned, needle caret.
        Item {
            id: inputRow
            objectName: "inputRow"
            width: parent.width
            height: 30 * root.s

            Text {
                objectName: "waitingForKey"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: root.context.auth.input.text.length === 0 && statusCaption.idle
                text: "WAITING FOR KEY"
                font.family: root.uiFont
                font.pixelSize: 10 * root.s
                font.letterSpacing: 4 * root.s
                color: root.inputWaitColor
                style: Text.Raised
                styleColor: "#80000000"
                opacity: 0.4
                Behavior on opacity { NumberAnimation { duration: 400; easing.type: Easing.InOutSine } }
            }

            LockModule.AuthField {
                id: field
                objectName: "authField"
                anchors.fill: parent
                context: root.context
                textColor: root.secondaryText
                layer.enabled: root.numberShadowActive
                layer.effect: ClockShadow {}
                fontFamily: root.uiFont
                fontPixelSize: 14 * root.s
                fontLetterSpacing: 10 * root.s
                horizontalAlignment: TextInput.AlignRight
                maskCharacter: "✦"
                cursorDelegate: Component {
                    Rectangle {
                        id: caret
                        width: 1.5 * root.s
                        height: 12 * root.s
                        color: root.mainText
                        SequentialAnimation on opacity {
                            loops: Animation.Infinite
                            running: caret.visible
                            NumberAnimation { to: 0.1; duration: 450 }
                            NumberAnimation { to: 1.0; duration: 450 }
                        }
                    }
                }
            }
        }

        // ENTER KEY — the real submit control.
        Item {
            id: enterKey
            objectName: "enterKey"
            width: parent.width
            height: 40 * root.s

            ClockShadowText {
                id: loginBtn
                objectName: "enterKeyText"
                anchors.right: parent.right
                anchors.rightMargin: btnMa.containsMouse && root.context.auth.input.text.length > 0
                                     && !root.context.auth.inProgress ? 25 * root.s : 0
                text: "ENTER KEY"
                font.family: root.uiFont
                font.pixelSize: 11 * root.s
                font.letterSpacing: 4 * root.s
                font.weight: Font.Bold
                color: btnMa.containsMouse && !root.context.auth.inProgress ? root.mainText : root.secondaryText
                Behavior on color { ColorAnimation { duration: 200 } }
                Behavior on anchors.rightMargin { NumberAnimation { duration: 250; easing.type: Easing.OutCubic } }
                opacity: root.context.auth.input.text.length > 0 && !root.context.auth.inProgress ? 1.0 : 0
                Behavior on opacity { NumberAnimation { duration: 200 } }
            }
            Text {
                text: "✦"
                anchors.left: loginBtn.right
                anchors.leftMargin: 8 * root.s
                anchors.verticalCenter: loginBtn.verticalCenter
                color: root.mainText
                opacity: btnMa.containsMouse && root.context.auth.input.text.length > 0
                         && !root.context.auth.inProgress ? 1.0 : 0
                font.pixelSize: 10 * root.s
                Behavior on opacity { NumberAnimation { duration: 200 } }
            }
            MouseArea {
                id: btnMa
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: root.context.auth.inProgress ? Qt.ArrowCursor : Qt.PointingHandCursor
                onClicked: field.submit()
            }
            Accessible.role: Accessible.Button
            Accessible.name: "Unlock"
        }

        // Status row: real PAM prompts/errors, right-aligned, wrapping.
        LockModule.AuthStatusCaption {
            id: statusCaption
            width: parent.width
            minimumHeight: 15 * root.s
            verticalAlignment: Text.AlignBottom
            horizontalAlignment: Text.AlignRight
            context: root.context
            idleText: ""
            fieldFontPixelSize: field.fontPixelSize
            normalColor: root.secondaryText
            errorColor: root.errorColor
            font.family: root.uiFont
            layer.enabled: root.numberShadowActive
            layer.effect: ClockShadow {}
        }
    }

    // Presentation-only failure motion, independent of the active anchors.
    Connections {
        target: root.context.auth
        function onIsErrorChanged() {
            if (root.context.auth.isError)
                shake.start()
        }
    }
    SequentialAnimation {
        id: shake
        NumberAnimation { target: shakeShift; property: "x"; from: 0; to: -10 * root.s; duration: 50; easing.type: Easing.InOutSine }
        NumberAnimation { target: shakeShift; property: "x"; to: 10 * root.s; duration: 50; easing.type: Easing.InOutSine }
        NumberAnimation { target: shakeShift; property: "x"; to: 0; duration: 50; easing.type: Easing.InOutSine }
    }

    // Cache the static wheel once at output DPR. The angle belongs to its
    // layer transform; only resize/font changes repaint the mark delegates.
    component ScaleRing: Item {
        id: ring
        required property real radius
        required property real labelRadius
        required property real majorW
        required property real majorH
        required property real minorW
        required property real minorH
        required property real labelSize
        required property point center
        required property color ink
        required property string labelFamily
        required property bool captureMask
        readonly property real extent: Math.ceil(radius + majorH)
        x: center.x - extent
        y: center.y - extent
        width: extent * 2
        height: width
        transformOrigin: Item.Center
        layer.enabled: captureMask
        layer.smooth: true

        Repeater {
            model: 60
            delegate: Item {
                id: tick
                required property int index
                readonly property bool isMajor: index % 5 === 0
                readonly property real degrees: index * 6
                readonly property real radians: degrees * Math.PI / 180
                Rectangle {
                    objectName: ring.objectName + "Tick" + tick.index
                    x: ring.extent + ring.radius * Math.cos(tick.radians) - width / 2
                    y: ring.extent + ring.radius * Math.sin(tick.radians) - height / 2
                    width: tick.isMajor ? ring.majorW : ring.minorW
                    height: tick.isMajor ? ring.majorH : ring.minorH
                    color: ring.ink
                    rotation: tick.degrees + 90
                    antialiasing: true
                    transformOrigin: Item.Center
                }
                Text {
                    visible: tick.isMajor
                    objectName: ring.objectName + "Label" + tick.index
                    x: ring.extent + ring.labelRadius * Math.cos(tick.radians) - width / 2
                    y: ring.extent + ring.labelRadius * Math.sin(tick.radians) - height / 2
                    text: String(tick.index).padStart(2, '0')
                    textFormat: Text.PlainText
                    font.family: ring.labelFamily
                    font.pixelSize: ring.labelSize
                    color: ring.ink
                    renderType: Text.CurveRendering
                    rotation: tick.degrees
                    transformOrigin: Item.Center
                    antialiasing: true
                }
            }
        }
    }

    component ClockShadow: MultiEffect {
        objectName: "clockShadow"
        shadowEnabled: true
        shadowColor: "black"
        blurMax: 16
        shadowBlur: root.numberShadowRadius / blurMax
        shadowVerticalOffset: root.numberShadowOffsetY
        shadowOpacity: root.numberShadowOpacity
    }

    component ClockShadowText: Text {
        layer.enabled: root.numberShadowActive
        layer.effect: ClockShadow {}
    }

    component ClockGlassText: GlassText {
        backdrop: root.backdrop
        font.family: root.uiFont
        Glass.tintColor: root.mainText
        Glass.tintOpacity: root.clockGlassTint
        Glass.dropShadow: true
        Glass.shadowRadius: Math.round(root.numberShadowRadius)
        Glass.shadowOffsetY: Math.round(root.numberShadowOffsetY)
        Glass.shadowOpacity: root.numberShadowOpacity
        z: 2
    }

    // Reference strip styling over the common intent/focus control.
    component CwAction: LockModule.PowerActionButton {
        id: actionButton
        width: actTxt.width + 20 * root.s
        height: 15 * root.s
        ClockShadowText {
            id: actTxt
            anchors.right: parent.right
            anchors.rightMargin: actionButton.activeFocus || actionButton.hovered ? 15 * root.s : 0
            text: label.toUpperCase()
            textFormat: Text.PlainText
            color: actionButton.activeFocus || actionButton.hovered ? root.mainText : root.secondaryText
            font.family: root.uiFont
            font.pixelSize: 10 * root.s
            font.letterSpacing: 3 * root.s
        }
        Image {
            anchors.left: actTxt.right
            anchors.leftMargin: 4 * root.s
            anchors.verticalCenter: actTxt.verticalCenter
            width: 8 * root.s; height: width
            sourceSize.width: width * 2; sourceSize.height: height * 2
            source: "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 8 8'><path d='M4 0C4.35 2.6 5.4 3.65 8 4 5.4 4.35 4.35 5.4 4 8 3.65 5.4 2.6 4.35 0 4 2.6 3.65 3.65 2.6 4 0Z' fill='white'/></svg>"
            visible: actionButton.activeFocus || actionButton.hovered
        }
    }
}
