// F17 (U036, spec §4.14): a long explanation folded behind a "Details" disclosure, so it never pushes a dialog's
// buttons down; open for the session once asked (principle 4: show less until asked).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

ColumnLayout {
    id: det
    objectName: "fkDetails"
    property string text: ""
    property bool expanded: false
    spacing: Theme.spacingXs
    AbstractButton {
        id: toggle
        objectName: "detailsToggle"
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        implicitHeight: Theme.controlH
        implicitWidth: label.implicitWidth + Theme.iconInline + Theme.spacingXs
        Accessible.name: label.text
        onClicked: det.expanded = !det.expanded
        contentItem: Row {
            spacing: Theme.spacingXs
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: det.expanded ? "chevronDown" : "chevronRight"
                size: Theme.iconInline
                color: Theme.textSecondary
            }
            Text {
                id: label
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Details")
                font.pixelSize: Theme.fontCaption
                color: toggle.hovered ? Theme.textPrimary : Theme.textSecondary
            }
        }
        background: Rectangle {
            radius: Theme.radius
            color: "transparent"
            border.color: Theme.focusRing
            border.width: toggle.visualFocus ? Theme.focusRingWidth : 0
        }
    }
    Text {
        objectName: "detailsText"
        visible: det.expanded
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        font.pixelSize: Theme.fontCaption
        color: Theme.textTertiary
        text: det.text
    }
}
