import QtQuick
import QtQuick.Effects

// Drawn art shipped with the app (no download needed): the planet horizon
// from the Aerial logo, as vector shapes. dark = night orbit, light = dawn.
Item {
    id: art
    property bool dark: Viewfinder.dark
    property color accent: Viewfinder.desktopAccent
    property real horizon: 0.62          // horizon height as a fraction of the item
    property bool clouds: true
    clip: true

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0; color: art.dark ? "#060a22" : "#9fc8f2" }
            GradientStop { position: art.horizon; color: art.dark ? "#1b2370" : "#f3e6f2" }
            GradientStop { position: 1; color: art.dark ? "#0b1238" : "#cfdcf4" }
        }
    }
    // stars (deterministic)
    Repeater {
        model: art.dark ? 46 : 0
        Rectangle {
            readonly property real rx: ((index * 7919) % 997) / 997
            readonly property real ry: ((index * 104729) % 991) / 991
            x: rx * art.width
            y: ry * art.height * art.horizon * 0.9
            width: index % 7 === 0 ? 3 : 2
            height: width
            radius: width / 2
            color: "white"
            opacity: 0.35 + (index % 5) * 0.12
        }
    }
    // atmosphere glow, blurred
    Item {
        id: glowSrc
        anchors.fill: parent
        visible: false
        Rectangle {
            width: art.width * 2.6
            height: width
            radius: width / 2
            x: (art.width - width) / 2
            y: art.height * art.horizon
            color: "transparent"
            border.width: Math.max(10, art.height * 0.05)
            border.color: art.dark ? Qt.lighter(art.accent, 1.1) : "#ffd2a8"
        }
    }
    MultiEffect {
        anchors.fill: parent
        source: glowSrc
        blurEnabled: true
        blur: 1.0
        blurMax: 64
        brightness: 0.25
        opacity: art.dark ? 0.95 : 0.9
    }
    // the planet
    Rectangle {
        id: planet
        width: art.width * 2.6
        height: width
        radius: width / 2
        x: (art.width - width) / 2
        y: art.height * art.horizon
        gradient: Gradient {
            GradientStop { position: 0; color: art.dark ? "#1f4fb0" : "#7fb2e8" }
            GradientStop { position: 0.06; color: art.dark ? "#10275f" : "#5a8fd0" }
            GradientStop { position: 0.2; color: art.dark ? "#081537" : "#3f6fb3" }
        }
        border.width: 2
        border.color: art.dark ? Qt.lighter(art.accent, 1.3) : "#fff4e6"
    }
    // clouds
    component Cloud: Item {
        property real s: 1
        property real a: 1
        width: 220 * s
        height: 60 * s
        opacity: a
        Rectangle { x: 0; y: 28 * parent.s; width: 220 * parent.s; height: 30 * parent.s; radius: height / 2; color: art.dark ? "#e9eefc" : "#ffffff" }
        Rectangle { x: 26 * parent.s; y: 10 * parent.s; width: 70 * parent.s; height: 46 * parent.s; radius: height / 2; color: art.dark ? "#eef2fd" : "#ffffff" }
        Rectangle { x: 80 * parent.s; y: 0; width: 86 * parent.s; height: 56 * parent.s; radius: height / 2; color: art.dark ? "#f4f6fe" : "#ffffff" }
        Rectangle { x: 18 * parent.s; y: 52 * parent.s; width: 190 * parent.s; height: 10 * parent.s; radius: 5 * parent.s; color: art.dark ? "#0a1a44" : "#9fb6dd"; opacity: 0.5 }
    }
    Cloud { visible: art.clouds; s: art.width / 1100; a: 0.92; x: art.width * 0.06; y: art.height * (art.horizon + 0.14) }
    Cloud { visible: art.clouds; s: art.width / 1500; a: 0.85; x: art.width * 0.62; y: art.height * (art.horizon + 0.08) }
    Cloud { visible: art.clouds; s: art.width / 900; a: 0.95; x: art.width * 0.48; y: art.height * (art.horizon + 0.24) }
    Cloud { visible: art.clouds; s: art.width / 2000; a: 0.7; x: art.width * 0.30; y: art.height * (art.horizon + 0.05) }
}
