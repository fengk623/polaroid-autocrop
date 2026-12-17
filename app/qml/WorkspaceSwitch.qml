// UX-05/06 (U019), F17 A4 (U031, pro-polish-spec §4.1): the two workspaces — Library (home page, libraries) and
// Edit Photos (boundaries, export, relink, output) — as plain text tabs: the active one textPrimary 600 with a
// 2 px accent underline, the other textTertiary (hover textSecondary). It sits in the rail header of each
// workspace; when the edit left rail is hidden the same switch shows at the leading edge of the edit top bar
// (Main.qml, TopBar.qml), so it is always on screen. G and D switch from the keyboard (Main.qml).
import QtQuick
import QtQuick.Controls.Basic
import FrameKeeper.Core

Row {
    id: root
    objectName: "workspaceSwitch"
    spacing: Theme.spacingLg
    readonly property string value: App.settings.workspace === "library" ? "library" : "edit"
    readonly property var model: [{ text: qsTr("Library"), value: "library", tip: qsTr("Library (G)") },
                                  { text: qsTr("Edit Photos"), value: "edit", tip: qsTr("Edit Photos (D)") }]
    Repeater {
        model: root.model
        delegate: AbstractButton {
            id: tab
            required property var modelData
            readonly property bool current: root.value === modelData.value
            objectName: "workspaceTab_" + modelData.value
            implicitWidth: label.implicitWidth
            implicitHeight: Theme.hit
            hoverEnabled: true
            focusPolicy: Qt.TabFocus
            checkable: false
            Accessible.role: Accessible.PageTab
            Accessible.name: modelData.text
            Accessible.selected: current
            Accessible.onPressAction: if (!current) App.setSetting("workspace", modelData.value) // M-9: VoiceOver press
            ToolTip.visible: hovered
            ToolTip.text: modelData.tip
            ToolTip.delay: 600
            onClicked: if (!current) App.setSetting("workspace", modelData.value)
            contentItem: Item {
                Text {
                    id: label
                    objectName: "workspaceTabLabel"
                    anchors.centerIn: parent
                    text: tab.modelData.text
                    font.pixelSize: Theme.fontWorkspace
                    font.weight: tab.current ? Font.DemiBold : Font.Normal
                    color: tab.current ? Theme.textPrimary : (tab.hovered ? Theme.textSecondary : Theme.textTertiary)
                }
            }
            background: Item {
                Rectangle {
                    objectName: "workspaceTabUnderline"
                    visible: tab.current
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: 2
                    color: Theme.accent
                }
                Rectangle {
                    // keyboard focus: the ring around the label (Tab from the rail or the top bar)
                    visible: tab.visualFocus
                    anchors.fill: parent
                    anchors.margins: -Theme.focusRingOffset - Theme.focusRingWidth
                    radius: Theme.radius
                    color: "transparent"
                    border.color: Theme.focusRing
                    border.width: Theme.focusRingWidth
                }
            }
        }
    }
}
