import QtQuick
import AerialLock.Services
import "LockEscapePolicy.js" as Escape

// One press/release transaction per key receiver. The editor gets first
// refusal; the surface only handles events that bubble out of its children.
Item {
    id: root

    required property AuthInputState input
    property bool busy: false
    property bool confirming: false
    property bool composing: false
    property bool available: true
    property Item focusOwner: null
    signal displaySleepRequested()

    property bool _escSleepArmed: false
    onFocusOwnerChanged: _escSleepArmed = false
    onAvailableChanged: _escSleepArmed = false
    onBusyChanged: _escSleepArmed = false
    onComposingChanged: _escSleepArmed = false
    onConfirmingChanged: _escSleepArmed = false
    Connections {
        target: root.input
        function onTextChanged() { root.cancel() }
    }

    function cancel() { root._escSleepArmed = false }

    function press(event) {
        if (event.key !== Qt.Key_Escape) {
            root._escSleepArmed = false
            return
        }
        if (event.isAutoRepeat) {
            event.accepted = root._escSleepArmed
            return
        }
        root._escSleepArmed = false
        const action = Escape.escapePressAction({
            composing: root.composing, confirming: root.confirming, busy: root.busy || !root.available,
            isAutoRepeat: event.isAutoRepeat, modifiers: event.modifiers, hasText: root.input.text.length > 0
        })
        if (action === "ignore")
            return
        event.accepted = true
        if (action === "clear")
            root.input.clear()
        else
            root._escSleepArmed = true
    }

    function release(event) {
        if (event.key !== Qt.Key_Escape || event.isAutoRepeat || !root._escSleepArmed)
            return
        const action = Escape.escapeReleaseAction({
            armed: root._escSleepArmed, composing: root.composing, confirming: root.confirming,
            busy: root.busy || !root.available, hasText: root.input.text.length > 0
        })
        root._escSleepArmed = false
        event.accepted = true
        if (action === "sleep")
            root.displaySleepRequested()
    }

    Keys.onPressed: function(event) { root.press(event) }
    Keys.onReleased: function(event) { root.release(event) }
    Keys.onShortcutOverride: function(event) {
        // A focused control may consume its normal key press before it
        // bubbles here (e.g. Space on a power button).
        if (event.key !== Qt.Key_Escape)
            root._escSleepArmed = false
    }
}
