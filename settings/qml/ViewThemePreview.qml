import QtQuick

Item {
    id: root
    property var fixture: ({})
    property var catalogue: []
    property color backgroundColor: "black"
    // The scene is loaded from the verified installed bundle, not this qrc.
    readonly property var loadedScene: scene.item
    readonly property bool ready: loadedScene?.ready ?? false
    readonly property size pixelSize: texture.textureSize
    clip: true
    enabled: false

    function updateScene(): void {
        const url = root.fixture.sceneUrl
        if (!url) { scene.source = ""; return }
        if (scene.source.toString() !== url.toString())
            scene.setSource(url, {fixture: root.fixture, catalogue: root.catalogue,
                backgroundColor: root.backgroundColor, backdropPixels: root.backdropPixels})
        if (loadedScene) {
            loadedScene.fixture = root.fixture
            loadedScene.catalogue = root.catalogue
            loadedScene.backgroundColor = root.backgroundColor
        }
    }
    readonly property int backdropPixels: Math.max(960, pixelSize.width)
    Loader {
        id: scene
        width: 1280; height: 800
        active: root.visible && !!root.fixture.sceneUrl
        onLoaded: root.updateScene()
    }
    ShaderEffectSource {
        id: texture
        objectName: "themePreviewTexture"
        anchors.fill: parent
        sourceItem: scene
        hideSource: true
        visible: root.ready
        // Qt refreshes a live texture when the source scene graph is dirty,
        // including late image/font/layout changes. The page freezes the time
        // input instead of suspending these updates or swapping the renderer.
        live: true
        textureSize: Qt.size(Math.ceil(root.width * root.Screen.devicePixelRatio),
                             Math.ceil(root.height * root.Screen.devicePixelRatio))
    }
    onFixtureChanged: updateScene()
    onCatalogueChanged: if (loadedScene) loadedScene.catalogue = catalogue
    onBackgroundColorChanged: updateScene()
    onBackdropPixelsChanged: if (loadedScene) loadedScene.backdropPixels = backdropPixels
    Component.onCompleted: updateScene()
}
