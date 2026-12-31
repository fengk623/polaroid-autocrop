// Left rail of Edit Photos (the workspace switch on top, U019): what and which (ui-reference §2.2): Project & Files · Scans · Detection ·
// Templates · Batch. F17 (U031, pro-polish-spec §4.4): Project & Files is one name/path line (Save, Open and Import
// live in the File menu with their shortcuts; the empty canvas keeps its Import Scans… button); the job list moved
// to the activity indicator's popover (top bar, ActivityIndicator.qml).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

Rectangle {
    id: rail
    required property var cmd
    property var canvas: null
    color: Theme.surfacePanel

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        // header
        Item {
            Layout.fillWidth: true
            implicitHeight: Theme.railHeader
            // UX-05/06 (U019): the workspace switch where the "Project" title was (the requirement's place)
            WorkspaceSwitch {
                objectName: "editWorkspaceSwitch"
                anchors.left: parent.left
                anchors.leftMargin: Theme.padding
                anchors.verticalCenter: parent.verticalCenter
            }
        }
        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: col.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            ColumnLayout {
                id: col
                width: rail.width
                spacing: 0

                Section {
                    // UX-06 part 2 (U021): what is being edited and its files; opening and managing libraries and
                    // projects lives in the Library workspace (and the File menu)
                    title: App.isLibrary ? qsTr("Library") : qsTr("Project & Files")
                    sectionKey: "editLeft.project"
                    note: App.dirty ? qsTr("unsaved") : ""
                    // one line: the name, then where it is saved (full path in the tooltip); "unsaved" is the note
                    RowLayout {
                        objectName: "projectLine"
                        Layout.fillWidth: true
                        spacing: Theme.spacingSm
                        Text {
                            objectName: "projectName"
                            // #120: a fractional text width rounded down by the layout cut "Untitled" to "Untitl…"
                            Layout.maximumWidth: Math.ceil(implicitWidth) + 1
                            Layout.fillWidth: true
                            text: App.projectName + (App.readOnly ? "  " + qsTr("(read-only)") : "")
                            font.pixelSize: Theme.fontBody
                            color: Theme.textPrimary
                            elide: Text.ElideRight
                        }
                        Text {
                            objectName: "projectPath"
                            visible: App.projectPath.length > 0
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: App.projectPath
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textTertiary
                            elide: Text.ElideMiddle
                            HoverHandler { id: pathHover }
                            ToolTip.visible: pathHover.hovered
                            ToolTip.text: App.projectPath
                            ToolTip.delay: 600
                        }
                    }
                }

                Section {
                    id: scansSec
                    title: qsTr("Scans")
                    sectionKey: "editLeft.scans"
                    note: App.counts.scans > 0 ? qsTr("%1 scans · %2 prints").arg(App.counts.scans).arg(App.counts.prints) : ""
                    Text {
                        visible: App.scans.count === 0
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: qsTr("Drop TIFF, JPEG, PNG, WebP, HEIC or DNG scans here or use File ▸ Import Scans… (%1). Scans are never modified.").arg(cmd.mod + "I")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.textTertiary
                    }
                    ListView {
                        id: scanList
                        visible: App.scans.count > 0
                        Layout.fillWidth: true
                        Layout.leftMargin: -Theme.rowInset
                        Layout.rightMargin: -Theme.rowInset
                        implicitHeight: Math.min(Math.max(52, count * 52), 312)
                        clip: true
                        model: App.scans
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar {}
                        delegate: AbstractButton {
                            id: row
                            required property string scanId
                            required property string name
                            required property string path
                            required property string sizeText
                            required property string depthText
                            required property string state
                            required property string error
                            required property string thumb
                            required property int itemCount
                            required property int needReview
                            required property bool current
                            required property bool selected
                            // audit-perf #3: a project opens its scans when shown; the row asks for its thumbnail
                            // only while it is on screen: the edit workspace's views stay alive behind the library (U020)
                            Component.onCompleted: if (visible) App.libraryRequestThumb(scanId)
                            onVisibleChanged: if (visible) App.libraryRequestThumb(scanId)
                            width: ListView.view.width
                            height: 52
                            hoverEnabled: true
                            Accessible.name: name
                            onClicked: App.selectScan(scanId) // the keyboard; the mouse: below, with its modifiers (#161)
                            MouseArea {
                                objectName: "scanRowMouse"
                                anchors.fill: parent
                                anchors.rightMargin: row.hovered && !App.readOnly ? 28 : 0 // the remove button
                                z: 1
                                onClicked: (m) => App.selectScanInList(row.scanId, (m.modifiers & Qt.ShiftModifier) !== 0,
                                                                       (m.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0)
                            }
                            background: Rectangle {
                                color: row.selected ? Theme.selectionFill : (row.hovered ? Theme.hoverOverlay : "transparent")
                                Rectangle { visible: row.current; width: 3; height: parent.height; color: Theme.accent }
                            }
                            contentItem: RowLayout {
                                spacing: 8
                                Item { width: 6 }
                                Rectangle {
                                    Layout.preferredWidth: 40
                                    Layout.preferredHeight: 40
                                    color: Theme.surfaceWell
                                    Image {
                                        objectName: "scanListThumb"
                                        anchors.fill: parent
                                        source: row.thumb
                                        fillMode: Image.PreserveAspectFit
                                        // U038d (audit-perf #5): read and scaled on the image loader thread; the picture stays until the
                                        // next revision is ready, and a cell scrolled back into view takes it from the pixmap cache at once
                                        asynchronous: true
                                        retainWhileLoading: true
                                        cache: true
                                    }
                                    NoPrintsBadge {
                                        visible: row.state === "ready" && row.itemCount === 0
                                        anchors.right: parent.right
                                        anchors.bottom: parent.bottom
                                        anchors.margins: -3
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Text {
                                        Layout.fillWidth: true
                                        text: row.name
                                        font.pixelSize: Theme.fontBody
                                        color: Theme.textPrimary
                                        elide: Text.ElideMiddle
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        font.pixelSize: Theme.fontCaption
                                        color: row.state === "error" || row.state === "missing" || row.state === "changed" ? Theme.error
                                               : (row.current ? Theme.textSecondary : Theme.textTertiary)
                                        elide: Text.ElideRight
                                        text: row.state === "detecting" ? qsTr("Detecting…")
                                              : row.state === "loading" ? qsTr("Opening…")
                                              : row.state === "missing" ? qsTr("Missing — Relocate…")
                                              : row.state === "error" || row.state === "changed" ? row.error
                                              : row.sizeText + " · " + row.depthText + " · "
                                                + qsTr("%n print(s)", "", row.itemCount)
                                                + (row.needReview > 0 ? " · " + qsTr("%1 to review").arg(row.needReview) : "")
                                    }
                                }
                                ToolBtn {
                                    iconName: "close"
                                    tip: qsTr("Remove from project (the file is not touched)")
                                    implicitWidth: 24; implicitHeight: 24
                                    visible: row.hovered && !App.readOnly
                                    onClicked: cmd.removeScan(row.scanId)
                                }
                                Item { width: 4 }
                            }
                            TapHandler {
                                acceptedButtons: Qt.RightButton
                                onTapped: scanMenu.popup()
                            }
                            FkMenu {
                                id: scanMenu
                                FkMenuItem { enabled: !App.readOnly; text: qsTr("Detect again"); onTriggered: cmd.detectAgain(row.scanId) }
                                FkMenuItem { text: qsTr("Rotate Whole Scan 90° Counterclockwise"); onTriggered: App.rotateScan(row.scanId, -1) }
                                FkMenuItem { text: qsTr("Rotate Whole Scan 90° Clockwise"); onTriggered: App.rotateScan(row.scanId, 1) }
                                FkMenuItem { objectName: "revealScan"; text: App.platform === "macos" ? qsTr("Show in Finder") : qsTr("Show in Explorer"); onTriggered: App.revealInFileManager(row.path) }
                                FkMenuItem { enabled: !App.readOnly; text: qsTr("Remove from project"); onTriggered: cmd.removeScan(row.scanId) }
                            }
                        }
                    }
                    FkButton {
                        visible: App.scans.count > 0 && App.currentScan.state === "missing"
                        text: qsTr("Relocate…")
                        onClicked: cmd.relocate()
                    }
                }

                Section {
                    title: qsTr("Detection")
                    sectionKey: "editLeft.detection"
                    // M-8: the DPI detection used; when it differs from the file's (estimated from the print size) it says so
                    note: !(App.currentScan.dpiUsed > 0) ? ""
                          : (App.currentScan.dpi > 0 && Math.abs(App.currentScan.dpiUsed - App.currentScan.dpi) > 0.02 * App.currentScan.dpi)
                            ? qsTr("≈ %1 dpi (from the print size)").arg(Math.round(App.currentScan.dpiUsed))
                            : qsTr("%1 dpi").arg(Math.round(App.currentScan.dpiUsed))
                    // RFC-0019: where this file comes from, and its switches
                    SourceControls {
                        objectName: "editSource"
                        labelled: true
                        canvas: rail.canvas
                        visible: App.currentScanId.length > 0
                        // the files of all selected prints, as in the library
                        scanIds: (App.selectedItemIds, App.currentScanId, App.selectedScanIds())
                    }
                    // UX-01: the current scan's count (or, without a scan, the default for new scans).
                    // Automatic: the number is greyed out and shows the prints found; the manual value is kept.
                    FkCheck {
                        id: autoCountCheck
                        objectName: "autoCountCheck"
                        readonly property bool hasScan: App.currentScanId.length > 0
                        text: qsTr("Count prints automatically")
                        checked: hasScan ? App.currentScan.autoCount === true : App.settings.autoCount === true
                        onToggled: {
                            if (hasScan) App.setScanCounts(App.selectedScanIds(), checked, 0)
                            else App.setSetting("autoCount", checked)
                        }
                    }
                    FieldRow {
                        label: autoCountCheck.checked && autoCountCheck.hasScan ? qsTr("Prints found") : qsTr("Prints per scan")
                        FkSpin {
                            id: countSpin
                            objectName: "countSpin"
                            enabled: !autoCountCheck.checked
                            from: autoCountCheck.checked ? 0 : 1
                            to: autoCountCheck.checked ? 999 : 12 // a photo of a table can show more than a scanner holds
                            value: autoCountCheck.checked && autoCountCheck.hasScan ? (App.currentScan.itemCount || 0)
                                 : autoCountCheck.hasScan ? (App.currentScan.expectedCount || 1) : (App.settings.expectedCount || 1)
                            onValueModified: {
                                if (autoCountCheck.hasScan) App.setScanCounts(App.selectedScanIds(), false, value)
                                else App.setSetting("expectedCount", value)
                            }
                        }
                    }
                    // UX-04: turns the whole scan view (every print follows); the file and the boundaries are not changed
                    FieldRow {
                        label: qsTr("Whole scan")
                        ToolBtn { objectName: "scanRotateLeft"; iconName: "rotateLeft"; tip: qsTr("Rotate Whole Scan 90° Counterclockwise"); enabled: App.currentScanId.length > 0; onClicked: App.rotateScan(App.currentScanId, -1) }
                        Text { text: (App.currentScan.rotation || 0) + "°"; font.pixelSize: Theme.fontBody; color: Theme.textPrimary; Layout.preferredWidth: 36; horizontalAlignment: Text.AlignHCenter }
                        ToolBtn { objectName: "scanRotateRight"; iconName: "rotateRight"; tip: qsTr("Rotate Whole Scan 90° Clockwise"); enabled: App.currentScanId.length > 0; onClicked: App.rotateScan(App.currentScanId, 1) }
                    }
                    FieldRow {
                        label: qsTr("Method")
                        FkCombo {
                            id: methodCombo
                            objectName: "methodCombo"
                            Layout.fillWidth: true
                            model: [{ text: qsTr("Automatic"), value: "" }].concat(App.templates.map(t => ({ text: qsTr("Template: %1").arg(t), value: t })))
                            value: ""
                            // A-Q-L8: the choice is kept by value (a template saved or deleted rebuilds the list)
                            onPicked: (v) => value = v
                        }
                    }
                    Repeater {
                        model: cmd.warningsShown(App.currentScan.warnings || [])
                        Text {
                            objectName: "scanWarning"
                            required property string modelData
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: "⚠ " + cmd.warningText(modelData)
                            font.pixelSize: Theme.fontCaption
                            color: Theme.warning
                        }
                    }
                    // FK-009 (ja on Windows): the two buttons side by side were wider than the 254 px rail; they wrap
                    Flow {
                        Layout.fillWidth: true
                        spacing: 6
                        FkButton {
                            text: qsTr("Detect again")
                            iconName: "detect"
                            enabled: App.currentScanId.length > 0
                            onClicked: cmd.detectChosen(methodCombo.currentValue)
                        }
                        FkButton {
                            objectName: "correctPerspectiveButton"
                            visible: App.currentScan.captureSource !== "phone" // there it is a switch, above
                            text: qsTr("Correct perspective")
                            enabled: App.currentScanId.length > 0 && App.currentScan.state !== "detecting"
                            onClicked: cmd.correctChosen()
                            ToolTip.visible: hovered; ToolTip.delay: 600
                            ToolTip.text: qsTr("For photos of prints: finds prints at any angle and straightens them for export")
                        }
                        FkButton {
                            text: qsTr("All scans")
                            enabled: App.counts.scans > 1
                            onClicked: cmd.detectAll(methodCombo.currentValue)
                        }
                    }
                }

                Section {
                    title: qsTr("Templates")
                    sectionKey: "editLeft.templates"
                    defaultExpanded: false
                    note: App.templates.length ? App.templates.length.toString() : ""
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: qsTr("A template stores the print positions of a scanning jig and reuses them for later scans.")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.textTertiary
                    }
                    Repeater {
                        model: App.templates
                        RowLayout {
                            required property string modelData
                            Layout.fillWidth: true
                            Text { text: modelData; font.pixelSize: Theme.fontBody; color: Theme.textPrimary; Layout.fillWidth: true; elide: Text.ElideRight }
                            ToolBtn { iconName: "trash"; tip: qsTr("Delete template"); implicitWidth: 24; implicitHeight: 24; onClicked: App.deleteTemplate(modelData) }
                        }
                    }
                    FkButton {
                        text: qsTr("Save current layout…")
                        enabled: App.currentScan.itemCount > 0
                        onClicked: cmd.saveTemplate()
                    }
                }

                Section {
                    title: qsTr("Batch")
                    sectionKey: "editLeft.batch"
                    note: qsTr("%1 prints · %2 excluded · %3 to review").arg(App.counts.prints).arg(App.counts.excluded).arg(App.counts.needReview)
                    FkButton { text: qsTr("Export all image areas…"); iconName: "export"; enabled: App.counts.prints > 0; onClicked: cmd.exportImageAreas([]) }
                    FkButton { text: qsTr("Relink graded files…"); iconName: "relink"; enabled: App.counts.prints > 0; onClicked: cmd.relink() }
                    FkButton { text: qsTr("Export all finals…"); iconName: "frame"; enabled: App.counts.relinked > 0; onClicked: cmd.exportFinal([]) }
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        font.pixelSize: Theme.fontCaption
                        color: Theme.textTertiary
                        text: qsTr("Exported %1 · relinked %2 · final %3").arg(App.counts.exported).arg(App.counts.relinked).arg(App.counts.finals)
                    }
                }

                Item { Layout.fillHeight: true }
            }
        }
    }
}
