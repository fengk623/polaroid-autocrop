// Export image areas: scope, folder, prints nobody reviewed that are not of high confidence listed before
// writing (F04/F05, W-12).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

FkDialog {
    id: d
    property var ids: []
    property var plan: ({})
    property bool fullPrint: false
    signal chooseFolder()
    title: fullPrint ? qsTr("Export full prints") : qsTr("Export image areas")
    function openFor(list, full) {
        ids = list
        fullPrint = full
        plan = App.prepareExport(list, full)
        depthBox.checked = false
        open()
    }
    // M9: "Choose…" changes the folder while the dialog is open: show where the files will really go
    Connections {
        target: App
        enabled: d.visible
        function onSettingsChanged() { d.plan = App.prepareExport(d.ids, d.fullPrint) }
    }
    contentItem: ColumnLayout {
        spacing: 10
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.fontBody
            color: Theme.textPrimary
            text: qsTr("%n print(s) will be written as %1.", "", d.plan.count || 0).arg((App.settings.exportFormat || "tif").toUpperCase())
        }
        // FK-010: the real output of the first print, from the core's plan
        Text {
            readonly property var p: d.plan.plan || ({})
            visible: p.width !== undefined
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.fontCaption
            color: Theme.textSecondary
            text: visible ? qsTr("First print: %1 × %2 px, %3-bit, %4 channel(s), %5 · %6")
                              .arg(p.width).arg(p.height).arg(p.bits).arg(p.channels).arg(p.icc || qsTr("untagged")).arg(p.geometry)
                            + (p.bitExact ? " · " + qsTr("pixels identical to the scan") : " · " + qsTr("not identical: %1").arg((p.reasons || []).join(qsTr("; "))))
                            + ((p.notes || []).length ? " · " + p.notes.join(qsTr("; ")) : "")
                          : ""
        }
        RowLayout {
            Layout.fillWidth: true
            Text { text: qsTr("Folder"); font.pixelSize: Theme.fontBody; color: Theme.textSecondary }
            Text { objectName: "exportFolderText"; Layout.fillWidth: true; text: d.plan.folder || ""; elide: Text.ElideMiddle; font.pixelSize: Theme.fontCaption; color: Theme.textPrimary }
            FkButton { text: qsTr("Choose…"); onClicked: d.chooseFolder() }
        }
        FkCheck {
            // FK-010: reducing 16-bit data needs an explicit yes
            id: depthBox
            visible: d.plan.reducesDepth === true
            text: qsTr("Write 8 bits per channel from 16-bit scans (JPEG or the 8-bit setting); the extra precision is lost")
        }
        ColumnLayout {
            visible: (d.plan.unreviewed || []).length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 4
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: Theme.fontBody
                color: Theme.error
                // W-12 (#70): "check recommended" prints nobody reviewed are named too, each with its status
                text: qsTr("These prints haven’t been reviewed, and their detected edges may be off:")
            }
            // M12: a long list scrolls (40 such prints pushed the buttons out of the window)
            ListView {
                objectName: "exportUnreviewed"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredHeight: Math.min(contentHeight, 160)
                Layout.minimumHeight: Math.min(contentHeight, 48)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                model: d.plan.unreviewed || []
                delegate: Text { required property var modelData; width: ListView.view.width; elide: Text.ElideRight; text: "⚠ " + modelData.label + " · " + (modelData.status ? modelData.status + " · " : "") + modelData.scan; font.pixelSize: Theme.fontCaption; color: Theme.textSecondary }
            }
        }
        // U036: the explanation folds away so it never pushes the buttons down (spec §4.14)
        FkDetails {
            Layout.fillWidth: true
            text: qsTr("Existing files are never overwritten: a new version number is used instead. Only the image files are written; the project keeps a record of each export so graded files can be relinked later. Save the project before closing.")
        }
        FkButtonRow {
            Layout.fillWidth: true
            dialog: d
            primaryName: "exportConfirm"
            primaryText: (d.plan.unreviewed || []).length > 0 ? qsTr("Export Anyway") : qsTr("Export")
            primaryEnabled: d.plan.reducesDepth !== true || depthBox.checked
            onAccepted: {
                d.close()
                if (d.fullPrint) App.exportFullPrints(d.ids, depthBox.checked)
                else App.exportImageAreas(d.ids, depthBox.checked)
            }
        }
    }
}
