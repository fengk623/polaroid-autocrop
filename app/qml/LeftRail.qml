// Left rail of Edit Photos (the workspace switch on top, U019): what and which (ui-reference §2.2): Project & Files · Scans · Detection ·
// Templates · Batch · Jobs.
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

Rectangle {
    id: rail
    required property var cmd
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
                anchors.left: parent.left
                anchors.leftMargin: 12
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
                    Text {
                        Layout.fillWidth: true
                        text: App.projectName + (App.readOnly ? "  " + qsTr("(read-only)") : "")
                        font.pixelSize: Theme.fontBody
                        color: Theme.textPrimary
                        elide: Text.ElideRight
                    }
                    Text {
                        visible: App.projectPath.length > 0
                        Layout.fillWidth: true
                        text: App.projectPath
                        font.pixelSize: Theme.fontCaption
                        color: Theme.textTertiary
                        elide: Text.ElideMiddle
                    }
                    RowLayout {
                        spacing: 6
                        FkButton { text: qsTr("Import…"); iconName: "import"; onClicked: cmd.importScans() }
                        FkButton { text: qsTr("Folder…"); iconName: "folder"; onClicked: cmd.importFolder() }
                    }
                    RowLayout {
                        spacing: 6
                        FkButton { objectName: "editSave"; text: qsTr("Save"); iconName: "save"; enabled: !App.readOnly; onClicked: cmd.save() }
                        FkButton {
                            objectName: "editToLibrary"
                            text: qsTr("Libraries…")
                            onClicked: App.setSetting("workspace", "library")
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
                        text: qsTr("Drop TIFF scans here or use Import. Scans are never modified.")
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
                            width: ListView.view.width
                            height: 52
                            hoverEnabled: true
                            Accessible.name: name
                            onClicked: App.selectScan(scanId)
                            background: Rectangle {
                                color: row.current ? Theme.selectionFill : (row.hovered ? Theme.hoverOverlay : "transparent")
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
                                        anchors.fill: parent
                                        source: row.thumb
                                        fillMode: Image.PreserveAspectFit
                                        cache: false
                                        asynchronous: false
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
                    note: App.currentScan.dpiUsed > 0 ? qsTr("%1 dpi").arg(Math.round(App.currentScan.dpiUsed)) : ""
                    // UX-01: the current scan's count (or, without a scan, the default for new scans).
                    // Automatic: the number is greyed out and shows the prints found; the manual value is kept.
                    FkCheck {
                        id: autoCountCheck
                        objectName: "autoCountCheck"
                        readonly property bool hasScan: App.currentScanId.length > 0
                        text: qsTr("Count prints automatically")
                        checked: hasScan ? App.currentScan.autoCount === true : App.settings.autoCount === true
                        onToggled: {
                            if (hasScan) App.setScanCount(App.currentScanId, checked, App.currentScan.expectedCount)
                            else App.setSetting("autoCount", checked)
                        }
                    }
                    FieldRow {
                        label: autoCountCheck.checked && autoCountCheck.hasScan ? qsTr("Prints found") : qsTr("Prints per scan")
                        FkSpin {
                            id: countSpin
                            objectName: "countSpin"
                            enabled: !autoCountCheck.checked
                            from: autoCountCheck.checked ? 0 : 1; to: 12
                            value: autoCountCheck.checked && autoCountCheck.hasScan ? (App.currentScan.itemCount || 0)
                                 : autoCountCheck.hasScan ? App.currentScan.expectedCount : App.settings.expectedCount
                            onValueModified: {
                                if (autoCountCheck.hasScan) App.setScanCount(App.currentScanId, false, value)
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
                            Layout.fillWidth: true
                            model: [{ text: qsTr("Automatic"), value: "" }].concat(App.templates.map(t => ({ text: qsTr("Template: %1").arg(t), value: t })))
                            value: ""
                        }
                    }
                    Repeater {
                        model: App.currentScan.warnings || []
                        Text {
                            required property string modelData
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: "⚠ " + cmd.warningText(modelData)
                            font.pixelSize: Theme.fontCaption
                            color: Theme.warning
                        }
                    }
                    RowLayout {
                        spacing: 6
                        FkButton {
                            text: qsTr("Detect again")
                            iconName: "detect"
                            enabled: App.currentScanId.length > 0
                            onClicked: cmd.detectAgain(App.currentScanId, methodCombo.currentValue)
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

                Section {
                    title: qsTr("Jobs")
                    sectionKey: "editLeft.jobs"
                    note: App.jobs.count > 0 ? App.jobs.count.toString() : ""
                    Text {
                        visible: App.jobs.count === 0
                        text: qsTr("No jobs")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.textTertiary
                    }
                    Repeater {
                        model: App.jobs
                        ColumnLayout {
                            required property int jobId
                            required property string title
                            required property real progress
                            required property string state
                            required property real elapsed
                            required property string message
                            readonly property bool active: state === "queued" || state === "running"
                            Layout.fillWidth: true
                            spacing: 2
                            RowLayout {
                                Layout.fillWidth: true
                                Text {
                                    Layout.fillWidth: true
                                    text: title
                                    elide: Text.ElideRight
                                    font.pixelSize: Theme.fontCaption
                                    color: active ? Theme.textPrimary : Theme.textTertiary
                                }
                                Text {
                                    // every job ends in exactly one state (RFC-0010 §Task safety)
                                    text: state === "queued" ? qsTr("queued")
                                          : state === "running" ? Math.round(progress * 100) + " %"
                                          : state === "cancelled" ? qsTr("cancelled")
                                          : state === "failed" ? qsTr("failed")
                                          : state === "outdated" ? qsTr("outdated, not applied")
                                          : qsTr("done %1 s").arg(elapsed.toFixed(1))
                                    font.pixelSize: Theme.fontCaption
                                    font.features: { "tnum": 1 }
                                    color: state === "failed" ? Theme.error : Theme.textTertiary
                                }
                                ToolBtn {
                                    visible: active
                                    iconName: "close"; tip: qsTr("Cancel")
                                    implicitWidth: 22; implicitHeight: 22
                                    onClicked: cmd.cancelJob(jobId)
                                }
                            }
                            Text {
                                visible: state === "failed" && message.length > 0
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: message
                                font.pixelSize: Theme.fontCaption
                                color: Theme.error
                            }
                            Rectangle {
                                visible: state === "running"
                                Layout.fillWidth: true
                                height: 3
                                color: Theme.surfaceWell
                                Rectangle { width: parent.width * progress; height: 3; color: Theme.accent }
                            }
                        }
                    }
                    FkButton { visible: App.jobs.count > 0; text: qsTr("Clear finished"); onClicked: App.jobs.clearFinished() }
                }
                Item { Layout.fillHeight: true }
            }
        }
    }
}
