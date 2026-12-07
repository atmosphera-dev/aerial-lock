import QtQuick
import QtQuick.Layouts
import AerialLock.Settings
import "Controls" as VF

ViewPage {
    id: root
    required property SettingsController controller
    readonly property var facts: controller.about
    readonly property bool configurationBlocked: controller.panel === "diagnostic"
    VF.ViewfinderFrame {
        Layout.fillWidth: true
        Layout.preferredHeight: root.compact ? 180 : 250
        ColumnLayout {
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: 6
            VF.Panel {
                objectName: "aboutSubtitleSurface"
                color: VF.Viewfinder.panel
                radius: 6
                implicitWidth: subtitle.implicitWidth + 16
                implicitHeight: subtitle.implicitHeight + 8
                VF.Txt {
                    id: subtitle
                    objectName: "aboutSubtitle"
                    anchors.centerIn: parent
                    color: VF.Viewfinder.ink2
                    text: "Aerial films on your lock screen"
                    font.pixelSize: 13
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Image { objectName: "aboutIcon"; Layout.preferredWidth: 54; Layout.preferredHeight: 54; source: "../assets/icons/128.png"; fillMode: Image.PreserveAspectFit }
                VF.Readout {
                    objectName: "aboutRelease"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: root.facts.releaseNumber ? "Aerial " + root.facts.releaseNumber : "Aerial"
                    font.pixelSize: root.compact ? 44 : 64
                    minimumPixelSize: 16
                    fontSizeMode: Text.HorizontalFit
                    color: "white"
                }
            }
        }
    }
    VF.Panel {
        Layout.fillWidth: true
        implicitHeight: aboutRows.implicitHeight + 16
        ColumnLayout {
            id: aboutRows
            anchors.fill: parent
            anchors.margins: 8
            spacing: 0
            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: 16
                visible: root.configurationBlocked
                VF.Readout { text: "Settings need attention" }
                Text {
                    objectName: "aboutConfigurationDiagnostic"
                    Layout.fillWidth: true
                    text: root.configurationBlocked ? root.controller.diagnostic : ""
                    textFormat: Text.PlainText
                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    color: VF.Viewfinder.ink
                    font.family: VF.Viewfinder.bodyFamily
                    font.pixelSize: 15
                }
            }
            VF.SettingRow {
                Layout.fillWidth: true
                title: "Video folder"; detail: root.facts.errors?.cache || root.facts.cache || "Path unavailable"; glyph: "folder"
                VF.Button { objectName: "about-cache"; text: "Open"; glyph: "external-link"; small: true; enabled: !!root.facts.cache; onClicked: root.controller.openAboutTarget("cache") }
            }
            VF.SettingRow {
                Layout.fillWidth: true
                title: "Project page"; detail: root.facts.errors?.feedback || "Source code, help and release notes on GitHub"; glyph: "globe"; divider: false
                VF.Button { text: "Provide feedback"; glyph: "external-link"; small: true; onClicked: root.controller.openAboutTarget("feedback") }
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        VF.Txt { Layout.fillWidth: true; text: "Lucide icons (ISC). Fonts under the SIL Open Font License."; color: VF.Viewfinder.ink2; font.pixelSize: 13 }
        VF.Button { text: "Third-party notices"; kind: "quiet"; small: true; onClicked: legal.open() }
    }
    VF.Drawer {
        id: legal
        title: "Third-party notices"
        Text {
            Layout.fillWidth: true
            text: root.controller.thirdPartyNotices()
            textFormat: Text.MarkdownText
            wrapMode: Text.Wrap
            color: VF.Viewfinder.ink
            font.family: VF.Viewfinder.bodyFamily
            font.pixelSize: 15
        }
    }
}
