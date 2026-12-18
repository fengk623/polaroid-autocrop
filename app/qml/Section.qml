// Rail section (F17 A6/A7, spec §4.3): a 28 px header band (chevron, title, note, a changed dot, reset and "…"
// on hover or focus) above the content, hairline above.
// - Open/closed persists per `sectionKey` (ui/v1/section/<key>); the rail is the key up to its last dot
//   ("right.boundaries.outer" → "right.boundaries"), or the parent column when there is no key.
// - Alt/Option-click: solo mode for the rail (opening one section closes the others; persisted per rail,
//   ui/v1/solo/<rail>). Ctrl/⌘-click: expand or collapse every section of the rail. Right-click (or the
//   menu key / Shift+F10 / "…"): Solo mode · Expand all · Collapse all · Reset this section (if resettable).
// - Keyboard: the header takes the focus with Tab; Space/Enter toggles, Left collapses, Right expands.
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

ColumnLayout {
    id: sec
    readonly property bool fkSection: true // marks the sections of one rail for solo / expand all
    property string title: ""
    property string note: ""
    property string sectionKey: ""
    readonly property string railKey: sectionKey.lastIndexOf(".") > 0 ? sectionKey.substring(0, sectionKey.lastIndexOf(".")) : ""
    property bool defaultExpanded: true
    property bool expanded: defaultExpanded
    property bool solo: false
    // `resettable`: the section has a reset (header button and menu item); `modified`: its values differ from
    // the defaults — then the accent dot and the reset button stay visible
    property bool resettable: false
    property bool modified: false
    property string resetTip: ""
    signal reset()
    default property alias content: body.data
    readonly property bool hot: header.hovered || headerMouse.containsMouse || header.activeFocus || menu.visible
    property bool restored: false
    spacing: 0
    Layout.fillWidth: true

    readonly property bool mac: Qt.platform.os === "osx" || Qt.platform.os === "macos"

    // the sections of this rail (siblings with the same rail key), this one included
    function railSections() {
        const out = []
        const p = sec.parent
        if (!p) return [sec]
        for (let i = 0; i < p.children.length; ++i) {
            const c = p.children[i]
            if (c && c.fkSection === true && c.railKey === sec.railKey) out.push(c)
        }
        return out
    }
    // the user opens or closes this section: in solo mode opening closes the others
    function setOpen(open) {
        if (open && solo)
            for (const s of railSections())
                if (s !== sec) s.expanded = false
        expanded = open
    }
    function toggle() { setOpen(!expanded) }
    function setSolo(on) {
        for (const s of railSections()) s.solo = on
        if (railKey.length > 0) App.setUiState("solo/" + railKey, on)
        if (on) setOpen(true)
    }
    // expand or collapse the whole rail; expanding everything ends solo mode (it would close them again)
    function setAll(open) {
        if (open && solo) setSolo(false)
        for (const s of railSections()) s.expanded = open
    }
    // a header click: Alt = solo mode, Ctrl/⌘ = all sections, else this one
    function activate(modifiers) {
        if (modifiers & Qt.AltModifier) setSolo(!solo)
        else if (modifiers & Qt.ControlModifier) setAll(!expanded)
        else toggle()
    }
    function openMenu(x, y) {
        menu.popup(header, x, y)
    }

    onExpandedChanged: if (restored && sectionKey.length > 0) App.setUiState("section/" + sectionKey, expanded)
    Component.onCompleted: {
        if (sectionKey.length > 0) {
            expanded = App.uiState("section/" + sectionKey, defaultExpanded)
            if (railKey.length > 0) solo = App.uiState("solo/" + railKey, false)
        }
        restored = true
    }

    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.lineSection }
    AbstractButton {
        id: header
        objectName: "sectionHeader"
        Layout.fillWidth: true
        implicitHeight: Theme.sectionHeader
        hoverEnabled: true
        focusPolicy: Qt.TabFocus // M2
        Accessible.name: sec.title
        Accessible.description: (sec.expanded ? qsTr("expanded") : qsTr("collapsed")) + (sec.modified ? " · " + qsTr("changed") : "")
        onClicked: sec.toggle() // accessibility "press"; the mouse goes through headerMouse
        // the header's keys win over the window's shortcuts (← / → step prints, Space pans) while it has the focus
        function ownsKey(e) {
            const plain = e.modifiers === Qt.NoModifier || e.modifiers === Qt.KeypadModifier
            return (plain && (e.key === Qt.Key_Left || e.key === Qt.Key_Right || e.key === Qt.Key_Space
                              || e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Menu))
                   || (e.key === Qt.Key_F10 && (e.modifiers & Qt.ShiftModifier))
        }
        Keys.onShortcutOverride: (e) => { if (ownsKey(e)) e.accepted = true }
        Keys.onPressed: (e) => {
            if (e.key === Qt.Key_Space || e.key === Qt.Key_Return || e.key === Qt.Key_Enter) {
                sec.activate(e.modifiers)
            } else if (e.key === Qt.Key_Left && !(e.modifiers & ~Qt.KeypadModifier)) {
                if (sec.expanded) sec.setOpen(false)
            } else if (e.key === Qt.Key_Right && !(e.modifiers & ~Qt.KeypadModifier)) {
                if (!sec.expanded) sec.setOpen(true)
            } else if (e.key === Qt.Key_Menu || (e.key === Qt.Key_F10 && (e.modifiers & Qt.ShiftModifier))) {
                sec.openMenu(12, header.height)
            } else {
                return
            }
            e.accepted = true
        }
        background: Rectangle {
            color: header.hovered || headerMouse.containsMouse ? Qt.tint(Theme.surfacePanelHeader, Theme.hoverOverlay) : Theme.surfacePanelHeader
            border.color: Theme.accent
            border.width: header.visualFocus ? 2 : 0 // L14: the keyboard focus is shown
        }
        // one handler reads the modifiers (as the filmstrip, H1); presses on the reset and "…" buttons go to them
        MouseArea {
            id: headerMouse
            z: 1
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            hoverEnabled: true
            function onButton(m) {
                for (const b of [resetBtn, moreBtn]) {
                    if (!b.visible || !b.shown) continue
                    const p = headerMouse.mapToItem(b, m.x, m.y)
                    if (p.x >= 0 && p.y >= 0 && p.x < b.width && p.y < b.height) return true
                }
                return false
            }
            onPressed: (m) => { if (m.button === Qt.LeftButton && onButton(m)) m.accepted = false }
            onClicked: (m) => {
                if (m.button === Qt.RightButton) sec.openMenu(m.x, m.y)
                else sec.activate(m.modifiers)
            }
        }
        contentItem: RowLayout {
            spacing: 6
            Item { implicitWidth: 2 }
            Icon { name: sec.expanded ? "chevronDown" : "chevronRight"; size: Theme.iconInline; color: Theme.textSecondary }
            Text {
                objectName: "sectionTitle"
                text: sec.title
                font.pixelSize: Theme.fontSectionTitle
                font.weight: Font.DemiBold
                color: Theme.textPrimary
            }
            Rectangle { // a value of this section differs from its default
                objectName: "sectionModifiedDot"
                visible: sec.modified
                implicitWidth: 6; implicitHeight: 6; radius: 3
                color: Theme.accent
            }
            Text {
                text: sec.note
                font.pixelSize: Theme.fontCaption
                color: Theme.textTertiary
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            // W-7 (#77): reset and "…" keep their places — hidden ones keep their slot (transparent, inert), so
            // the button under the pointer never moves or turns into the other one on hover
            ToolBtn {
                id: resetBtn
                objectName: "sectionReset"
                visible: sec.resettable
                readonly property bool shown: sec.resettable && (sec.modified || sec.hot)
                opacity: shown ? (enabled ? 1 : Theme.disabledOpacity) : 0
                enabled: shown && sec.modified
                focusPolicy: Qt.NoFocus // the keyboard reaches it through the header menu
                iconName: "rotateLeft"
                tip: sec.resetTip.length ? sec.resetTip : qsTr("Reset this section")
                implicitWidth: 24; implicitHeight: 24
                onClicked: sec.reset()
            }
            ToolBtn {
                id: moreBtn
                objectName: "sectionMore"
                readonly property bool shown: sec.hot
                opacity: shown ? 1 : 0
                enabled: shown
                focusPolicy: Qt.NoFocus
                iconName: "more"
                tip: qsTr("Section options")
                implicitWidth: 24; implicitHeight: 24
                onClicked: sec.openMenu(x, y + height)
            }
            Item { implicitWidth: 4 }
        }
        FkMenu {
            id: menu
            objectName: "sectionMenu"
            FkMenuItem {
                objectName: "sectionMenuSolo"
                text: qsTr("One Section at a Time")
                markable: true
                marked: sec.solo
                keys: sec.mac ? qsTr("⌥-Click") : qsTr("Alt+Click")
                onTriggered: sec.setSolo(!sec.solo)
            }
            FkMenuItem {
                objectName: "sectionMenuExpandAll"
                text: qsTr("Expand All")
                keys: sec.mac ? qsTr("⌘-Click") : qsTr("Ctrl+Click")
                onTriggered: sec.setAll(true)
            }
            FkMenuItem {
                objectName: "sectionMenuCollapseAll"
                text: qsTr("Collapse All")
                keys: sec.mac ? qsTr("⌘-Click") : qsTr("Ctrl+Click")
                onTriggered: sec.setAll(false)
            }
            FkMenuItem {
                objectName: "sectionMenuReset"
                visible: sec.resettable
                height: visible ? implicitHeight : 0
                enabled: sec.modified
                text: qsTr("Reset This Section")
                onTriggered: sec.reset()
            }
        }
    }
    ColumnLayout {
        id: body
        visible: sec.expanded
        Layout.fillWidth: true
        Layout.leftMargin: Theme.rowInset
        Layout.rightMargin: Theme.rowInset
        Layout.topMargin: 4
        Layout.bottomMargin: 10
        spacing: 4 // row pitch 28 = control 24 + 4 (spec §3.4)
    }
}
