// RFC-0019: where a file comes from (not set, scan, copy shot, phone photo) and what that offers: photographs of
// prints can have glare reduced, phone photos their perspective corrected as well. Used by the library's
// information panel (all selected files) and the Edit panel (the current file).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

ColumnLayout {
    id: controls
    property var scanIds: []    // the files a change applies to
    property var info: ({})     // the shown file's captureSource, correctPerspective, reduceGlare
    property var canvas: null   // where reflections can be marked (Edit panel); null: no marking here
    property bool labelled: false // the name before the list, where no section title says it
    readonly property string source: info.captureSource || ""
    Layout.fillWidth: true
    spacing: 4
    enabled: !App.readOnly && scanIds.length > 0
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text {
            objectName: "fieldLabel"
            visible: controls.labelled
            Layout.preferredWidth: 96
            Layout.maximumWidth: 96
            text: qsTr("Photo source")
            font.pixelSize: Theme.fontBody
            color: Theme.textSecondary
            elide: Text.ElideRight
        }
        FkCombo {
            objectName: "captureSource"
            Layout.fillWidth: true
            model: [{ text: qsTr("Not set (default)"), value: "" },
                    { text: qsTr("Scanned file"), value: "scan" },
                    { text: qsTr("Copy shot"), value: "copy" },
                    { text: qsTr("Phone photo"), value: "phone" }]
            value: controls.source
            onPicked: (v) => App.setCaptureSource(controls.scanIds, v)
            Accessible.name: qsTr("Photo source")
            ToolTip.visible: hovered && !popup.visible; ToolTip.delay: 600
            ToolTip.text: qsTr("How the print was digitized. Choose Phone photo for hand-held shots: its prints are found at any angle and straightened.")
        }
    }
    FkCheck {
        objectName: "phonePerspective"
        Layout.fillWidth: true
        visible: controls.source === "phone"
        text: qsTr("Correct perspective")
        checked: controls.info.correctPerspective === true
        onToggled: App.setPhonePerspective(controls.scanIds, checked)
        ToolTip.visible: hovered; ToolTip.delay: 600
        ToolTip.text: qsTr("Straightens this photo's prints for export. The photo itself is not changed.")
    }
    FkCheck {
        objectName: "reduceGlare"
        Layout.fillWidth: true
        visible: controls.source === "copy" || controls.source === "phone"
        text: qsTr("Reduce glare")
        checked: controls.info.reduceGlare === true
        onToggled: App.setReduceGlare(controls.scanIds, checked)
        ToolTip.visible: hovered; ToolTip.delay: 600
        ToolTip.text: qsTr("Weakens reflections on the picture in the preview and in exports. Spots that are pure white cannot be recovered. The photo itself is not changed.")
    }
    // one picture cannot tell a light sky from a reflection: the user can show where it is
    Flow { // wraps on a narrow rail and with long labels
        id: marks
        objectName: "glareMarks"
        readonly property bool marking: controls.canvas !== null && controls.canvas.tool === "glare"
        readonly property bool wanted: controls.canvas !== null && controls.info.reduceGlare === true
                                       && (controls.source === "copy" || controls.source === "phone")
        onWantedChanged: if (!wanted && marking) controls.canvas.tool = "select" // the switch or the source went off
        visible: wanted
        Layout.fillWidth: true
        spacing: 8
        FkButton {
            objectName: "markGlareButton"
            text: marks.marking ? qsTr("Done marking") : qsTr("Mark reflections")
            onClicked: controls.canvas.tool = marks.marking ? "select" : "glare"
            ToolTip.visible: hovered; ToolTip.delay: 600
            ToolTip.text: qsTr("Show where the reflections are: glare is then reduced only there, and more strongly. Without marks FrameKeeper looks for them itself.")
        }
        FkButton {
            objectName: "clearGlareMarksButton"
            visible: controls.info.glareMarks > 0
            text: qsTr("Remove marks")
            onClicked: App.clearGlareMarks(App.currentScanId)
        }
    }
}
