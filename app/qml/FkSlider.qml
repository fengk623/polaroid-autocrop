// Slider (4 px track, 12 px handle). `settled` comes once per change: when the mouse lets go, or per key press.
import QtQuick
import QtQuick.Controls.Basic

Slider {
    id: s
    signal settled(real value)
    focusPolicy: Qt.TabFocus
    // the arrow keys move a focused slider; elsewhere they step through the prints (Main.qml's shortcuts)
    Keys.onShortcutOverride: (e) => {
        if (e.modifiers === Qt.NoModifier || e.modifiers === Qt.KeypadModifier)
            e.accepted = [Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down].includes(e.key)
    }
    onMoved: if (!pressed) settled(value)
    onPressedChanged: if (!pressed) settled(value)
    background: Rectangle {
        x: s.leftPadding
        y: s.topPadding + s.availableHeight / 2 - height / 2
        implicitWidth: 96
        width: s.availableWidth
        height: 4
        radius: 2
        color: Theme.controlFill
        Rectangle { width: s.visualPosition * parent.width; height: parent.height; radius: 2; color: Theme.textTertiary }
    }
    handle: Rectangle {
        x: s.leftPadding + s.visualPosition * (s.availableWidth - width)
        y: s.topPadding + s.availableHeight / 2 - height / 2
        width: 12; height: 12; radius: 6
        color: s.pressed ? Theme.textPrimary : Theme.textSecondary
        border.color: Theme.accent
        border.width: s.visualFocus ? Theme.focusRingWidth : 0
    }
}
