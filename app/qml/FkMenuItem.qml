// M6: a menu row, 26 px; the shortcut on the right — `keys`, or the action's shortcut in the platform's words
// (M5: StandardKey values are numbers in QML and were shown as numbers).
import QtQuick
import QtQuick.Controls.Basic
import FrameKeeper.Core

MenuItem {
    id: mi
    property string keys: ""
    readonly property string shownKeys: keysText.text // self-test
    implicitHeight: 26
    contentItem: Item {
        implicitWidth: lbl.implicitWidth + keysText.implicitWidth + 40
        Text { id: lbl; text: mi.text.replace("&", ""); anchors.verticalCenter: parent.verticalCenter; font.pixelSize: Theme.fontBody; color: Theme.textPrimary; opacity: mi.enabled ? 1 : Theme.disabledOpacity }
        Text {
            id: keysText
            text: mi.keys || (mi.action && mi.action.shortcut !== undefined ? App.shortcutText(mi.action.shortcut) : "")
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            font.pixelSize: Theme.fontCaption
            color: Theme.textTertiary
        }
    }
    background: Rectangle { color: mi.highlighted ? Theme.selectionFill : "transparent" }
}
