import QtQuick
import AerialLock.Services

// Theme-facing adapter. Editing and synchronization have one implementation,
// shared with the context-free input sinks on other lock surfaces.
AuthEditor {
    required property LockContext context
    input: context.auth.input
    inputBusy: context.auth.inProgress || context.power.interactionActive
    powerConfirmation: context.power.confirmationRequired
    displaySleepAllowed: context.displaySleepAllowed
    responseVisible: context.auth.responseVisible
    maxResponseSize: context.auth.maxResponseSize
    textColor: context.colors.input
    fontPixelSize: context.panel.fontSize
    onSubmitRequested: context.auth.submit()
    onDisplaySleepRequested: context.displaySleepRequested()
}
