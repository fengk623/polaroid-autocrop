// Help ▸ Problem Report (Scott 2026-12-18): what went wrong last, in a form anyone can copy or screenshot and
// send. The text comes from Diag.report(): version, system, the last crash, the log's last lines.
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

FkDialog {
    id: d
    objectName: "problemReportDialog"
    title: qsTr("Problem Report")
    width: Math.min(720, (parent ? parent.width : 800) - 80)
    property string reportText: ""
    property bool copied: false
    function show() { reportText = Diag.report(200); copied = false; open() }
    contentItem: ColumnLayout {
        spacing: 8
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.fontBody
            color: Theme.textPrimary
            text: Diag.previousSessionAbnormal
                  ? qsTr("FrameKeeper did not close normally last time (it crashed, froze or was forced to quit). If it happens again, copy this report and send it with a short note of what you were doing.")
                  : qsTr("If FrameKeeper crashes, freezes or something does not work, copy this report and send it with a short note of what you were doing. It holds no pictures, only the app's own messages.")
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: 320
            clip: true
            TextArea {
                objectName: "problemReportText"
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.WrapAnywhere
                font.family: "monospace"
                font.pixelSize: Theme.fontCaption
                color: Theme.textPrimary
                text: d.reportText
                background: Rectangle { color: Theme.surfaceWell; border.color: Theme.lineSection }
            }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WrapAnywhere
            font.pixelSize: Theme.fontCaption
            color: Theme.textTertiary
            text: qsTr("Log folder: %1").arg(Diag.logFolder)
        }
        FkButtonRow {
            Layout.fillWidth: true
            dialog: d
            primaryName: "problemReportCopy"
            primaryText: d.copied ? qsTr("Copied") : qsTr("Copy Report")
            alternateText: qsTr("Open Log Folder")
            cancelText: qsTr("Close")
            onAccepted: { Diag.copyReport(); d.copied = true }
            onAlternate: Diag.openLogFolder()
        }
    }
}
