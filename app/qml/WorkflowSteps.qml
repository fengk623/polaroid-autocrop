// Workflow steps (UX-06; F17 spec §4.5: one 20 px row of dots): Import · Detect / review · Export image area ·
// Relink · Composite / final, for the current print. Done = filled dot with a check, next = accent ring, not done
// = thin ring (status by shape, not by colour alone). "Next: …" is in each dot's tooltip and the accessible
// names; a click goes where the step is done (import dialog, right-rail tab, Composite view).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

Item {
    id: w
    required property var cmd
    required property var canvas
    readonly property var it: App.currentItem
    readonly property bool hasItem: it.id !== undefined

    readonly property var names: [qsTr("Import"), qsTr("Detect / review"), qsTr("Export image area"), qsTr("Relink"),
                                  qsTr("Composite / final output")]
    readonly property var done: [
        App.counts.scans > 0,
        hasItem && (it.reviewed === true || it.confidenceClass === "high"),
        hasItem && (it.edits || []).length > 0,
        hasItem && it.relinked === true,
        hasItem && (it.finalExport || "").length > 0
    ]
    // the first step not done (5 = all done)
    readonly property int next: {
        for (let i = 0; i < 5; ++i)
            if (!done[i]) return i
        return 5
    }
    readonly property string summary: next >= 5 ? qsTr("All steps done for this print")
                                                : qsTr("Next: %1 (step %2 of 5)").arg(names[next]).arg(next + 1)
    function status(i) {
        return done[i] ? qsTr("done") : i === next ? qsTr("next step") : qsTr("not done")
    }

    function go(i) {
        if (i === 0) cmd.importScans()
        else if (i === 1) App.setSetting("rightTab", 0)
        else if (i === 2) App.setSetting("rightTab", 1)
        else if (i === 3) App.setSetting("rightTab", 2)
        else { App.setSetting("rightTab", 2); canvas.mode = "composite" }
    }

    Accessible.role: Accessible.Grouping
    Accessible.name: summary
    implicitHeight: 20
    implicitWidth: row.implicitWidth
    RowLayout {
        id: row
        anchors.fill: parent
        spacing: 0
        Repeater {
            model: 5
            RowLayout {
                id: step
                required property int index
                spacing: 0
                Rectangle { // connector to the previous step
                    visible: step.index > 0
                    implicitWidth: 8
                    implicitHeight: 1
                    color: w.done[step.index - 1] ? Theme.accent : Theme.lineSection
                }
                AbstractButton {
                    objectName: "workflowStep" + (step.index + 1)
                    implicitWidth: 20
                    implicitHeight: 20
                    hoverEnabled: true
                    focusPolicy: Qt.TabFocus
                    Accessible.name: qsTr("Step %1: %2").arg(step.index + 1).arg(w.names[step.index]) + " — "
                                     + w.status(step.index) + ". " + w.summary
                    ToolTip.visible: hovered || visualFocus
                    ToolTip.text: qsTr("Step %1: %2").arg(step.index + 1).arg(w.names[step.index]) + " — "
                                  + w.status(step.index) + "\n" + w.summary
                    ToolTip.delay: 400
                    onClicked: w.go(step.index)
                    background: Rectangle {
                        radius: width / 2
                        color: parent.hovered ? Theme.hoverOverlay : "transparent"
                        border.color: Theme.accent
                        border.width: parent.visualFocus ? 2 : 0
                    }
                    contentItem: Item {
                        Rectangle {
                            objectName: "workflowDot"
                            anchors.centerIn: parent
                            width: w.done[step.index] ? 12 : 10
                            height: width
                            radius: width / 2
                            color: w.done[step.index] ? Theme.accent : "transparent"
                            border.width: w.done[step.index] ? 0 : (step.index === w.next ? 2 : 1)
                            border.color: step.index === w.next ? Theme.accent : Theme.textTertiary
                        }
                        Icon {
                            visible: w.done[step.index]
                            anchors.centerIn: parent
                            name: "check"
                            size: 10
                            stroke: 2
                            color: Theme.textOnAccent
                        }
                    }
                }
            }
        }
    }
}
