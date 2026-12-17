// Small text prompt (template name).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

FkDialog {
    id: d
    property alias text: field.text
    property string label: ""
    signal done(string text)
    width: 380
    contentItem: ColumnLayout {
        spacing: 10
        Text { text: d.label; font.pixelSize: Theme.fontBody; color: Theme.textSecondary }
        TextField {
            id: field
            Layout.fillWidth: true
            font.pixelSize: Theme.fontBody
            color: Theme.textPrimary
            background: Rectangle { radius: Theme.radius; color: Theme.controlFill; border.color: field.activeFocus ? Theme.accent : Theme.controlStroke; border.width: field.activeFocus ? 2 : 1 }
            onAccepted: buttons.accept() // Enter is the row's shortcut; this covers a field that takes the key
        }
        FkButtonRow {
            id: buttons
            Layout.fillWidth: true
            dialog: d
            focusOnOpen: false // the field has the focus
            primaryName: "nameDialogSave"
            primaryText: qsTr("Save")
            primaryEnabled: field.text.trim().length > 0
            onAccepted: { if (!d.visible) return; d.done(field.text); d.close() }
        }
    }
    onOpened: field.forceActiveFocus()
}
