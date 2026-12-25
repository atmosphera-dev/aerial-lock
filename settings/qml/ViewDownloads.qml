pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import AerialLock.Settings
import "Controls" as VF

ViewPage {
    id: root
    required property SettingsController controller
    readonly property var controls: controller.controls
    readonly property var storage: controller.viewfinder.storage ?? ({})
    readonly property var limit: (compact ? controller.viewfinder.compactStorageLimit : controller.viewfinder.storageLimit) ?? ({})
    readonly property var drive: controller.viewfinder.storageDrive ?? ({})
    readonly property CacheController cache: controller.cache
    readonly property var cleanup: cache.cleanup

    function options(key: string, names: var, customLabel: string): var {
        const choices = controls[key]?.choices ?? []
        const hasCustom = controls[key]?.custom ?? false
        return choices.map((choice, index) => ({token: choice.token,
            label: hasCustom && index === 0 ? customLabel : (names?.[index - (hasCustom ? 1 : 0)] ?? choice.label)}))
    }

    component Section: VF.Panel {
        id: section
        property string title: ""
        default property alias rows: lane.data
        implicitHeight: lane.implicitHeight + 32
        ColumnLayout {
            id: lane
            anchors.fill: parent
            anchors.margins: 16
            spacing: 8
            VF.Readout { Layout.fillWidth: true; text: section.title; font.pixelSize: 26 }
        }
    }

    component OptionDial: ColumnLayout {
        id: option
        required property string setting
        required property string title
        property var names
        property bool showCustomInDial: true
        readonly property var descriptor: root.controls[setting] ?? ({})
        readonly property var projected: root.options(setting, names, descriptor.choices?.[0]?.label ?? "")
        readonly property int offset: !showCustomInDial && descriptor.custom ? 1 : 0
        readonly property var offered: projected.slice(offset)
        spacing: 3
        VF.Txt { Layout.fillWidth: true; text: option.title; weight: Font.DemiBold }
        VF.Dial {
            objectName: option.setting
            Layout.fillWidth: true
            choices: option.offered.map(choice => choice.label)
            currentIndex: (option.descriptor.selected ?? -1) - option.offset
            onSelected: index => root.controller.choose(option.setting, option.offered[index].token)
        }
        VF.Txt { objectName: option.setting + "Custom"; Layout.fillWidth: true; visible: option.offset > 0; text: option.projected[0]?.label ?? ""; color: VF.Viewfinder.ink2 }
        VF.Txt { Layout.fillWidth: true; visible: text.length > 0; text: root.controls[option.setting]?.error ?? ""; color: VF.Viewfinder.rec }
    }

    component PolicyChoices: GridLayout {
        id: policy
        property string prefix: ""
        property var cells: []
        columns: root.compact ? 2 : 3
        columnSpacing: 6
        rowSpacing: 6
        Repeater {
            model: policy.cells
            VF.SwitchCell {
                required property var modelData
                readonly property string key: policy.prefix + modelData[0]
                objectName: key
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                title: modelData[1]
                glyph: modelData[2]
                checked: root.controls[key]?.on ?? false
                onToggled: checked => root.controller.edit(key, checked)
            }
        }
    }

    component CleanupParagraph: VF.Txt {
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.WordWrap
        elide: Text.ElideNone
        maximumLineCount: 2147483647
    }

    VF.Readout { Layout.fillWidth: true; text: "Downloads"; font.pixelSize: 40 }
    Section {
        Layout.fillWidth: true
        title: "When to download"
        VF.SwitchCell {
            objectName: "automatic"
            Layout.fillWidth: true; title: "Automatic downloads"; glyph: "download"; checked: root.controls.automatic?.on ?? false
            onToggled: checked => root.controller.edit("automatic", checked)
        }
        VF.Txt { Layout.fillWidth: true; text: "Connections"; weight: Font.DemiBold }
        PolicyChoices {
            Layout.fillWidth: true
            prefix: "acquisition.automatic.connectionTypes."
            cells: [["ethernet", "Ethernet", "cable"], ["wifi", "Wi-Fi", "wifi"], ["cellular", "Mobile broadband", "signal"],
                ["bluetooth", "Bluetooth", "bluetooth"], ["vpn", "VPN", "lock"], ["other", "Other", "ellipsis"], ["unknown", "Unknown", "circle-alert"]]
        }
        VF.SwitchCell {
            Layout.fillWidth: true; title: "Metered connections"; glyph: "gauge"
            checked: root.controls["acquisition.automatic.allowMetered"]?.on ?? false
            onToggled: checked => root.controller.edit("acquisition.automatic.allowMetered", checked)
        }
        VF.Txt { Layout.fillWidth: true; text: "Power"; weight: Font.DemiBold }
        PolicyChoices {
            Layout.fillWidth: true
            prefix: "acquisition.automatic.power."
            cells: [["ac", "AC power", "plug"], ["battery", "Battery", "battery-medium"], ["unknown", "Unknown", "circle-alert"]]
        }
        VF.Txt { Layout.fillWidth: true; text: root.controller.downloadObservation; color: VF.Viewfinder.ink2; font.pixelSize: 13 }
        OptionDial { Layout.fillWidth: true; title: "Check for new videos"; setting: "acquisition.checkIntervalSeconds"; names: ["1 h", "6 h", "24 h"] }
    }
    Section {
        Layout.fillWidth: true
        title: "Speed and quality"
        VF.Txt { text: "Download speed limit"; weight: Font.DemiBold }
        VF.Ruler {
            readonly property var descriptor: root.controls["acquisition.downloadSpeedLimit"] ?? ({})
            objectName: "viewSpeedLimit"
            label: qsTr("Download speed limit")
            Layout.fillWidth: true
            stops: (descriptor.choices ?? []).map(choice => choice.label)
            value: Math.max(0, descriptor.selected ?? 0)
            onMoved: root.controller.choose("acquisition.downloadSpeedLimit", descriptor.choices[Math.round(value)].token)
        }
        OptionDial {
            Layout.fillWidth: true
            title: "Quality"
            setting: "acquisition.automatic.allowedResolutions"
            names: ["1080p", "1080p and 4K"]
            showCustomInDial: false
        }
    }
    Section {
        Layout.fillWidth: true
        title: "Storage"
        VF.Readout { Layout.fillWidth: true; text: root.storage.usage ?? "Cache usage unavailable" }
        VF.StorageBar {
            Layout.fillWidth: true
            segments: (root.storage.segments ?? []).map(segment => ({fraction: segment.fraction,
                color: segment.kind === "stored" ? VF.Viewfinder.accent : segment.kind === "partial" ? VF.Viewfinder.amber : VF.Viewfinder.ink3}))
        }
        Flow {
            Layout.fillWidth: true; spacing: 12
            Repeater {
                model: root.storage.legend ?? []
                VF.Txt { required property var modelData; text: modelData.label; color: VF.Viewfinder.ink2; font.pixelSize: 13 }
            }
        }
        VF.SettingRow {
            Layout.fillWidth: true
            title: qsTr("Storage limit")
            detail: root.drive.driveFreeText ?? ""
            divider: false
            VF.Button {
                objectName: "viewCustomStorage"
                text: qsTr("Custom..."); small: true
                enabled: root.controller.panel === "settings"
                onClicked: storageDrawer.open()
            }
        }
        VF.Ruler {
            id: storageRuler
            readonly property var presets: root.limit.presets ?? []
            objectName: "viewStorageLimit"
            label: qsTr("Storage limit")
            Layout.fillWidth: true
            stops: presets.map(choice => choice.label).concat(qsTr("Custom"))
            appliedStop: root.limit.selected ?? -1
            enabled: root.controller.panel === "settings"
            onMoved: {
                const index = Math.round(value)
                if (index === presets.length) storageDrawer.open()
                else if (presets[index]) root.controller.choose("cache.maxBytes", presets[index].token)
            }
        }
        VF.Txt { objectName: "viewStorageCustom"; Layout.fillWidth: true; text: root.limit.customText ? qsTr("Custom: %1").arg(root.limit.customText) : ""; visible: text.length > 0; color: VF.Viewfinder.ink }
        VF.SaveError { objectName: "storageLimitSaveError"; text: root.controls["cache.maxBytes"]?.error ?? "" }
        CleanupParagraph { objectName: "storageDriveWarning"; text: root.drive.driveWarning ?? ""; color: VF.Viewfinder.amber }
        OptionDial { Layout.fillWidth: true; title: "Swap in a new video"; setting: "cache.rotationDays"; names: ["Day", "Week", "Month", "Never"] }
        VF.Txt { Layout.fillWidth: true; text: "The least recently played video goes first."; color: VF.Viewfinder.ink2 }
        VF.SettingRow {
            Layout.fillWidth: true
            title: "Free up space"; detail: "Removes downloaded videos. One stays for the lock screen."; divider: false
            VF.Button {
                objectName: "viewPrepareCleanup"
                text: "Clean up"; glyph: "trash-2"; small: true
                enabled: !root.cache.cleanupReason
                onClicked: root.cache.prepareCleanup()
            }
        }
    }
    VF.Drawer {
        id: storageDrawer
        objectName: "viewStorageDrawer"
        title: qsTr("Custom storage limit")
        onOpened: {
            limitField.text = root.limit.wholeGb ?? ""
            limitField.error = ""
        }
        onClosed: storageRuler.finishSelection()
        function applyLimit(): void {
            if (root.controller.setStorageLimitGb(limitField.text)) close()
            else limitField.error = qsTr("Enter a whole number of GB, at least 1.")
        }
        VF.Field {
            id: limitField
            objectName: "customStorageGb"
            Layout.fillWidth: true
            label: qsTr("Storage limit in GB")
            onAccepted: storageDrawer.applyLimit()
            onTextEdited: error = ""
        }
        footer: [
            VF.Button { text: qsTr("Cancel"); onClicked: storageDrawer.close() },
            VF.Button { objectName: "applyStorageLimit"; text: qsTr("Set limit"); kind: "primary"; onClicked: storageDrawer.applyLimit() }
        ]
    }
    VF.Drawer {
        id: cleanupDrawer
        objectName: "viewCleanupDrawer"
        title: "Clean up storage"
        onClosed: root.cache.dismissCleanup()
        Connections {
            target: root.cache
            function onChanged() {
                if (root.cleanup.visible && !cleanupDrawer.visible) cleanupDrawer.open()
                else if (!root.cleanup.visible && cleanupDrawer.visible) cleanupDrawer.close()
            }
        }
        VF.Readout {
            objectName: "viewCleanupHeading"
            Layout.fillWidth: true
            text: root.cleanup.heading ?? (root.cleanup.state === "pending" ? "Checking storage..." : "")
            visible: text.length > 0
            font.pixelSize: 28
        }
        CleanupParagraph {
            objectName: "viewCleanupPolicy"
            text: root.cleanup.policy ?? ""
            color: VF.Viewfinder.ink2
        }
        CleanupParagraph {
            text: root.cleanup.error ?? ""
            color: VF.Viewfinder.rec
        }
        Repeater {
            model: root.cleanup.removed ?? []
            VF.SettingRow {
                required property var modelData
                Layout.fillWidth: true
                title: modelData.name ?? ""
                detail: modelData.size ?? ""
                glyph: "film"
                VF.ViewfinderFrame { implicitWidth: 74; implicitHeight: 42; bracketSize: 0; source: modelData.poster ?? "" }
            }
        }
        footer: [
            VF.Button { objectName: "viewDismissCleanup"; text: root.cleanup.state === "result" ? "Done" : "Cancel"; onClicked: root.cache.dismissCleanup() },
            VF.Button {
                objectName: "viewConfirmCleanup"
                visible: root.cleanup.state === "confirm"
                enabled: root.cleanup.canConfirm
                text: "Clean up now"; kind: "destructive"; glyph: "trash-2"
                onClicked: root.cache.confirmCleanup()
            }
        ]
    }
}
