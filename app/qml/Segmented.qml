// Segmented switch: height 26, radius 4; selected = controlFill + textPrimary; optional 6 px accent dots.
// `fill` (F17 A9): equal segments across the whole width (the right rail's tabs).
// `iconOnly` (U034): 16 px icons without the words where the bar is narrow; the tooltip still names the choice.
import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: root
    property var model: []        // [{text, value, tip, dot, icon}]
    property var value
    property bool fill: false
    property bool iconOnly: false
    signal activated(var value)
    implicitHeight: 26
    // filled: the natural minimum (the width comes from the layout; no loop through the segment widths)
    implicitWidth: fill ? model.length * 44 + 2 * Math.max(0, model.length - 1) + 4 : row.implicitWidth + 4
    radius: Theme.radius
    color: Theme.surfaceWell
    Row {
        id: row
        anchors.fill: parent
        anchors.margins: 2
        spacing: 2
        Repeater {
            model: root.model
            delegate: AbstractButton {
                id: seg
                required property var modelData
                height: row.height
                readonly property bool hasIcon: (modelData.icon || "").length > 0
                width: root.fill ? (row.width - row.spacing * (root.model.length - 1)) / Math.max(1, root.model.length)
                     : root.iconOnly && hasIcon ? 32 : Math.max(44, content.implicitWidth + 20)
                hoverEnabled: true
                focusPolicy: Qt.TabFocus // M2
                Accessible.name: modelData.text
                ToolTip.visible: hovered && ((modelData.tip || "").length > 0 || root.iconOnly)
                ToolTip.text: modelData.tip || modelData.text
                ToolTip.delay: 600
                onClicked: root.activated(modelData.value)
                background: Rectangle {
                    radius: Theme.radius - 1
                    color: root.value === seg.modelData.value ? Theme.controlFill
                                                              : (seg.hovered ? Theme.hoverOverlay : "transparent")
                    border.color: Theme.accent
                    border.width: seg.visualFocus ? 2 : 0
                }
                contentItem: Item {
                    Row {
                        id: content
                        anchors.centerIn: parent
                        spacing: Theme.spacingXs
                        Icon {
                            visible: seg.hasIcon
                            anchors.verticalCenter: parent.verticalCenter
                            name: seg.modelData.icon || ""
                            size: Theme.iconButton
                            color: root.value === seg.modelData.value ? Theme.textPrimary : Theme.textSecondary
                        }
                        Text {
                            id: label
                            objectName: "segmentLabel"
                            visible: !(root.iconOnly && seg.hasIcon)
                            anchors.verticalCenter: parent.verticalCenter
                            text: seg.modelData.text
                            font.pixelSize: Theme.fontBody
                            color: root.value === seg.modelData.value ? Theme.textPrimary : Theme.textSecondary
                        }
                    }
                    Rectangle {
                        visible: !!seg.modelData.dot
                        width: 6; height: 6; radius: 3
                        color: Theme.accent
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 3
                    }
                }
            }
        }
    }
}
