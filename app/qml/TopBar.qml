// Top bar (40, centre column, ui-reference §4.1, pro-polish-spec §4.2): [workspace switch] │ tools │ breadcrumb ·
// activity (flex) │ Compare · Overlays │ Scan · Print · Image · Composite │ zoom. F17 A8 (U031): no file buttons —
// Import, Export and Relink live in the File menu with their shortcuts and in the left rail's Batch section. A4: when
// the left rail is hidden the workspace switch shows at the leading edge (Main.qml sets showWorkspaceSwitch). A5:
// the activity indicator sits at the trailing end of the status area. UX-06: the view switch sits between the
// overlays button (eye) and the zoom field. When the column is narrow the bar gives up, in this order, the wide
// view switch (a menu button with the same four views) and the − / + buttons (zoom field menu, shortcuts); the
// order eye → view → zoom never changes and nothing runs under the rails.
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

Rectangle {
    id: bar
    required property var canvas
    required property var cmd
    implicitHeight: Theme.topBar
    color: Theme.surfacePanel

    property bool showWorkspaceSwitch: false

    // ---- how much fits (0 everything · 1 compact view switch · 2 no − / +)
    readonly property int lastLevel: 2
    readonly property int margins: 2 * (Theme.padding - 6)
    readonly property real switchW: showWorkspaceSwitch ? switchCluster.implicitWidth : 0
    readonly property real toolsW: toolCluster.implicitWidth
    readonly property real activityW: activity.visible ? activity.implicitWidth + Theme.gap : 0
    readonly property real togglesW: toggleCluster.implicitWidth
    readonly property real viewW: viewSwitch.implicitWidth
    readonly property real viewCompactW: viewMenu.implicitWidth
    readonly property real zoomW: zoomField.implicitWidth + 2 * (Theme.hit + Theme.gap)
    readonly property real zoomCompactW: zoomField.implicitWidth
    // items in the row (status included): gaps between them; the status area keeps room for the activity
    function needed(view, zoom) {
        const n = (showWorkspaceSwitch ? 1 : 0) + 5
        return margins + switchW + toolsW + activityW + togglesW + view + zoom + (n - 1) * Theme.clusterGap
    }
    // the widths each level needs (self-test observation)
    readonly property var neededWidths: [needed(viewW, zoomW), needed(viewCompactW, zoomW), needed(viewCompactW, zoomCompactW)]
    readonly property int level: needed(viewW, zoomW) <= width ? 0 : needed(viewCompactW, zoomW) <= width ? 1 : 2

    // A8: scan › print · size · bit depth (the print's outer size; without a print the scan's)
    readonly property bool hasScan: (App.currentScan.name || "").length > 0
    readonly property bool hasPrint: hasScan && (App.currentItem.label || "").length > 0
    readonly property string crumbScan: hasScan ? App.currentScan.name : ""
    readonly property string crumbTail: !hasScan ? ""
        : (hasPrint ? "›  " + App.currentItem.label + "  ·  " + Math.round(App.currentItem.outerWidthPx) + " × " + Math.round(App.currentItem.outerHeightPx)
                    : "·  " + App.currentScan.width + " × " + App.currentScan.height)
          + "  ·  " + qsTr("%1-bit").arg(App.currentScan.bits)

    readonly property var modes: [
        { text: qsTr("Scan"), value: "scan", tip: qsTr("Whole scan (1)") },
        { text: qsTr("Print"), value: "print", tip: qsTr("Full print with its real frame (2)") },
        { text: qsTr("Image"), value: "image", tip: qsTr("Image area (3)") },
        { text: qsTr("Composite"), value: "composite", tip: qsTr("Graded image inside the real frame (4)") }
    ]

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.padding - 6
        anchors.rightMargin: Theme.padding - 6
        spacing: Theme.clusterGap

        Row {
            id: switchCluster
            objectName: "topBarSwitch"
            visible: bar.showWorkspaceSwitch
            spacing: Theme.clusterGap
            WorkspaceSwitch {
                objectName: "topBarWorkspaceSwitch"
                anchors.verticalCenter: parent.verticalCenter
            }
            Rectangle { width: 1; height: 20; anchors.verticalCenter: parent.verticalCenter; color: Theme.lineSection }
        }
        Row {
            id: toolCluster
            objectName: "topBarTools"
            spacing: Theme.gap
            ToolBtn { iconName: "select"; tip: qsTr("Select"); shortcutText: "V"; active: canvas.tool === "select"; onClicked: canvas.tool = "select" }
            ToolBtn { iconName: "hand"; tip: qsTr("Hand"); shortcutText: "H"; active: canvas.tool === "hand" || canvas.spaceHeld; onClicked: canvas.tool = "hand" }
            ToolBtn { objectName: "toolOuter"; iconName: "outer"; tip: qsTr("Edit Outer"); shortcutText: "O"; active: canvas.tool === "outer"; onClicked: canvas.tool = "outer" }
            ToolBtn { objectName: "toolInner"; iconName: "inner"; tip: qsTr("Edit Inner"); shortcutText: "I"; active: canvas.tool === "inner"; onClicked: canvas.tool = "inner" }
        }
        // status: the breadcrumb (scan name elided first, then the tail) and the activity indicator at its end
        Item {
            id: status
            objectName: "topBarStatus"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: bar.activityW
            Layout.preferredWidth: 0
            readonly property real crumbRoom: Math.max(0, width - bar.activityW)
            Text {
                id: crumbScanText
                objectName: "breadcrumbScan"
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                readonly property real room: status.crumbRoom - crumbTailText.width - Theme.spacingSm
                // too narrow for a useful part of the name: the tail alone (the rails show the scan)
                visible: text.length > 0 && room >= 40
                width: Math.max(0, Math.min(implicitWidth, room))
                elide: Text.ElideMiddle
                font.pixelSize: Theme.fontCaption
                color: Theme.textSecondary
                text: bar.crumbScan
            }
            Text {
                id: crumbTailText
                objectName: "breadcrumbTail"
                anchors.left: crumbScanText.visible ? crumbScanText.right : parent.left
                anchors.leftMargin: crumbScanText.visible ? Theme.spacingSm : 0
                anchors.verticalCenter: parent.verticalCenter
                visible: text.length > 0 && status.crumbRoom >= 40
                width: Math.min(implicitWidth, status.crumbRoom)
                elide: Text.ElideRight
                font.pixelSize: Theme.fontCaption
                color: Theme.textSecondary
                text: bar.crumbTail
            }
            ActivityIndicator {
                id: activity
                objectName: "activityEdit"
                cmd: bar.cmd
                popoverEdge: "right"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
            }
        }
        Row {
            id: toggleCluster
            objectName: "topBarToggles"
            spacing: Theme.gap
            ToolBtn {
                iconName: "compare"; tip: qsTr("Compare split"); shortcutText: "Y"
                enabled: canvas.mode === "composite" && App.currentItem.relinked === true
                active: canvas.compare
                onClicked: canvas.compare = !canvas.compare
            }
            ToolBtn {
                objectName: "overlaysButton"
                iconName: "eye"; tip: qsTr("Show/Hide Overlays"); shortcutText: cmd.shiftMod + "H"
                active: canvas.showOverlays
                onClicked: canvas.showOverlays = !canvas.showOverlays
            }
        }
        // UX-06: between the eye and the zoom field; wide = segmented, narrow = a menu button with the same views
        Segmented {
            id: viewSwitch
            objectName: "viewSwitch"
            visible: bar.level < 1
            value: canvas.mode
            model: bar.modes
            onActivated: (v) => canvas.mode = v
        }
        FkCombo {
            id: viewMenu
            objectName: "viewSwitchCompact"
            visible: bar.level >= 1
            implicitWidth: Math.max(96, implicitContentWidth + 36)
            Accessible.name: qsTr("View")
            ToolTip.visible: hovered
            ToolTip.text: qsTr("View: Scan (1) · Print (2) · Image (3) · Composite (4)")
            ToolTip.delay: 600
            model: bar.modes
            value: canvas.mode
            onPicked: (v) => canvas.mode = v
        }
        Row {
            id: zoomCluster
            objectName: "topBarZoom"
            spacing: Theme.gap
            AbstractButton {
                id: zoomField
                objectName: "zoomField"
                focusPolicy: Qt.TabFocus // as ToolBtn: a click leaves the keyboard focus where it was
                implicitWidth: 56
                implicitHeight: Theme.controlH
                anchors.verticalCenter: parent.verticalCenter
                Accessible.name: qsTr("Zoom")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Zoom")
                ToolTip.delay: 600
                hoverEnabled: true
                onClicked: zoomMenu.open()
                // A-Q-L14: hover, pressed and keyboard focus as FkButton
                background: Rectangle {
                    radius: Theme.radius
                    color: Theme.controlFill
                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radius
                        color: zoomField.down ? Theme.pressedOverlay : (zoomField.hovered ? Theme.hoverOverlay : "transparent")
                    }
                    Rectangle {
                        visible: zoomField.visualFocus
                        anchors.fill: parent
                        anchors.margins: -2
                        radius: Theme.radius + 2
                        color: "transparent"
                        border.color: Theme.accent
                        border.width: 2
                    }
                }
                contentItem: Text {
                    text: Math.round(canvas.zoomPercent * 10) / 10 + " %"
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: Theme.fontBody
                    font.features: { "tnum": 1 }
                    color: Theme.textPrimary
                }
                FkMenu {
                    id: zoomMenu
                    y: zoomField.height
                    minWidth: 120
                    FkMenuItem { text: qsTr("Fit"); onTriggered: canvas.fit() }
                    Repeater {
                        model: [25, 50, 100, 200, 400, 800]
                        FkMenuItem { required property int modelData; text: modelData + " %"; onTriggered: canvas.zoomTo(modelData) }
                    }
                }
            }
            ToolBtn { visible: bar.level < 2; iconName: "zoomOut"; tip: qsTr("Zoom Out"); shortcutText: cmd.mod + "-"; onClicked: canvas.zoomStep(-1) }
            ToolBtn { visible: bar.level < 2; iconName: "zoomIn"; tip: qsTr("Zoom In"); shortcutText: cmd.mod + "="; onClicked: canvas.zoomStep(1) }
        }
    }
    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.lineRegion }
}
