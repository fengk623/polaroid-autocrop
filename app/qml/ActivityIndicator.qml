// F17 A5 (U031, pro-polish-spec §4.11): the one place background work shows, in both workspaces — Edit Photos:
// the trailing end of the top bar's status area (right of the breadcrumb); Library: the trailing end of the
// library rail header (right of the workspace switch). Idle (no job queued or running) it shows nothing; while
// jobs run, a 16 px progress ring, the overall percentage and the number of jobs. A click opens the popover with
// the job list (moved here from the edit left rail): cancel per job, "Clear finished". The popover stays open
// (and the indicator with it) when the last job ends, so the result can still be read and cleared.
import QtQuick
import QtQuick.Layouts
import QtQuick.Shapes
import QtQuick.Controls.Basic
import FrameKeeper.Core

AbstractButton {
    id: root
    required property var cmd
    /// "right": the popover's right edge under the indicator's (top bar); "left": its left edge (rail header)
    property string popoverEdge: "right"
    /// ring and percentage only (the count is in the tooltip and the popover): a narrow rail header
    property bool compact: false
    /// the width with the count shown (the place decides on `compact` from it without a binding loop)
    readonly property real fullWidth: Theme.iconButton + percentText.implicitWidth + countText.implicitWidth
                                      + 2 * Theme.spacingSm + 2 * Theme.spacingSm
    readonly property int active: App.jobs.activeCount
    readonly property real progress: Math.max(0, Math.min(1, App.jobs.overallProgress))
    readonly property alias popover: pop
    // idle shows nothing (the popover keeps it while open)
    readonly property bool running: active > 0
    visible: running || pop.opened
    implicitHeight: Theme.hit
    implicitWidth: row.implicitWidth + 2 * Theme.spacingSm
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    Accessible.name: running ? qsTr("Background jobs: %1, %2 %").arg(active).arg(Math.round(progress * 100))
                             : qsTr("Background jobs")
    ToolTip.visible: hovered && !pop.opened
    ToolTip.text: (root.running ? qsTr("%n job(s)", "", root.active) + " · " : "")
                  + (App.jobs.summary.length ? App.jobs.summary : qsTr("Background jobs"))
    ToolTip.delay: 600
    onClicked: pop.opened ? pop.close() : pop.open()

    background: Rectangle {
        radius: Theme.radius
        color: root.down ? Theme.pressedOverlay : (root.hovered || pop.opened ? Theme.hoverOverlay : "transparent")
        border.color: Theme.focusRing
        border.width: root.visualFocus ? Theme.focusRingWidth : 0
    }
    contentItem: Item {
        RowLayout {
            id: row
            anchors.centerIn: parent
            spacing: Theme.spacingSm
            // the ring: a track and the overall progress, clockwise from 12 o'clock
            Item {
                objectName: "activityRing"
                implicitWidth: Theme.iconButton
                implicitHeight: Theme.iconButton
                Shape {
                    anchors.fill: parent
                    preferredRendererType: Shape.CurveRenderer
                    antialiasing: true
                    ShapePath {
                        strokeColor: Theme.lineSection
                        strokeWidth: 2
                        fillColor: "transparent"
                        PathAngleArc { centerX: 8; centerY: 8; radiusX: 7; radiusY: 7; startAngle: 0; sweepAngle: 360 }
                    }
                    ShapePath {
                        strokeColor: Theme.accent
                        strokeWidth: 2
                        fillColor: "transparent"
                        capStyle: ShapePath.RoundCap
                        PathAngleArc {
                            centerX: 8; centerY: 8; radiusX: 7; radiusY: 7; startAngle: -90
                            sweepAngle: 360 * Math.max(0.03, root.running ? root.progress : 1)
                        }
                    }
                }
            }
            Text {
                id: percentText
                objectName: "activityPercent"
                visible: root.running
                text: Math.round(root.progress * 100) + " %"
                font.pixelSize: Theme.fontCaption
                font.features: { "tnum": 1 }
                color: Theme.textSecondary
            }
            Text {
                id: countText
                objectName: "activityCount"
                visible: !root.compact
                text: root.running ? qsTr("%n job(s)", "", root.active) : qsTr("Jobs")
                font.pixelSize: Theme.fontCaption
                color: Theme.textSecondary
            }
        }
    }

    Popup {
        id: pop
        objectName: "activityPopover"
        y: root.height + Theme.spacingXs
        x: root.popoverEdge === "right" ? root.width - width : 0
        width: 320
        margins: Theme.spacingMd
        focus: true // Esc closes it
        padding: Theme.spacingLg
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background: Rectangle {
            color: Theme.surfacePanel
            border.color: Theme.lineSection
            radius: Theme.radiusCard
        }
        contentItem: ColumnLayout {
            spacing: Theme.spacingMd
            RowLayout {
                Layout.fillWidth: true
                Text {
                    objectName: "activityTitle"
                    Layout.fillWidth: true
                    text: qsTr("Jobs")
                    font.pixelSize: Theme.fontSectionTitle
                    font.weight: Font.DemiBold
                    color: Theme.textPrimary
                }
                FkButton {
                    objectName: "activityClearFinished"
                    text: qsTr("Clear finished")
                    implicitHeight: Theme.controlH
                    enabled: App.jobs.count > App.jobs.activeCount
                    onClicked: App.jobs.clearFinished()
                }
            }
            Text {
                visible: App.jobs.count === 0
                text: qsTr("No jobs")
                font.pixelSize: Theme.fontCaption
                color: Theme.textTertiary
            }
            ListView {
                id: list
                objectName: "activityJobList"
                visible: App.jobs.count > 0
                Layout.fillWidth: true
                implicitHeight: Math.min(contentHeight, 320)
                clip: true
                spacing: Theme.spacingMd
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                model: App.jobs
                delegate: ColumnLayout {
                    id: job
                    required property int jobId
                    required property string title
                    required property real progress
                    required property string state
                    required property real elapsed
                    required property string message
                    readonly property bool active: state === "queued" || state === "running"
                    objectName: "activityJob"
                    width: ListView.view.width
                    spacing: Theme.spacing2xs
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacingSm
                        Text {
                            Layout.fillWidth: true
                            text: job.title
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontCaption
                            color: job.active ? Theme.textPrimary : Theme.textTertiary
                        }
                        Text {
                            // every job ends in exactly one state (RFC-0010 §Task safety)
                            objectName: "activityJobState"
                            text: job.state === "queued" ? qsTr("queued")
                                  : job.state === "running" ? Math.round(job.progress * 100) + " %"
                                  : job.state === "cancelled" ? qsTr("cancelled")
                                  : job.state === "failed" ? qsTr("failed")
                                  : job.state === "outdated" ? qsTr("outdated, not applied")
                                  : qsTr("done %1 s").arg(job.elapsed.toFixed(1))
                            font.pixelSize: Theme.fontCaption
                            font.features: { "tnum": 1 }
                            color: job.state === "failed" ? Theme.error : Theme.textTertiary
                        }
                        ToolBtn {
                            objectName: "activityCancel"
                            visible: job.active
                            iconName: "close"; tip: qsTr("Cancel")
                            implicitWidth: 22; implicitHeight: 22
                            onClicked: root.cmd.cancelJob(job.jobId)
                        }
                    }
                    Text {
                        visible: job.state === "failed" && job.message.length > 0
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: job.message
                        font.pixelSize: Theme.fontCaption
                        color: Theme.error
                    }
                    Rectangle {
                        visible: job.state === "running"
                        Layout.fillWidth: true
                        implicitHeight: 3
                        color: Theme.surfaceWell
                        Rectangle { width: parent.width * job.progress; height: 3; color: Theme.accent }
                    }
                }
            }
        }
    }
}
