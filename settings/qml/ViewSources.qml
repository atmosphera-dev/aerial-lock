pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import AerialLock.Settings
import "Controls" as VF

ViewPage {
    id: root
    required property SettingsController controller
    readonly property SourcesController sources: controller.sources
    readonly property var posters: controller.viewfinder.sourcePosters ?? ({})
    function dropTarget(y: real): string {
        for (let index = 0; index < sourceRows.count; ++index) {
            const row = sourceRows.itemAt(index)
            if (row && y < row.y + row.height / 2) return row.objectName
        }
        return ""
    }

    RowLayout {
        Layout.fillWidth: true
        VF.Readout { Layout.fillWidth: true; text: "Sources"; font.pixelSize: 40 }
        VF.Button { objectName: "viewAddSource"; text: "Add source"; glyph: "plus"; kind: "primary"; enabled: !root.sources.busy; onClicked: root.sources.begin("") }
    }
    VF.Panel {
        Layout.fillWidth: true
        implicitHeight: lanes.implicitHeight + 16
        ColumnLayout {
            id: lanes
            anchors.fill: parent
            anchors.margins: 8
            spacing: 0
            Repeater {
                id: sourceRows
                model: root.sources.rowModel
                Item {
                    id: entry
                    required property int index
                    required property var sourceRow
                    Layout.fillWidth: true
                    Layout.preferredHeight: root.compact ? 80 : 100
                    objectName: sourceRow.id
                    readonly property string glyph: sourceRow.type === "apple" ? "tv" : sourceRow.type === "community" ? "globe" : sourceRow.type === "folder" ? "folder" : "film"
                    readonly property bool fullWidthDetail: root.compact || (sourceRow.problem ?? false)
                    ColumnLayout {
                        id: contents
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 0
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 10
                        VF.Button {
                            id: editButton
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.fillHeight: true
                            enabled: !root.sources.busy
                             kind: "quiet"
                             leftPadding: 0
                            Accessible.name: "Edit " + entry.sourceRow.name
                            onClicked: root.sources.begin(entry.sourceRow.id)
                            contentItem: RowLayout {
                                spacing: 10
                                VF.Readout { text: root.controller.formatNumber(entry.index + 1); color: VF.Viewfinder.ink2; font.pixelSize: 24 }
                                VF.ViewfinderFrame {
                                    Layout.preferredWidth: root.compact ? 62 : 136
                                    Layout.preferredHeight: root.compact ? 40 : 76
                                    source: root.posters[entry.sourceRow.id]?.poster ?? ""
                                    bracketSize: 0
                                    Rectangle {
                                        objectName: "viewSourceKind"
                                        x: 6; y: 6; width: 26; height: 26; radius: 13
                                        color: "#88000000"
                                        VF.Icon { anchors.centerIn: parent; glyph: entry.glyph; size: 15; color: "white" }
                                    }
                                }
                                ColumnLayout {
                                    id: labels
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    VF.Readout { objectName: "viewSourceTitle"; Layout.fillWidth: true; text: entry.sourceRow.name; font.pixelSize: 24 }
                                    VF.Txt {
                                        objectName: "viewSourceEditStatus"
                                        Layout.fillWidth: true
                                        text: entry.sourceRow.editError || (entry.sourceRow.removing ? "Removing (pending)" : entry.sourceRow.pending ? "Pending" : "")
                                        visible: text.length > 0
                                        color: entry.sourceRow.editError ? VF.Viewfinder.rec : VF.Viewfinder.ink2
                                        font.pixelSize: 13
                                    }
                                }
                            }
                        }
                        VF.Button {
                            objectName: "viewSourceRetry"
                            visible: entry.sourceRow.canRetry ?? false
                            enabled: !root.sources.checkReason
                            text: root.compact ? "" : "Retry"; glyph: "rotate-ccw"; small: true
                            Accessible.name: "Retry"
                            onClicked: root.sources.retry(entry.sourceRow.id)
                        }
                        ViewSourceSwitch {
                            objectName: "viewSourceToggle"
                            applied: entry.sourceRow.enabled ?? false
                            enabled: !root.sources.busy
                            Accessible.name: entry.sourceRow.name
                            onToggleRequested: on => root.sources.toggle(entry.sourceRow.id, on)
                        }
                        VF.Button {
                            id: grip
                            objectName: "viewSourceGrip_" + entry.sourceRow.id
                            glyph: "grip-vertical"; small: true; kind: "quiet"
                            dragged: reorder.active
                            Accessible.name: "Reorder " + entry.sourceRow.name
                            // Keep focus while the accepted intent is pending and after the row moves.
                            onActiveFocusChanged: if (activeFocus) root.sources.beginReorder(entry.sourceRow.id)
                            Keys.onUpPressed: if (entry.sourceRow.canMoveUp) root.sources.move(entry.sourceRow.id, -1)
                            Keys.onDownPressed: if (entry.sourceRow.canMoveDown) root.sources.move(entry.sourceRow.id, 1)
                            function finishDrag(commit: bool, scenePosition: point): void {
                                const position = lanes.mapFromItem(null, scenePosition)
                                const target = commit && lanes.contains(position) ? root.dropTarget(position.y) : entry.sourceRow.id
                                root.sources.dropBefore(target)
                            }
                             DragHandler {
                                 id: reorder
                                objectName: "viewSourceDrag"
                                target: null
                                enabled: !root.sources.busy
                                onGrabChanged: (transition, point) => {
                                    if (transition === PointerDevice.GrabExclusive) root.sources.beginReorder(entry.sourceRow.id)
                                    else if (transition === PointerDevice.UngrabExclusive) grip.finishDrag(point.state === EventPoint.Released, point.scenePosition)
                                    else if (transition === PointerDevice.CancelGrabExclusive) grip.finishDrag(false, point.scenePosition)
                                }
                            }
                        }
                        }
                        RowLayout {
                            parent: entry.fullWidthDetail ? contents : labels
                            // Keep the whole status readable on compact rows and beside the Retry action.
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Rectangle { implicitWidth: 7; implicitHeight: 7; radius: 4; color: entry.sourceRow.problem ? VF.Viewfinder.rec : entry.sourceRow.enabled ? VF.Viewfinder.ok : VF.Viewfinder.ink3 }
                            VF.Txt { objectName: "viewSourceDetail"; Layout.fillWidth: true; text: entry.sourceRow.description ?? ""; color: VF.Viewfinder.ink2; font.pixelSize: 13; elide: entry.sourceRow.pathDetail ? Text.ElideMiddle : Text.ElideRight }
                            TapHandler { enabled: entry.fullWidthDetail && !root.sources.busy; onTapped: root.sources.begin(entry.sourceRow.id) }
                        }
                    }
                    Rectangle { anchors.bottom: parent.bottom; anchors.left: parent.left; anchors.right: parent.right; height: 1; color: VF.Viewfinder.line; visible: entry.index + 1 < sourceRows.count }
                }
            }
            VF.Txt { Layout.fillWidth: true; Layout.margins: 12; visible: sourceRows.count === 0; text: "No sources yet. Add a source to get started."; color: VF.Viewfinder.ink2 }
        }
    }
    VF.Txt { Layout.fillWidth: true; text: root.sources.error; color: VF.Viewfinder.rec; visible: text.length > 0 }
    ViewSourceDrawer { objectName: "viewSourceDrawer"; sources: root.sources }
}
