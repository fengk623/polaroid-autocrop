// M6: a menu row, 26 px; the shortcut on the right — `keys`, or the action's shortcut in the platform's words
// (M5: StandardKey values are numbers in QML and were shown as numbers).
import QtQuick
import QtQuick.Controls.Basic
import FrameKeeper.Core

MenuItem {
    id: mi
    property string keys: ""
    // a menu row that is on or off (One Section at a Time): a check mark column, ✓ when `marked`. Not
    // MenuItem.checkable, whose click would toggle `checked` itself and break the binding to the state.
    property bool markable: false
    property bool marked: false
    readonly property string shownKeys: keysText.text // self-test
    implicitHeight: 26
    contentItem: Item {
        implicitWidth: lbl.implicitWidth + keysText.implicitWidth + 40 + (mi.markable ? 18 : 0)
        Text { objectName: "menuCheckMark"; visible: mi.markable && mi.marked; text: "✓"; anchors.verticalCenter: parent.verticalCenter; font.pixelSize: Theme.fontBody; color: Theme.textPrimary }
        Text { id: lbl; text: mi.text.replace("&", ""); x: mi.markable ? 18 : 0; anchors.verticalCenter: parent.verticalCenter; font.pixelSize: Theme.fontBody; color: Theme.textPrimary; opacity: mi.enabled ? 1 : Theme.disabledOpacity }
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
