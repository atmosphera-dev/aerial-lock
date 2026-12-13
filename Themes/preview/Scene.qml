import QtQuick

Item {
    id: root
    property var fixture: ({})
    property var catalogue: []
    property color backgroundColor: "black"
    property int backdropPixels: 960
    property var previewOwner: null
    readonly property var loadedTheme: previewOwner ? previewOwner.item : (fallback.item as PreviewContents)?.loadedTheme ?? null
    readonly property bool ready: loadedTheme !== null && (loadedTheme.previewFontsReady ?? true) && sceneryReady
    readonly property bool sceneryReady: !scenery.source.toString().length
        || scenery.status === Image.Ready || scenery.status === Image.Error
    enabled: false

    Rectangle {
        id: background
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
        id: fallback
        anchors.fill: parent
        active: !root.previewOwner
        sourceComponent: PreviewContents {
            fixture: root.fixture
            catalogue: root.catalogue
            backdrop: background
            loadBundled: true
        }
    }
    function refreshTheme(): void {
        const url = fixture.themeUrl ?? ""
        if (previewOwner)
            previewOwner.load(url, Qt.resolvedUrl("PreviewContents.qml"), themeStage, background, fixture, catalogue)
    }
    onFixtureChanged: refreshTheme()
    onCatalogueChanged: refreshTheme()
    onPreviewOwnerChanged: refreshTheme()
    Component.onCompleted: refreshTheme()
}
