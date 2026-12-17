// pro-polish §4.15 (U034, F17 A16): one empty-state look — an icon (40, textTertiary), a title (dialog title,
// 600), one line (textSecondary), one primary button and one flat text button. Every empty view offers a way out.
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

ColumnLayout {
    id: es
    objectName: "emptyState"
    property string iconName: ""
    property string title: ""
    property string text: ""
    property string primaryText: ""
    property string primaryIcon: ""
    property string secondaryText: ""
    signal primaryClicked()
    signal secondaryClicked()
    spacing: Theme.spacingLg

    Icon {
        visible: es.iconName.length > 0
        Layout.alignment: Qt.AlignHCenter
        name: es.iconName
        size: Theme.iconEmpty
        color: Theme.textTertiary
    }
    Text {
        objectName: "emptyStateTitle"
        Layout.alignment: Qt.AlignHCenter
        Layout.maximumWidth: 460
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        text: es.title
        font.pixelSize: Theme.fontDialogTitle
        font.weight: Font.DemiBold
        color: Theme.textPrimary
    }
    Text {
        objectName: "emptyStateText"
        visible: es.text.length > 0
        Layout.alignment: Qt.AlignHCenter
        Layout.maximumWidth: 460
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        text: es.text
        font.pixelSize: Theme.fontBody
        color: Theme.textSecondary
    }
    RowLayout {
        Layout.alignment: Qt.AlignHCenter
        Layout.topMargin: Theme.spacingXs
        spacing: Theme.spacingLg
        FkButton {
            objectName: "emptyStatePrimary"
            visible: es.primaryText.length > 0
            primary: true
            text: es.primaryText
            iconName: es.primaryIcon
            onClicked: es.primaryClicked()
        }
        AbstractButton {
            id: textButton
            objectName: "emptyStateSecondary"
            visible: es.secondaryText.length > 0
            implicitHeight: Theme.buttonH
            implicitWidth: secondaryLabel.implicitWidth + 2 * Theme.spacingSm
            hoverEnabled: true
            focusPolicy: Qt.TabFocus
            Accessible.name: es.secondaryText
            onClicked: es.secondaryClicked()
            contentItem: Text {
                id: secondaryLabel
                objectName: "buttonLabel"
                text: es.secondaryText
                font.pixelSize: Theme.fontBody
                color: Theme.textPrimary
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: Theme.radius
                color: textButton.down ? Theme.pressedOverlay : (textButton.hovered ? Theme.hoverOverlay : "transparent")
                border.color: Theme.accent
                border.width: textButton.visualFocus ? Theme.focusRingWidth : 0
            }
        }
    }
}
