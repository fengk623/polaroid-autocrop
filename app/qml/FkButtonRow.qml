// F17 A20 (U036, spec §4.14): the button row of every dialog. Buttons in the host platform's order — macOS:
// [alternate] … Cancel · Primary at the right; Windows and Linux: Primary · [alternate] · Cancel at the right.
// Enter = the default button (the primary; Cancel when the action is destructive, or the button that has the
// keyboard focus); Esc = Cancel (the dialog's reject: Popup closeOrReject). The default button has the focus
// when the dialog opens; a destructive primary is labelled with its verb ("Detect Again", "Remove").
import QtQuick
import QtQuick.Controls.Basic
import FrameKeeper.Core

Item {
    id: row
    objectName: "fkButtonRow"
    /// The FkDialog this row closes (Cancel = its reject(), so Esc and Cancel are one path).
    property var dialog: null
    property string primaryText: qsTr("OK")
    property string cancelText: qsTr("Cancel")
    /// A third choice ("Don't Save", "Keep Them"); empty = none.
    property string alternateText: ""
    property bool primaryEnabled: true
    property bool showPrimary: true
    property bool showCancel: true
    /// The primary removes or replaces something: Cancel is the default button and has the focus.
    property bool destructive: false
    /// The default button takes the focus when the dialog opens (off where a text field takes it).
    property bool focusOnOpen: true
    property string primaryName: ""
    property string cancelName: ""
    property string alternateName: ""
    /// "macos" orders Cancel · Primary; anything else Primary · Cancel. A property so the self-test can check
    /// both orders on every platform.
    property string platform: App.platform
    readonly property int spacing: Theme.spacingMd
    signal accepted()
    signal alternate()
    signal cancelled()

    /// The buttons left to right, by role ("primary", "cancel", "alternate"); on macOS the alternate stands
    /// apart at the left.
    function orderFor(p) {
        return p === "macos" ? ["alternate", "cancel", "primary"] : ["primary", "alternate", "cancel"]
    }
    function shows(role) {
        return role === "primary" ? showPrimary : role === "cancel" ? showCancel : alternateText.length > 0
    }
    function buttonOf(role) { return role === "primary" ? primaryBtn : role === "cancel" ? cancelBtn : alternateBtn }
    readonly property bool alternateApart: platform === "macos"
    readonly property var visualOrder: orderFor(platform).filter(r => shows(r))
    /// x of a role's button: right-aligned group, the macOS alternate at the left edge.
    function xOf(role) {
        if (alternateApart && role === "alternate") return 0
        const group = visualOrder.filter(r => !(alternateApart && r === "alternate"))
        let x = width
        for (let i = group.length - 1; i >= 0; --i) {
            x -= buttonOf(group[i]).width
            if (group[i] === role) return x
            x -= spacing
        }
        return 0
    }
    implicitHeight: Theme.buttonH
    implicitWidth: {
        let w = 0
        for (const r of visualOrder) w += buttonOf(r).implicitWidth
        return w + Math.max(0, visualOrder.length - 1) * spacing + (alternateApart && shows("alternate") ? Theme.spacing2xl : 0)
    }

    function defaultButton() {
        if (destructive || !showPrimary || !primaryEnabled) return showCancel ? cancelBtn : null
        return primaryBtn
    }
    function accept() { if (showPrimary && primaryEnabled) row.accepted() }
    function cancel() {
        if (row.dialog) row.dialog.reject() // → onRejected below → cancelled()
        else row.cancelled()
    }
    /// Enter: the focused button of this row, else the default button.
    function activateDefault() {
        const f = row.Window.activeFocusItem
        if (f === primaryBtn && primaryBtn.visible) { accept(); return }
        if (f === cancelBtn && cancelBtn.visible) { cancel(); return }
        if (f === alternateBtn && alternateBtn.visible) { row.alternate(); return }
        const b = defaultButton()
        if (b === primaryBtn) accept()
        else if (b === cancelBtn) cancel()
    }
    /// The keyboard focus is in this row's dialog (not in a menu or list popup opened from it).
    function focusInside() {
        const f = row.Window.activeFocusItem
        if (!f || !row.dialog) return true
        const c = row.dialog.contentItem
        for (let p = f; p; p = p.parent)
            if (p === c) return true
        for (let p = c; p; p = p.parent)
            if (p === f) return true // the dialog itself holds the focus
        return false
    }

    Connections {
        target: row.dialog
        ignoreUnknownSignals: true
        function onOpened() {
            const b = row.defaultButton()
            if (row.focusOnOpen && b) b.forceActiveFocus(Qt.TabFocusReason)
        }
        function onRejected() { row.cancelled() }
    }
    Shortcut {
        sequences: ["Return", "Enter"]
        enabled: row.dialog !== null && row.dialog.opened && row.visible && row.focusInside()
        onActivated: row.activateDefault()
    }

    FkButton {
        id: alternateBtn
        property string rowRole: "alternate" // self-test: which button this is
        objectName: row.alternateName
        visible: row.shows("alternate")
        x: row.xOf("alternate")
        text: row.alternateText
        KeyNavigation.tab: row.nextOf("alternate")
        onClicked: row.alternate()
    }
    FkButton {
        id: cancelBtn
        property string rowRole: "cancel" // self-test: which button this is
        objectName: row.cancelName.length ? row.cancelName : "dialogCancel"
        visible: row.showCancel
        x: row.xOf("cancel")
        text: row.cancelText
        KeyNavigation.tab: row.nextOf("cancel")
        onClicked: row.cancel()
    }
    FkButton {
        id: primaryBtn
        property string rowRole: "primary" // self-test: which button this is
        objectName: row.primaryName.length ? row.primaryName : "dialogPrimary"
        visible: row.showPrimary
        x: row.xOf("primary")
        primary: true
        enabled: row.primaryEnabled
        text: row.primaryText
        KeyNavigation.tab: row.nextOf("primary")
        onClicked: row.accept()
    }
    /// Tab follows the visual order inside the row (the item order is fixed); the last button leaves the row.
    function nextOf(role) {
        const i = visualOrder.indexOf(role)
        return i >= 0 && i + 1 < visualOrder.length ? buttonOf(visualOrder[i + 1]) : null
    }
}
