import QtQuick
import QtTest
import ".." as Playground

TestCase {
    id: test
    name: "BackdropFolderModel"

    Playground.BackdropFolderModel {
        id: model
        kind: "image"
        folder: Qt.resolvedUrl("..")
        nameFilters: ["*.svg"]
        showDirs: false
    }

    function test_sameCountDataChangeRefreshesSnapshot() {
        tryCompare(model, "count", 1)
        const before = model.snapshot
        compare(before[0].name, "chevron")
        const row = model.index(0, 0)
        model.dataChanged(row, row, [])
        compare(model.count, 1)
        verify(model.snapshot !== before)
        compare(model.snapshot[0].key, before[0].key)
    }
}
