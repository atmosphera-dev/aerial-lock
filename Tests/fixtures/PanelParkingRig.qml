import QtQuick
import "../../Services" as Services
import "../../Modules/Lock" as LockModule
import "../../Modules/Lock/PlaybackDemand.js" as PlaybackDemand

// One lock surface as Lock.qml assembles it, without the native lock and
// output types: the real theme host, input sink and details layer, following
// the same decision. Set `power` and `inputSinceOff` as OutputPower would.
Item {
    id: rig

    required property Services.LockContext context
    property string power: "on"
    property bool inputSinceOff: false
    property bool panelPresented: true
    readonly property bool panelWanted: PlaybackDemand.panelPresented({
        power: rig.power,
        inputSinceOff: rig.inputSinceOff,
        settled: themeHost.settled,
        composing: rig.context.auth.input.compositionActive
    })
    onPanelWantedChanged: Qt.callLater(rig.reconcilePresentation)
    readonly property alias sink: sink

    function reconcilePresentation() {
        if (rig.panelPresented === rig.panelWanted)
            return
        rig.panelPresented = rig.panelWanted
        rig.attachPanel()
        themeHost.focusInput()
    }
    function attachPanel() {
        themeHost.attachTo(rig.panelPresented ? surface : null, null)
    }

    function named(objects: var, name: string): var {
        for (let i = 0; i < objects.length; ++i) {
            if (objects[i].objectName === name)
                return objects[i]
        }
        return null
    }

    // "fallback" shows the built-in panel; anything else is a bundled theme.
    function load(filename: string): void {
        rig.attachPanel()
        if (filename === "fallback") {
            themeHost.fallbackPinned = true
            themeHost.allowLoading = true
            return
        }
        named(themeHost.resources, "themeLifecycle").phase = "candidate" // bypass file probing, not the handoff
        themeHost.allowLoading = true
        named(themeHost.children, "themeCandidateLoader").setSource(Qt.resolvedUrl("../../Themes/" + filename), {context: rig.context})
    }

    Binding { target: rig.context; property: "clockActive"; value: rig.panelPresented }

    Item {
        id: surface
        anchors.fill: parent
        LockModule.AuthInputSink {
            id: sink
            panelAttached: rig.panelPresented && themeHost.settled
            input: rig.context.auth.input
            inputBusy: rig.context.auth.inProgress || rig.context.power.interactionActive
            powerConfirmation: rig.context.power.confirmationRequired
            responseVisible: rig.context.auth.responseVisible
            maxResponseSize: rig.context.auth.maxResponseSize
            onSubmitRequested: rig.context.auth.submit()
        }
    }

    LockModule.DetailsLayer {
        anchors.fill: parent
        z: 1
        context: rig.context
        theme: rig.panelPresented ? themeHost.detailsTheme : null
    }

    // A property, not a child: as in the lock, only attachTo() gives it a parent.
    readonly property LockModule.ThemeHost host: LockModule.ThemeHost {
        id: themeHost
        parent: null
        anchors.fill: parent
        visible: parent !== null
        enabled: visible
        focus: visible && themeHost.editorActive
        context: rig.context
        configDir: ""
        effectiveTheme: ""
        localFileUrl: path => { throw new Error("URL conversion is outside the parking fixture") }
        logger: Services.Logger
        promptGraceClock: Timer { interval: 60000 }
    }
}
