import QtQuick
import AerialLock.Lock as LockModule

Item {
    id: root
    property var fixture: ({})
    property var catalogue: []
    property Item backdrop: null
    property Item theme: null
    property bool loadBundled: false
    readonly property QtObject context: projection
    readonly property Item loadedTheme: loadBundled ? (bundledLoader.item as Item) : theme

    PreviewContext { id: projection; fixture: root.fixture; catalogue: root.catalogue }

    Item {
        id: themeStage
        anchors.fill: parent

        Loader {
            id: bundledLoader
            anchors.fill: parent
            active: root.loadBundled
            function refresh(): void {
                const url = root.fixture.themeUrl ?? ""
                if (String(source) !== String(url))
                    setSource(url, {context: projection})
            }
        }
    }

    onThemeChanged: if (theme) theme.parent = themeStage
    Binding { target: root.theme; property: "width"; value: themeStage.width; when: root.theme !== null }
    Binding { target: root.theme; property: "height"; value: themeStage.height; when: root.theme !== null }
    Binding {
        target: root.loadedTheme
        property: "backdrop"
        value: root.backdrop
        when: root.loadedTheme !== null && root.loadedTheme.hasOwnProperty("backdrop")
    }
    LockModule.DetailsLayer {
        anchors.fill: parent
        context: projection
        theme: root.loadedTheme
    }

    onFixtureChanged: if (loadBundled) bundledLoader.refresh()
    onLoadBundledChanged: if (loadBundled) bundledLoader.refresh()
    Component.onCompleted: if (loadBundled) bundledLoader.refresh()
}
