// Owner's request (2026-12-18): a scan in which detection found no print shows a yellow warning triangle with
// "!" on its thumbnail; hovering it says "No prints found". Replaces the 8-second toast.
import QtQuick
import QtQuick.Controls.Basic
import FrameKeeper.Core

Item {
    id: badge
    objectName: "noPrintsBadge"
    implicitWidth: 18
    implicitHeight: 16
    readonly property string tipText: qsTr("No prints found")
    Accessible.role: Accessible.StaticText
    Accessible.name: tipText

    Canvas {
        anchors.fill: parent
        onPaint: {
            const c = getContext("2d")
            c.reset()
            const w = width, h = height
            c.beginPath()
            c.moveTo(w / 2, 0.5)
            c.lineTo(w - 0.5, h - 0.5)
            c.lineTo(0.5, h - 0.5)
            c.closePath()
            c.fillStyle = Theme.warningBadgeFill
            c.fill()
            c.lineWidth = 1
            c.strokeStyle = Theme.warningBadgeEdge
            c.stroke()
            c.fillStyle = Theme.warningBadgeMark
            c.fillRect(w / 2 - 1, h * 0.33, 2, h * 0.34)
            c.fillRect(w / 2 - 1, h * 0.75, 2, 2)
        }
    }
    HoverHandler { id: hover }
    ToolTip.visible: hover.hovered
    ToolTip.text: tipText
    ToolTip.delay: 300
}
