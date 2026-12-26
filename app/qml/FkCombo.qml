// Combo box (min 120×24, radius 4) over [{text, value}] models.
import QtQuick
import QtQuick.Controls.Basic

ComboBox {
    id: c
    property var value
    property string mixedText: "" // shown instead of the value where several files differ
    signal picked(var value)
    textRole: "text"
    valueRole: "value"
    implicitHeight: Theme.controlH
    implicitWidth: Math.max(Theme.comboMinW, implicitContentWidth + 36)
    font.pixelSize: Theme.fontBody
    // A-Q-L8: read again when the list changes (count), so the index follows the value, not its old row.
    // N-2 (#90): the index is only ever this binding. A new list resets the index inside ComboBox, so the
    // binding is evaluated again a moment later (`listRevision`); assigning `currentIndex` there instead
    // removed the binding, and a value that arrived afterwards (the print's mask mode) was never shown.
    // A user of FkCombo binds `value`, never `currentIndex`.
    // The row is read from a JS list directly (indexOfValue answers -1 until ComboBox has taken a new list),
    // and once more after the list was taken, by a per-combo timer (N-1, #89: with Qt.callLater, calls of the
    // one syncIndex function of several combos made together — the relink rows — can be merged into one).
    property int listRevision: 0
    currentIndex: (listRevision, count, rowOf(model, value))
    onActivated: (i) => c.picked(valueAt(i))
    function rowOf(m, v) {
        if (m && typeof m === "object" && typeof m.length === "number") {
            for (let i = 0; i < m.length; ++i)
                if (m[i] && sameValue(m[i][valueRole], v)) return i
            return 0
        }
        return Math.max(0, indexOfValue(v))
    }
    // a number may arrive as text (settings files): compared as text then, never "" or null against 0
    function sameValue(a, b) {
        if (a === b) return true
        return typeof a !== typeof b && a !== null && b !== null && a !== undefined && b !== undefined
               && a !== "" && b !== "" && String(a) === String(b)
    }
    Timer { id: resync; interval: 0; onTriggered: c.listRevision++ }
    onCountChanged: resync.restart()
    onModelChanged: resync.restart()
    contentItem: Text {
        leftPadding: 8
        text: c.mixedText.length > 0 ? c.mixedText : c.displayText
        font: c.font
        color: Theme.textPrimary
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    indicator: Icon {
        name: "chevronDown"
        size: 12
        color: Theme.textSecondary
        x: c.width - width - 8
        y: (c.height - height) / 2
    }
    background: Rectangle {
        radius: Theme.radius
        color: Theme.controlFill
        border.width: c.visualFocus ? 2 : (Theme.dark ? 0 : 1)
        border.color: c.visualFocus ? Theme.accent : Theme.controlStroke
    }
    delegate: ItemDelegate {
        id: d
        required property var model
        required property int index
        width: c.width
        height: Theme.listRow
        highlighted: c.highlightedIndex === index
        contentItem: Text {
            text: d.model[c.textRole]
            font.pixelSize: Theme.fontBody
            color: Theme.textPrimary
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle { color: d.highlighted ? Theme.selectionFill : Theme.surfacePanel }
    }
    popup.background: Rectangle {
        color: Theme.surfacePanel
        border.color: Theme.lineSection
        radius: Theme.radius
    }
}
