// Canvas region: ScanCanvas + resolution badges (top right), chips (bottom left), navigator (bottom right),
// empty and error states. Badge texts are fixed by CONTRACT-ui-core §4.
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper
import FrameKeeper.Core

Item {
    id: area
    required property var cmd
    property alias canvas: scanCanvas

    ScanCanvas {
        id: scanCanvas
        objectName: "scanCanvas"
        anchors.fill: parent
        app: App
        // F17 A19 (U038c): the chosen surround; canvas chrome from the theme (overlay colours: CONTRACT §4)
        surroundColor: Theme.surroundColor(App.settings.canvasSurround)
        chromeFill: Theme.badgeFill
        chromeText: Theme.textPrimary
        chromeLine: Theme.lineSection
        accentColor: Theme.accent
        markColor: Theme.glyphOnScrim
        focus: true
        // right-click on the canvas outside every print: the surround choice
        onContextMenuRequested: (pos, overPrint) => { if (!overPrint) surroundMenu.popup(scanCanvas, pos) }
        Keys.onPressed: (e) => {
            if (scanCanvas.handleActive && (e.key === Qt.Key_Left || e.key === Qt.Key_Right || e.key === Qt.Key_Up || e.key === Qt.Key_Down)) {
                const s = (e.modifiers & Qt.ShiftModifier) ? 10 : 1
                scanCanvas.nudge(e.key === Qt.Key_Left ? -s : e.key === Qt.Key_Right ? s : 0,
                                 e.key === Qt.Key_Up ? -s : e.key === Qt.Key_Down ? s : 0)
                e.accepted = true
            } else if (e.key === Qt.Key_Space && !e.isAutoRepeat) {
                scanCanvas.spaceHeld = true
                e.accepted = true
            }
        }
        Keys.onReleased: (e) => { if (e.key === Qt.Key_Space && !e.isAutoRepeat) { scanCanvas.spaceHeld = false; e.accepted = true } }
    }

    // F17 A19: image surround (also View ▸ Canvas Surround and Settings)
    FkMenu {
        id: surroundMenu
        objectName: "surroundMenu"
        Repeater {
            model: Theme.surroundChoices
            FkMenuItem {
                required property var modelData
                text: modelData.text
                keys: (App.settings.canvasSurround || "medium") === modelData.value ? "✓" : "" // the current one
                onTriggered: App.setSetting("canvasSurround", modelData.value)
            }
        }
    }
    // badges
    Column {
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 10
        spacing: 4
        Badge {
            // scanCanvas.badge is the contract state (Preview / Full… / Full); the label is translated
            visible: App.currentScanId.length > 0 && scanCanvas.status.length === 0
            text: scanCanvas.badge === "Full" ? qsTr("Full resolution")
                : scanCanvas.badge === "Full…" ? qsTr("Loading full resolution…") : qsTr("Preview")
            anchors.right: parent.right
        }
        Badge { visible: scanCanvas.mode === "composite" && scanCanvas.showOriginal; text: qsTr("Original"); anchors.right: parent.right }
        Badge {
            visible: scanCanvas.mode === "composite" && App.currentItem.relinked !== true && App.currentItemId.length > 0
            text: qsTr("No graded file relinked")
            anchors.right: parent.right
        }
    }
    // UX-03: which boundary the handles edit, always stated (colour of its outline + words), with the Shift hint
    Rectangle {
        objectName: "editTargetBadge"
        // M-5: ⌘⇧H / Ctrl+Shift+H hides it with the other overlays (a clean view of the print)
        visible: App.currentItemId.length > 0 && scanCanvas.editTarget.length > 0 && scanCanvas.status.length === 0
                 && scanCanvas.showOverlays
        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.topMargin: 10
        implicitHeight: Theme.badgeH
        implicitWidth: editRow.implicitWidth + 16
        radius: height / 2
        color: Theme.badgeFill
        property string text: editText.text
        Row {
            id: editRow
            anchors.centerIn: parent
            spacing: 6
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 10; height: 10; radius: 2
                color: "transparent"
                border.width: 2
                border.color: scanCanvas.editTarget === "inner" ? Theme.overlayInner : Theme.overlayOuter
            }
            Text {
                id: editText
                text: (scanCanvas.editTarget === "inner" ? qsTr("Editing Inner (image area)") : qsTr("Editing Outer (paper edge)"))
                      + (App.settings.shiftSwitchesBoundary === true ? "  ·  " + qsTr("tap Shift to switch") : "")
                font.pixelSize: Theme.fontBadge
                font.weight: Font.DemiBold
                color: Theme.textPrimary
            }
        }
    }
    // RFC-0019: how reflections are marked, while they are
    Badge {
        objectName: "glareHintBadge"
        visible: scanCanvas.tool === "glare" && App.currentScanId.length > 0 && scanCanvas.status.length === 0
        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.topMargin: 10
        text: qsTr("Drag over a reflection. Click a mark to remove it.")
    }
    // chips: ICC · depth · DPI
    Row {
        visible: App.currentScanId.length > 0
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 10
        spacing: 6
        Badge { chip: true; text: (App.currentScan.icc || "").length > 24 ? App.currentScan.icc.substring(0, 23) + "…" : (App.currentScan.icc || "")
                ToolTip.visible: chipHover.hovered; ToolTip.text: App.currentScan.icc || ""; HoverHandler { id: chipHover } }
        Badge { chip: true; text: qsTr("%1-bit").arg(App.currentScan.bits || 0) }
        Badge { chip: true; text: App.currentScan.dpi > 0 ? qsTr("%1 dpi").arg(Math.round(App.currentScan.dpi)) : qsTr("DPI unknown") }
    }
    // navigator (zoomed past fit). Scott 2026-12-18: it can be collapsed to a small button and taken off its
    // corner as a floating panel (drag its title bar; the buttons or the right-click menu dock it again), so it
    // never has to cover the part of the picture being edited. Mode and position are remembered.
    readonly property bool navWanted: !scanCanvas.atFit && App.currentScanId.length > 0
    readonly property bool navCollapsed: App.settings.navigatorCollapsed === true
    readonly property bool navFloating: App.settings.navigatorFloating === true
    function navClampX(x) { return Math.max(4, Math.min(area.width - nav.width - 4, x)) }
    function navClampY(y) { return Math.max(4, Math.min(area.height - nav.height - 4, y)) }
    Rectangle {
        id: nav
        objectName: "navigator"
        visible: area.navWanted && !area.navCollapsed
        width: 200; height: 150 + navBar.height
        // docked: bottom right corner; floating: where it was left (fractions of the canvas, kept on screen)
        x: area.navFloating ? area.navClampX((App.settings.navigatorX ?? 1) * area.width - width)
                            : area.width - width - 12
        y: area.navFloating ? area.navClampY((App.settings.navigatorY ?? 1) * area.height - height)
                            : area.height - height - 12
        color: Theme.surfaceWell
        border.color: Theme.lineSection
        // P4: read again only when the scan's picture changes (the URL carries a revision; the rotation reloads it
        // when the whole scan is turned, UX-04), never while hidden, off the UI thread, at the size it is shown
        property int rev: 0
        Connections {
            target: App
            function onScanImageChanged(id) { if (id === App.currentScanId) nav.rev++ }
            // #204: the views of one print show its boundaries' bounds and its composite (a drag: once it rests)
            function onGeometryChanged() { if (navImg.ofPrint) navSoon.restart() }
            function onCompositePreviewReady(id) { if (id === App.currentItemId && navImg.ofPrint) nav.rev++ }
        }
        Timer { id: navSoon; interval: 150; onTriggered: nav.rev++ }
        // title bar: drag to float or move; buttons to dock/float and collapse
        Rectangle {
            id: navBar
            objectName: "navigatorBar"
            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
            anchors.margins: 1
            height: 22
            color: Theme.badgeFill
            MouseArea {
                id: navDrag
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                property point grab
                property bool moved: false
                onPressed: (m) => {
                    if (m.button === Qt.RightButton) { navMenu.popup(navBar, m.x, m.y); return }
                    grab = Qt.point(m.x, m.y); moved = false
                }
                onPositionChanged: (m) => {
                    if (!pressed || !(m.buttons & Qt.LeftButton)) return
                    const p = mapToItem(area, m.x, m.y)
                    if (!moved && Math.abs(m.x - grab.x) + Math.abs(m.y - grab.y) < 4) return
                    moved = true
                    const nx = area.navClampX(p.x - grab.x - navBar.anchors.margins)
                    const ny = area.navClampY(p.y - grab.y - navBar.anchors.margins)
                    App.setSetting("navigatorX", (nx + nav.width) / area.width)
                    App.setSetting("navigatorY", (ny + nav.height) / area.height)
                    if (!area.navFloating) App.setSetting("navigatorFloating", true)
                }
                onDoubleClicked: (m) => { if (m.button === Qt.LeftButton) App.setSetting("navigatorFloating", !area.navFloating) }
            }
            Text {
                anchors.left: parent.left; anchors.leftMargin: 6; anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Navigator")
                font.pixelSize: Theme.fontCaption
                color: Theme.textPrimary
            }
            Row {
                anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                ToolBtn {
                    objectName: "navigatorFloatButton"
                    implicitWidth: 22; implicitHeight: 22; iconSize: 14
                    iconName: area.navFloating ? "dockCorner" : "floatWindow"
                    tip: area.navFloating ? qsTr("Dock in the corner") : qsTr("Float (or drag the title bar)")
                    onClicked: App.setSetting("navigatorFloating", !area.navFloating)
                }
                ToolBtn {
                    objectName: "navigatorCollapseButton"
                    implicitWidth: 22; implicitHeight: 22; iconSize: 14
                    iconName: "chevronDown"
                    tip: qsTr("Collapse navigator")
                    onClicked: App.setSetting("navigatorCollapsed", true)
                }
            }
        }
        FkMenu {
            id: navMenu
            objectName: "navigatorMenu"
            FkMenuItem { text: area.navFloating ? qsTr("Dock in the corner") : qsTr("Float"); onTriggered: App.setSetting("navigatorFloating", !area.navFloating) }
            FkMenuItem { text: qsTr("Collapse navigator"); onTriggered: App.setSetting("navigatorCollapsed", true) }
        }
        Item {
            id: navBody
            anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
            anchors.top: navBar.bottom
            Image {
                id: navImg
                objectName: "navigatorImage"
                anchors.fill: parent
                anchors.margins: 4
                // #204: the picture of what the view fits: the scan, or the print, its image area or its composite
                readonly property bool ofPrint: scanCanvas.mode !== "scan" && App.currentItemId.length > 0
                readonly property string shown: !ofPrint ? "scan/" + App.currentScanId
                    : "view" + (scanCanvas.mode === "composite" && scanCanvas.showOriginal ? "print" : scanCanvas.mode) + "/" + App.currentItemId
                source: nav.visible && App.currentScanId.length
                        ? "image://fk/" + shown + "?" + (App.currentScan.rotation || 0) + "-" + nav.rev : ""
                sourceSize: Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
                asynchronous: true
                fillMode: Image.PreserveAspectFit
                cache: false
            }
            Rectangle {
                objectName: "navigatorFrame"
                readonly property rect v: scanCanvas.navigatorView
                x: navImg.x + (navImg.width - navImg.paintedWidth) / 2 + v.x * navImg.paintedWidth
                y: navImg.y + (navImg.height - navImg.paintedHeight) / 2 + v.y * navImg.paintedHeight
                width: v.width * navImg.paintedWidth
                height: v.height * navImg.paintedHeight
                color: "transparent"
                border.color: Theme.textPrimary
                border.width: 1
            }
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                function go(m) {
                    const ox = navImg.x + (navImg.width - navImg.paintedWidth) / 2, oy = navImg.y + (navImg.height - navImg.paintedHeight) / 2
                    scanCanvas.centerOnRelative((m.x - ox) / navImg.paintedWidth, (m.y - oy) / navImg.paintedHeight)
                }
                onPressed: (m) => { if (m.button === Qt.RightButton) navMenu.popup(navBody, m.x, m.y); else go(m) }
                onPositionChanged: (m) => { if (pressed && (m.buttons & Qt.LeftButton)) go(m) }
            }
            FkButton { text: qsTr("Fit"); anchors.bottom: parent.bottom; anchors.right: parent.right; anchors.bottomMargin: 4; anchors.rightMargin: 4; implicitHeight: 24; onClicked: scanCanvas.fit() }
        }
    }
    // collapsed navigator: one small button in the corner brings it back
    FkButton {
        objectName: "navigatorRestoreButton"
        visible: area.navWanted && area.navCollapsed
        anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: 12
        implicitHeight: 26
        iconName: "navigator"
        text: qsTr("Navigator")
        ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: qsTr("Show navigator")
        onClicked: App.setSetting("navigatorCollapsed", false)
    }
    // empty state
    ColumnLayout {
        visible: App.scans.count === 0
        anchors.centerIn: parent
        spacing: 12
        Icon { Layout.alignment: Qt.AlignHCenter; name: "frame"; size: 48; color: Theme.textPrimary; opacity: 0.8 }
        Text {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Drop scans of instant prints here")
            font.pixelSize: Theme.fontDialogTitle
            color: Theme.textPrimary
        }
        Text {
            Layout.alignment: Qt.AlignHCenter
            Layout.maximumWidth: 420
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: qsTr("TIFF, JPEG, PNG, WebP, HEIC or DNG, 8 or 16 bit, any resolution. Each print is found with its real frame; the scan file is never changed. Tip: scan dark frames on a light backing.")
            font.pixelSize: Theme.fontBody
            color: Theme.textPrimary
            opacity: 0.85
        }
        FkButton { Layout.alignment: Qt.AlignHCenter; primary: true; text: qsTr("Import Scans…"); iconName: "import"; onClicked: cmd.importScans() }
    }
    // loading / error card
    Rectangle {
        objectName: "canvasStatusCard"
        visible: App.scans.count > 0 && scanCanvas.status.length > 0
        anchors.centerIn: parent
        // A-Q-L3: never wider than the canvas; a long message ("Cannot read scan: …" with a file name) wraps
        width: Math.min(parent.width - 40, Math.max(statusText.implicitWidth, actions.implicitWidth) + 40)
        height: col.implicitHeight + 24
        radius: 6
        color: Theme.badgeFill
        ColumnLayout {
            id: col
            anchors.centerIn: parent
            spacing: 8
            Text {
                id: statusText
                objectName: "canvasStatusText"
                text: scanCanvas.status
                font.pixelSize: Theme.fontBody
                color: Theme.textPrimary
                Layout.alignment: Qt.AlignHCenter
                Layout.maximumWidth: col.parent.width - 40
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                horizontalAlignment: Text.AlignHCenter
            }
            RowLayout {
                id: actions
                visible: App.currentScan.state === "missing" || App.currentScan.state === "error" || App.currentScan.state === "changed"
                Layout.alignment: Qt.AlignHCenter
                FkButton { text: qsTr("Relocate…"); onClicked: cmd.relocate() }
                FkButton { text: qsTr("Remove from project"); onClicked: cmd.removeScan(App.currentScanId) }
            }
        }
    }
}
