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
    property var info: ({})     // what these files have in common (App.sourceInfo)
    function refresh() { info = App.sourceInfo(scanIds) }
    onScanIdsChanged: refresh()
    Component.onCompleted: refresh()
    Connections {
        target: App
        function onProjectChanged() { controls.refresh() }
        function onCurrentChanged() { controls.refresh() }
    }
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
            mixedText: controls.info.mixedSource === true ? qsTr("Different sources") : ""
            onPicked: (v) => App.setCaptureSource(controls.scanIds, v)
            Accessible.name: qsTr("Photo source")
            ToolTip.visible: hovered && !popup.visible; ToolTip.delay: 600
            ToolTip.text: qsTr("How the print was digitized. Choose Phone photo for hand-held shots: its prints are found at any angle and straightened.")
        }
    }
    FkCheck {
        objectName: "phonePerspective"
        Layout.fillWidth: true
        visible: controls.info.anyPhone === true
        text: qsTr("Correct perspective")
        checked: controls.info.correctPerspective === true
        mixed: controls.info.mixedPerspective === true
        onToggled: App.setPhonePerspective(controls.scanIds, checked)
        ToolTip.visible: hovered; ToolTip.delay: 600
        ToolTip.text: qsTr("Straightens this photo's prints for export. The photo itself is not changed.")
    }
    FkCheck {
        objectName: "reduceGlare"
        Layout.fillWidth: true
        visible: controls.info.anyGlare === true
        text: qsTr("Reduce glare")
        checked: controls.info.reduceGlare === true
        mixed: controls.info.mixedGlare === true
        onToggled: App.setReduceGlare(controls.scanIds, checked)
        ToolTip.visible: hovered; ToolTip.delay: 600
        ToolTip.text: qsTr("Weakens reflections on the picture in the preview and in exports. Spots that are pure white cannot be recovered. The photo itself is not changed.")
    }
    // one picture cannot tell a light sky from a reflection: the user can show where it is
    Flow { // wraps on a narrow rail and with long labels
        id: marks
        objectName: "glareMarks"
        readonly property bool marking: controls.canvas !== null && controls.canvas.tool === "glare"
        readonly property bool wanted: controls.canvas !== null && App.currentScan.reduceGlare === true
                                       && (App.currentScan.captureSource === "copy" || App.currentScan.captureSource === "phone")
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
            visible: App.currentScan.glareMarks > 0
            text: qsTr("Remove marks")
            onClicked: App.clearGlareMarks(App.currentScanId)
        }
    }
    RowLayout {
        visible: marks.visible && App.currentScan.glareMarks > 0
        Layout.fillWidth: true
        spacing: 8
        Text {
            text: qsTr("Strength")
            font.pixelSize: Theme.fontBody
            color: Theme.textSecondary
        }
        FkSlider {
            id: strength
            objectName: "glareStrength"
            Layout.fillWidth: true
            from: 0; to: 100; stepSize: 5
            focusPolicy: Qt.StrongFocus // #172: after a click the keys move the slider, not the filmstrip
            value: Math.round((App.currentScan.glareStrength ?? 1) * 100)
            onSettled: (v) => App.setGlareStrength(App.currentScanId, v / 100)
            Accessible.name: qsTr("Glare reduction strength")
            ToolTip.visible: hovered && !pressed; ToolTip.delay: 600
            ToolTip.text: qsTr("How much of the haze found at the marked places is taken away. Bright spots stay.")
        }
        Text {
            Layout.preferredWidth: 36
            horizontalAlignment: Text.AlignRight
            text: Math.round(strength.value) + "%"
            font.pixelSize: Theme.fontBody
            color: Theme.textPrimary
        }
    }
    Text {
        objectName: "sourceAppliesTo"
        visible: controls.scanIds.length > 1
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Applies to %n selected photos.", "", controls.scanIds.length)
        font.pixelSize: Theme.fontCaption
        color: Theme.textTertiary
    }
}
