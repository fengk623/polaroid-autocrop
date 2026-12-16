// F17 U033 (pro-polish-spec §4.12): pick / unflag / reject as three icon buttons in one well (P / U / X); the set
// one is raised (controlFill), a pick flag drawn solid, a reject in the error colour.
import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: root
    objectName: "flagButtons"
    property string value: "none"
    property bool interactive: true
    signal picked(string value)
    implicitHeight: 26
    implicitWidth: row.implicitWidth + 4
    radius: Theme.radius
    color: Theme.surfaceWell
    opacity: interactive ? 1 : Theme.disabledOpacity
    Row {
        id: row
        anchors.fill: parent
        anchors.margins: 2
        spacing: 2
        Repeater {
            model: [{ v: "picked", icon: "flag", text: qsTr("Picked"), key: "P" },
                    { v: "none", icon: "unflag", text: qsTr("Unflagged"), key: "U" },
                    { v: "rejected", icon: "reject", text: qsTr("Rejected"), key: "X" }]
            delegate: AbstractButton {
                id: btn
                required property var modelData
                objectName: "flagButton"
                readonly property string flagValue: modelData.v
                readonly property bool current: (root.value || "none") === flagValue
                width: 34
                height: row.height
                enabled: root.interactive
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                Accessible.name: modelData.text
                ToolTip.visible: hovered
                ToolTip.text: qsTr("%1 (%2)").arg(modelData.text).arg(modelData.key)
                ToolTip.delay: 600
                onClicked: root.picked(flagValue)
                background: Rectangle {
                    radius: Theme.radius - 1
                    color: btn.current ? Theme.controlFill : (btn.hovered ? Theme.hoverOverlay : "transparent")
                    border.color: Theme.accent
                    border.width: btn.visualFocus ? 2 : 0
                }
                contentItem: Item {
                    Icon {
                        anchors.centerIn: parent
                        name: btn.modelData.icon
                        size: Theme.iconButton
                        stroke: 1.5
                        color: btn.current && btn.flagValue === "rejected" ? Theme.error
                             : btn.current ? Theme.textPrimary : Theme.textSecondary
                        fill: btn.current && btn.flagValue === "picked" ? Theme.textPrimary : "transparent"
                    }
                }
            }
        }
    }
}
