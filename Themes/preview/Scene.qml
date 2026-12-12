import QtQuick
import "../../Services" as Services
import AerialLock.Lock as LockModule

Item {
    id: root
    property var fixture: ({})
    property var catalogue: []
    property color backgroundColor: "black"
    property int backdropPixels: 960
    readonly property var loadedTheme: themeLoader.item
    readonly property bool ready: loadedTheme !== null && (loadedTheme.previewFontsReady ?? true) && sceneryReady
    readonly property bool sceneryReady: !scenery.source.toString().length
        || scenery.status === Image.Ready || scenery.status === Image.Error
    enabled: false

    function selection(): string {
        return LockModule.ClockFontLogic.resolve(fixture.clockFonts ?? ({}), fixture.theme ?? "", catalogue)
    }

    Services.LockContext { id: previewContext; _clockTimer.running: false }
    Binding { target: previewContext.clock; property: "animate"; value: false }
    Binding { target: previewContext.clock; property: "now"; value: root.fixture.clock?.now ?? new Date(0) }
    Binding { target: previewContext.clock; property: "use12Hour"; value: root.fixture.clock?.use12Hour ?? false }
    Binding { target: previewContext.clock; property: "hours"; value: root.fixture.clock?.hours ?? "" }
    Binding { target: previewContext.clock; property: "minutes"; value: root.fixture.clock?.minutes ?? "" }
    Binding { target: previewContext.clock; property: "meridiem"; value: root.fixture.clock?.meridiem ?? "" }
    Binding { target: previewContext.clock; property: "timeText"; value: root.fixture.clock?.timeText ?? "" }
    Binding { target: previewContext.clock; property: "longDate"; value: root.fixture.clock?.longDate ?? "" }
    Binding { target: previewContext.clock; property: "weekday"; value: root.fixture.clock?.weekday ?? "" }
    Binding { target: previewContext.clock; property: "fontFamily"; value: root.selection() }
    Binding { target: previewContext.clock; property: "fontCatalogue"; value: root.catalogue }
    Binding { target: previewContext.session; property: "loginName"; value: root.fixture.loginName ?? "Alex" }
    Binding { target: previewContext.power; property: "enabled"; value: root.fixture.powerEnabled ?? false }
    Binding { target: previewContext.power; property: "canReboot"; value: root.fixture.powerEnabled ?? false }
    Binding { target: previewContext.power; property: "canPowerOff"; value: root.fixture.powerEnabled ?? false }
    Binding { target: previewContext.power; property: "canSuspend"; value: root.fixture.powerEnabled ?? false }
    Binding { target: previewContext.video; property: "hasVideo"; value: root.fixture.hasVideo ?? false }
    Binding { target: previewContext.video; property: "name"; value: root.fixture.clipName ?? "" }
    Binding { target: previewContext.video; property: "sourceName"; value: root.fixture.sourceName ?? "" }
    Binding { target: previewContext.details; property: "enabled"; value: root.fixture.details?.enabled ?? true }
    Binding { target: previewContext.details; property: "showName"; value: root.fixture.details?.name?.show ?? true }
    Binding { target: previewContext.details; property: "showCaptions"; value: root.fixture.details?.caption?.show ?? true }
    Binding { target: previewContext.details; property: "showSource"; value: root.fixture.details?.source ?? false }
    Binding { target: previewContext.details; property: "namePosition"; value: root.fixture.details?.name?.position ?? "bottom-left" }
    Binding { target: previewContext.details; property: "captionPosition"; value: root.fixture.details?.caption?.position ?? "bottom-left" }
    Binding { target: previewContext.poi; property: "text"; value: root.fixture.poi?.text ?? "" }

    Rectangle {
        id: backdrop
        anchors.fill: parent
        color: root.backgroundColor
        Image {
            id: scenery
            anchors.fill: parent
            source: root.fixture.backdrop ?? ""
            fillMode: Image.PreserveAspectCrop
            sourceSize.width: root.backdropPixels
        }
    }
    Loader {
        id: themeLoader
        anchors.fill: parent
        function load(): void {
            const url = root.fixture.themeUrl
            if (url && source.toString() !== url.toString())
                setSource(url, {context: previewContext})
        }
    }
    Binding {
        target: themeLoader.item
        property: "backdrop"
        value: backdrop
        when: themeLoader.item !== null && themeLoader.item.hasOwnProperty("backdrop")
    }
    LockModule.DetailsLayer {
        anchors.fill: parent
        context: previewContext
        theme: themeLoader.item
    }
    onFixtureChanged: themeLoader.load()
    Component.onCompleted: themeLoader.load()
}
