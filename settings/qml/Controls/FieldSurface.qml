import QtQuick

Rectangle {
    id: surface
    property bool controlEnabled: true
    property bool hasError: false
    property color ink: Viewfinder.ink
    property bool hovered: false
    property bool pressed: false
    property bool focusVisible: false
    property bool ringShown: false

    radius: 9
    color: controlEnabled ? Viewfinder.raised : Viewfinder.disabledFill
    border.width: 1
    border.color: hasError ? (controlEnabled ? Viewfinder.rec : Viewfinder.disabledError)
                          : (controlEnabled ? Viewfinder.line : Viewfinder.disabledLine)
    StateLayer {
        surfaceRadius: surface.radius
        outlineWidth: surface.border.width
        ink: surface.ink
        hovered: surface.hovered
        pressed: surface.pressed
        focusVisible: surface.focusVisible
    }
    FocusRing { shown: surface.ringShown }
}
