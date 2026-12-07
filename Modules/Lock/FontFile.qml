import QtQuick

QtObject {
    id: root
    property url file
    readonly property string name: registered && registered.status === FontLoader.Ready ? registered.name : ""
    readonly property bool ready: !file.toString().length || (!!registered
        && registered.source.toString() === file.toString()
        && (registered.status === FontLoader.Ready || registered.status === FontLoader.Error))
    property FontLoader registered: null
    property Component loader: Component { FontLoader {} }

    function synchronize(): void {
        // Qt reports a failed reply for an in-flight FontLoader whose source
        // is cleared. Give each registration an immutable, non-empty URL.
        if (registered && registered.source.toString() === file.toString()) return
        if (registered) registered.destroy()
        registered = file.toString().length ? loader.createObject(root, {source: file}) as FontLoader : null
    }
    onFileChanged: synchronize()
    Component.onCompleted: synchronize()
}
