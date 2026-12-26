// Checkbox 14 px (checked fill accent), label 12; 28 px target.
import QtQuick
import QtQuick.Controls.Basic

CheckBox {
    id: c
    property bool mixed: false // several files differ: a dash instead of the tick, a click switches all on
    // L5: a wrapped two-line label gets its height
    implicitHeight: Math.max(Theme.hit, implicitContentHeight + topPadding + bottomPadding)
    // #146: assistive technology presses or toggles the box through these. Without them Qt only sets `checked`,
    // so the tick changed and nothing else did.
    function accessibleToggleAction() { toggle(); toggled() }
    function accessiblePressAction() { toggle(); toggled() }
    focusPolicy: Qt.TabFocus // M2: Space after a click must not toggle the box again
    font.pixelSize: Theme.fontBody
    spacing: 8
    indicator: Rectangle {
        implicitWidth: 14; implicitHeight: 14
        x: c.leftPadding
        y: (c.height - height) / 2
        radius: 3
        color: c.checked ? Theme.accent : Theme.controlFill
        border.color: c.visualFocus ? Theme.accent : c.checked ? Theme.accent : Theme.checkStroke
        border.width: c.visualFocus ? 2 : 1
        Rectangle {
            anchors.centerIn: parent
            visible: c.mixed && !c.checked
            width: 8; height: 2
            color: Theme.textPrimary
        }
        Icon { anchors.centerIn: parent; visible: c.checked; name: "check"; size: 12; stroke: 2.2; color: Theme.textOnAccent }
    }
    contentItem: Text {
        leftPadding: c.indicator.width + c.spacing
        text: c.text
        font: c.font
        color: Theme.textPrimary
        verticalAlignment: Text.AlignVCenter
        wrapMode: Text.WordWrap
    }
}
