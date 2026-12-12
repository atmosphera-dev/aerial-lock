import QtQuick
import AerialLock.Lock as LockModule

Item {
    id: root
    property var fixture: ({})
    property var catalogue: []
    property color backgroundColor: "black"
    property int backdropPixels: 960
    property var previewOwner: null
    readonly property var previewContext: previewOwner?.context ?? fallbackContext
    readonly property var loadedTheme: previewOwner ? previewOwner.item : bundledLoader.item
    readonly property bool ready: loadedTheme !== null && (loadedTheme.previewFontsReady ?? true) && sceneryReady
    readonly property bool sceneryReady: !scenery.source.toString().length
        || scenery.status === Image.Ready || scenery.status === Image.Error
    enabled: false

    PreviewContext { id: fallbackContext; fixture: root.fixture; catalogue: root.catalogue }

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
    Item {
        id: themeStage
        anchors.fill: parent
    }
    Loader {
        id: bundledLoader
        anchors.fill: parent
        active: !root.previewOwner
    }
    function refreshTheme(): void {
        const url = fixture.themeUrl ?? ""
        if (previewOwner)
            previewOwner.load(url, Qt.resolvedUrl("PreviewContext.qml"), themeStage, fixture, catalogue)
        else if (String(bundledLoader.source) !== String(url))
            bundledLoader.setSource(url, {context: fallbackContext})
    }
    Binding {
        target: root.loadedTheme
        property: "backdrop"
        value: backdrop
        when: root.loadedTheme !== null && root.loadedTheme.hasOwnProperty("backdrop")
    }
    LockModule.DetailsLayer {
        anchors.fill: parent
        context: previewContext
        theme: root.loadedTheme
    }
    onFixtureChanged: refreshTheme()
    onCatalogueChanged: refreshTheme()
    onPreviewOwnerChanged: refreshTheme()
    Component.onCompleted: refreshTheme()
}
