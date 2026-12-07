import QtQuick
import QtQuick.Controls as C
import QtQuick.Layouts
import AerialLock.Settings
import "Controls" as VF

VF.Drawer {
    id: root
    required property SourcesController sources
    readonly property var draft: sources.draft
    readonly property bool online: draft.type === "apple" || draft.type === "community"
    signal choosePathRequested()
    parent: C.Overlay.overlay
    title: draft.editing ? "Edit source" : "Add source"
    enabled: !draft.pending
    dismissible: !draft.pending
    interactive: dismissible
    onChoosePathRequested: sources.choosePath()
    onClosed: sources.dismiss()
    Connections {
        target: root.sources
        function onSheetOpenChanged() {
            if (root.sources.sheetOpen) root.open()
            else root.close()
        }
    }
    VF.ChoiceTile {
        objectName: "viewSourceApple"
        Layout.fillWidth: true
        visible: root.sources.appleAvailable && !root.draft.editing
        text: "Apple TV"; detail: "Use the bundled source"; glyph: "tv"
        checked: root.draft.type === "apple"
        enabled: !root.draft.pending
        onClicked: root.sources.field("type", "defaultApple")
    }
    VF.ChoiceTile {
        Layout.fillWidth: true
        text: "Community pack"; detail: "A pack address (URL)"; glyph: "globe"
        checked: root.draft.type === "community"
        enabled: !root.draft.pending
        onClicked: root.sources.field("type", "community")
    }
    VF.ChoiceTile {
        objectName: "viewSourceTypeFolder"
        Layout.fillWidth: true
        text: "Folder"; detail: "Videos from a folder"; glyph: "folder"
        checked: root.draft.type === "folder"
        enabled: !root.draft.pending
        onClicked: root.sources.field("type", "folder")
    }
    VF.ChoiceTile {
        Layout.fillWidth: true
        text: "Video file"; detail: "One video from this device"; glyph: "film"
        checked: root.draft.type === "file"
        enabled: !root.draft.pending
        onClicked: root.sources.field("type", "file")
    }
    VF.Field {
        objectName: "viewSourceName"
        Layout.fillWidth: true
        label: "Name"
        text: root.draft.name ?? ""
        enabled: !root.draft.pending
        onTextEdited: root.sources.field("name", text)
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        VF.Field {
            objectName: "viewSourceAddress"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            label: root.online ? "Pack address" : root.draft.type === "folder" ? "Folder" : "Video file"
            placeholderText: root.online ? "https://" : ""
            text: root.draft.source ?? ""
            enabled: !root.draft.pending
            onTextEdited: root.sources.field("source", text)
        }
        VF.Button {
            objectName: "viewChooseSourcePath"
            Layout.alignment: Qt.AlignBottom
            visible: !root.online
            text: "Choose..."; glyph: "folder"
            enabled: !root.draft.pending
            onClicked: root.choosePathRequested()
        }
    }
    VF.Txt { visible: root.online; text: "Format"; weight: Font.DemiBold }
    VF.Dial {
        objectName: "viewSourceFormat"
        Layout.fillWidth: true
        visible: root.online
        enabled: !root.draft.pending
        Accessible.name: "Format"
        choices: ["Community pack", "Apple TV catalogue"]
        currentIndex: root.draft.type === "apple" ? 1 : 0
        onSelected: index => root.sources.field("type", index === 1 ? "apple" : "community")
    }
    VF.Txt { visible: root.online; text: "Highest quality"; weight: Font.DemiBold }
    VF.Dial {
        objectName: "viewSourceQuality"
        readonly property bool inherited: root.draft.qualityInherited ?? true
        readonly property int currentValue: root.draft.qualityChoices?.[currentIndex]?.value ?? 0
        Layout.fillWidth: true
        visible: root.online
        enabled: !root.draft.pending
        Accessible.name: "Highest quality"
        choices: (root.draft.qualityChoices ?? []).map(entry => entry.label)
        currentIndex: root.draft.qualitySelected ?? 0
        onSelected: index => root.sources.field("maxResolution", root.draft.qualityChoices[index].value)
    }
    VF.Txt { objectName: "viewSourceError"; Layout.fillWidth: true; text: root.draft.error ?? ""; visible: text.length > 0; color: VF.Viewfinder.rec }
    RowLayout {
        Layout.fillWidth: true
        VF.Button {
            visible: root.draft.editing ?? false
            enabled: !root.draft.pending
            kind: "destructive"; small: true; text: "Remove"; glyph: "trash-2"
            onClicked: root.sources.removeDraft()
        }
        Item { Layout.fillWidth: true }
        VF.Button {
            objectName: "viewCancelSource"
            kind: "secondary"; small: true; text: "Cancel"
            onClicked: root.close()
        }
        VF.Button {
            objectName: "viewSaveSource"
            kind: "primary"; small: true
            text: root.draft.pending ? "Saving..." : root.draft.editing ? "Save" : "Add source"
            enabled: !root.draft.pending
            onClicked: root.sources.save()
        }
    }
    VF.Button {
        objectName: "viewCheckSource"
        visible: (root.draft.editing ?? false) && root.online
        text: "Check now"; glyph: "refresh-cw"; small: true
        enabled: !root.sources.checkReason && !root.draft.pending
        onClicked: root.sources.retry(root.draft.id)
    }
}
