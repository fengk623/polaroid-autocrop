// Label + control row (pitch 28); the label column comes from the rail (RightRail: widest label + 8, 84–132).
// F17 A23 (spec §4.13): a `resettable` row resets its value to `defaultValue` when its label is double-clicked
// (`reset()`, one undo step for print values); a value that differs from the default shows a 6 px accent dot
// beside the label. `settingKeys`: the row edits these app settings — default, changed state and reset come
// from App (settingDefault / setSetting) with nothing else to wire.
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

RowLayout {
    id: r
    property string label: ""
    property int labelWidth: 96
    property var settingKeys: []
    property bool resettable: settingKeys.length > 0
    property var value: undefined
    property var defaultValue: undefined
    // changed: a setting row compares each of its settings; another row its value with the default
    property bool modified: {
        if (!resettable) return false
        if (settingKeys.length > 0) {
            for (const k of settingKeys)
                if (!r.same(App.settings[k], App.settingDefault(k))) return true
            return false
        }
        return value !== undefined && defaultValue !== undefined && !r.same(value, defaultValue)
    }
    signal reset()
    default property alias control: holder.data
    Layout.fillWidth: true
    Layout.minimumHeight: Theme.controlH
    spacing: 8

    function same(a, b) {
        if (typeof a === "number" && typeof b === "number") return Math.abs(a - b) < 1e-9
        return a === b
    }
    // double-click on the label: the row's values back to their defaults
    function resetToDefault() {
        if (!resettable || !modified) return
        if (settingKeys.length > 0)
            for (const k of settingKeys) App.setSetting(k, App.settingDefault(k))
        reset()
    }

    Item {
        id: labelBox
        Layout.preferredWidth: r.labelWidth
        Layout.maximumWidth: r.labelWidth
        Layout.fillHeight: true
        implicitHeight: labelText.implicitHeight
        Text {
            id: labelText
            objectName: "fieldLabel" // FK-009: a label must not be cut (self-test)
            width: parent.width
            anchors.verticalCenter: parent.verticalCenter
            text: r.label
            font.pixelSize: Theme.fontBody
            color: Theme.textSecondary
            // the rail's label column; a longer label (a translation, a wider system font) wraps onto a second
            // line instead of being cut or widening the row past its panel (FK-009)
            wrapMode: Text.Wrap
        }
        Rectangle { // A23: this value differs from its default (in the row inset, never over the label)
            objectName: "fieldModifiedDot"
            visible: r.modified
            width: 6; height: 6; radius: 3
            color: Theme.accent
            x: -9
            anchors.verticalCenter: parent.verticalCenter
        }
        MouseArea {
            objectName: "fieldLabelArea"
            anchors.fill: parent
            enabled: r.resettable
            hoverEnabled: r.resettable
            acceptedButtons: Qt.LeftButton
            onDoubleClicked: r.resetToDefault()
            ToolTip.visible: containsMouse && r.modified
            ToolTip.text: qsTr("Double-click to reset to the default")
            ToolTip.delay: 600
        }
    }
    RowLayout {
        id: holder
        Layout.fillWidth: true
        spacing: 6
    }
}
