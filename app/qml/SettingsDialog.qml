// Settings: appearance and language (applies after restart), defaults.
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

FkDialog {
    id: d
    title: qsTr("Settings")
    contentItem: ColumnLayout {
        spacing: 8
        FieldRow {
            label: qsTr("Appearance"); labelWidth: 110
            Segmented {
                value: App.settings.theme
                model: [{ text: qsTr("Dark"), value: "dark" }, { text: qsTr("Light"), value: "light" }, { text: qsTr("System"), value: "system" }]
                onActivated: (v) => App.setSetting("theme", v)
            }
        }
        // F17 A19 (U038c): the area around the image on the canvas (also View ▸ Canvas Surround, right-click)
        FieldRow {
            label: qsTr("Canvas surround"); labelWidth: 110
            FkCombo {
                objectName: "canvasSurroundSetting"
                model: Theme.surroundChoices
                value: App.settings.canvasSurround || "medium"
                onPicked: (v) => App.setSetting("canvasSurround", v)
            }
        }
        FieldRow {
            label: qsTr("Language"); labelWidth: 110
            FkCombo {
                objectName: "languageSetting"
                // F18: each language in its own name, so it can be found whatever the current language is
                model: [{ text: qsTr("System"), value: "system" }, { text: "简体中文", value: "zh_CN" },
                        { text: "繁體中文", value: "zh_TW" }, { text: "English", value: "en" },
                        { text: "日本語", value: "ja" }]
                value: App.settings.language
                onPicked: (v) => App.setSetting("language", v)
            }
            Text { text: qsTr("after restart"); font.pixelSize: Theme.fontCaption; color: Theme.textTertiary }
        }
        // UX-01: the default for new scans; each scan can be changed in the left rail
        FieldRow {
            label: qsTr("Prints per scan"); labelWidth: 110
            FkCheck {
                objectName: "defaultAutoCount"
                text: qsTr("Automatic")
                checked: App.settings.autoCount === true
                onToggled: App.setSetting("autoCount", checked)
            }
            FkSpin {
                enabled: App.settings.autoCount !== true
                from: 1; to: 12; value: App.settings.expectedCount
                onValueModified: App.setSetting("expectedCount", value)
            }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.fontCaption
            color: Theme.textTertiary
            text: qsTr("For new scans. Each scan can be changed in the left rail.")
        }
        // UX-08: the mask new prints get; each print keeps its own (right rail)
        FieldRow {
            label: qsTr("Mask for new prints"); labelWidth: 110
            FkCombo {
                objectName: "newPrintMaskSetting"
                Layout.fillWidth: true
                model: [{ text: qsTr("Natural blend (feather)"), value: "feather" },
                        { text: qsTr("Preserve edge"), value: "preserve_edge" },
                        { text: qsTr("Hard edge (archival exact)"), value: "hard_edge" }]
                value: App.settings.newPrintMask
                onPicked: (v) => App.setSetting("newPrintMask", v)
            }
        }
        // UX-03: on by default; holding Shift to constrain a drag works either way
        FkCheck {
            objectName: "shiftSwitchSetting"
            text: qsTr("Tap Shift to switch between editing Outer and Inner")
            checked: App.settings.shiftSwitchesBoundary === true
            onToggled: App.setSetting("shiftSwitchesBoundary", checked)
        }
        // UX-07: export records are kept in the project; the portable sidecar is optional (off by default)
        FkCheck {
            text: qsTr("Also write a portable sidecar (.fk.json) next to each export")
            checked: App.settings.writeSidecar === true
            onToggled: App.setSetting("writeSidecar", checked)
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.fontCaption
            color: Theme.textTertiary
            text: qsTr("Not needed for relinking: the project keeps a record of every export. Useful when graded files are matched in another project.")
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.fontCaption
            color: Theme.textTertiary
            text: qsTr("FrameKeeper works offline: it never uploads images and sends no usage data.")
        }
        FkButtonRow {
            Layout.fillWidth: true
            dialog: d
            showCancel: false
            primaryName: "settingsDone"
            primaryText: qsTr("Done")
            onAccepted: d.close()
        }
    }
}
