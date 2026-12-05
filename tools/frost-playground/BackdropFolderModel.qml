import Qt.labs.folderlistmodel
import "Backdrops.js" as Backdrops

FolderListModel {
    id: root

    required property string kind
    property var titles: null
    property url requestedFolder
    property int _revision: 0
    readonly property var snapshot: root.readRows(root._revision)

    function readRows(revision: int): var {
        return Backdrops.fileEntries(root, root.kind, root.titles, String(root.requestedFolder))
    }

    // Count bindings do not see same-count renames or model resets.
    onDataChanged: ++root._revision
    onModelReset: ++root._revision
    onLayoutChanged: ++root._revision
}
