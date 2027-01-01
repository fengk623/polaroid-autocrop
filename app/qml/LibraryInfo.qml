// UX-05 (U020): right rail of the library — the selected print's or scan's rating, pick, colour label and text
// labels (always open, on top), then its information (unknown values say so; the capture time is never the scan
// date). F17 U033 (pro-polish-spec §4.10): icon-drawn stars, swatches and flags; information rows with the labels
// right-aligned in a column as wide as the widest label of the language, values left; an unknown value is "—" in
// tertiary text with the tooltip "Unknown"; the explanations sit in (i) tooltips.
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

Rectangle {
    id: rail
    objectName: "libraryInfo"
    color: Theme.surfacePanel
    readonly property bool scansList: App.libraryView.show === "scans"
    readonly property string id: scansList ? App.currentScanId : App.currentItemId
    property var info: ({})
    function refresh() { info = id.length ? App.libraryInfo(id) : ({}) }
    onIdChanged: refresh()
    Connections {
        target: App
        function onProjectChanged() { rail.refresh() }
        function onCurrentChanged() { rail.refresh() }
    }
    Component.onCompleted: refresh()
    readonly property string unknown: qsTr("Unknown")
    readonly property string captureTip: qsTr("The capture time comes only from the photo's own data; the scan date is shown apart.")
    readonly property string identityTip: qsTr("Not written to exports: the privacy preset removes identity.")
    // U033 (A13): the panel's stars, pick and colour act like the keys — every selected print in the grid, the
    // print shown in the single view
    readonly property string scope: App.libraryView.mode === "single" ? "current" : "selection"
    // #192: nothing to rate or label while the filter hides every chosen print or scan, or the one shown here
    readonly property bool acts: (info, App.selectedItemIds, App.libraryView,
                                  (scansList ? App.libraryScanIds(scope) : App.chosenPrintIds()).length > 0)
    readonly property bool inSight: (info, App.libraryView, App.currentShown())
    function apply(values) { App.libraryApplyKey(values, scope, false) }
    readonly property bool identityHidden: !!info.identityHidden && (info.artist || "").length > 0

    // the label column: as wide as the widest label in this language (with room for an (i) where it has one),
    // never more than 45 % of the rail
    readonly property var rowLabels: [[qsTr("File name"), false], [qsTr("Library"), false], [qsTr("Copyright"), false],
                                      [qsTr("Author"), true], [qsTr("Capture time"), true], [qsTr("Scanned"), false],
                                      [qsTr("Pixel size"), false], [qsTr("File size"), false], [qsTr("DPI"), false],
                                      [qsTr("Prints"), false], [qsTr("Status"), false]]
    FontMetrics { id: labelMetrics; font.pixelSize: Theme.fontBody }
    readonly property real labelColumn: {
        let w = 0
        for (const l of rowLabels)
            w = Math.max(w, Math.ceil(labelMetrics.advanceWidth(l[0])) + (l[1] ? Theme.iconInline + Theme.spacingXs : 0))
        return Math.min(w, Math.floor((rail.width - 2 * Theme.rowInset) * 0.45))
    }

    component Row2: RowLayout {
        id: r2
        property string label
        property string value
        property string tip: "" // an (i) before the label with this explanation
        readonly property bool known: value.length > 0
        Layout.fillWidth: true
        spacing: Theme.spacingMd
        Text {
            objectName: "infoRowLabel"
            Layout.preferredWidth: rail.labelColumn
            Layout.alignment: Qt.AlignTop
            horizontalAlignment: Text.AlignRight
            text: r2.label
            font.pixelSize: Theme.fontBody
            color: Theme.textSecondary
            elide: Text.ElideLeft
            Icon {
                objectName: "infoTip"
                property string tip: r2.tip
                visible: r2.tip.length > 0
                x: parent.width - parent.contentWidth - width - Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                name: "info"
                size: Theme.iconInline
                stroke: 1.4
                color: tipHover.hovered ? Theme.textPrimary : Theme.textTertiary
                HoverHandler { id: tipHover; margin: 4 }
                ToolTip.visible: tipHover.hovered
                ToolTip.text: tip
                ToolTip.delay: 300
            }
        }
        Text {
            objectName: "infoRowValue"
            readonly property string tip: r2.known ? "" : rail.unknown
            Layout.fillWidth: true
            text: r2.known ? r2.value : "—"
            font.pixelSize: Theme.fontBody
            font.features: ({ "tnum": 1 })
            color: r2.known ? Theme.textPrimary : Theme.textTertiary
            wrapMode: Text.WrapAnywhere
            maximumLineCount: 3
            elide: Text.ElideRight
            HoverHandler { id: valueHover; enabled: !r2.known }
            ToolTip.visible: valueHover.hovered && tip.length > 0
            ToolTip.text: tip
            ToolTip.delay: 300
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Item {
            Layout.fillWidth: true
            implicitHeight: Theme.railHeader
            Text {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.right: parent.right
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: rail.info.title ? rail.info.title : qsTr("Nothing selected")
                elide: Text.ElideRight
                font.pixelSize: Theme.fontRailTitle
                font.weight: Font.DemiBold
                color: Theme.textPrimary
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
                visible: rail.id.length > 0
                // ---- rating and labels: the most used controls, always open (no fold)
                ColumnLayout {
                    objectName: "infoRatingSection"
                    Layout.fillWidth: true
                    spacing: 0
                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.lineSection }
                    Text {
                        objectName: "infoRatingTitle"
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.sectionHeader
                        leftPadding: Theme.rowInset
                        verticalAlignment: Text.AlignVCenter
                        text: qsTr("Rating and labels")
                        font.pixelSize: Theme.fontSectionTitle
                        font.weight: Font.DemiBold
                        color: Theme.textPrimary
                        elide: Text.ElideRight
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.rowInset
                        Layout.rightMargin: Theme.rowInset
                        Layout.bottomMargin: 10
                        spacing: Theme.spacingMd
                        RatingStars {
                            objectName: "infoRating"
                            value: rail.info.rating || 0
                            size: Theme.iconButton
                            interactive: !App.readOnly && rail.acts
                            tip: qsTr("Rating: 0–5 on the keyboard, Shift + key moves on; click the set star to clear")
                            onPicked: (v) => rail.apply({ rating: v })
                        }
                        FlagButtons {
                            objectName: "infoPick"
                            value: rail.info.pick || "none"
                            interactive: !App.readOnly && rail.acts
                            onPicked: (v) => rail.apply({ pick: v })
                        }
                        ColorLabelPicker {
                            objectName: "infoColor"
                            Layout.leftMargin: -4 // the swatch, not its ring, lines up with the stars
                            value: rail.info.colorLabel || "none"
                            interactive: !App.readOnly && rail.acts
                            onPicked: (v) => rail.apply({ colorLabel: v })
                        }
                        Text { text: qsTr("Text labels (comma-separated)"); font.pixelSize: Theme.fontCaption; color: Theme.textSecondary }
                        TextField {
                            id: labels
                            objectName: "infoLabels"
                            Layout.fillWidth: true
                            enabled: !App.readOnly && rail.inSight
                            font.pixelSize: Theme.fontBody
                            color: Theme.textPrimary
                            text: (rail.info.textLabels || []).join(", ")
                            background: Rectangle { radius: Theme.radius; color: Theme.controlFill; border.color: labels.activeFocus ? Theme.accent : Theme.controlStroke; border.width: labels.activeFocus ? 2 : 1 }
                            // H3: the field shows this print's (or scan's) labels, so an edit is this one's labels; leaving
                            // the field without changing them writes nothing (it copied them onto every selected print)
                            onEditingFinished: {
                                const typed = text.split(/[,，]/).map((x) => x.trim()).filter((x) => x.length > 0)
                                const shown = (rail.info.textLabels || [])
                                if (rail.id.length === 0 || typed.join("\n") === shown.join("\n")) return
                                App.setLibraryMeta(rail.id, { textLabels: typed })
                            }
                        }
                        Text {
                            objectName: "infoActsOn"
                            // #197: the selected prints that the grid shows, as the keys take them
                            readonly property int actsOn: (rail.info, App.selectedItemIds, App.libraryView, App.chosenPrintIds().length)
                            visible: !rail.scansList && rail.scope === "selection" && actsOn > 1
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: qsTr("Text labels belong to the print shown; stars, pick and color apply to all %n selected prints.", "", actsOn)
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textTertiary
                        }
                    }
                }
                Section {
                    objectName: "infoSourceSection"
                    title: qsTr("Photo source")
                    sectionKey: "libraryInfo.source"
                    SourceControls {
                        objectName: "infoSource"
                        // every selected print's file, like the stars above
                        scanIds: (rail.info, App.selectedItemIds, App.libraryView, App.libraryScanIds(rail.scope))
                    }
                }
                Section {
                    objectName: "infoInformationSection"
                    title: qsTr("Information")
                    sectionKey: "libraryInfo.information"
                    Row2 { label: qsTr("File name"); value: rail.info.fileName || "" }
                    Row2 { label: qsTr("Library"); value: rail.info.library || "" }
                    Row2 { label: qsTr("Copyright"); value: rail.info.copyright || "" }
                    Row2 { label: qsTr("Author"); value: rail.info.artist || ""; tip: rail.identityHidden ? rail.identityTip : "" }
                    Row2 { objectName: "infoCaptured"; label: qsTr("Capture time"); value: rail.info.captured || ""; tip: rail.captureTip }
                    Row2 { label: qsTr("Scanned"); value: rail.info.scanned || "" }
                    Row2 { label: qsTr("Pixel size"); value: rail.info.pixels || "" }
                    Row2 { label: qsTr("File size"); value: rail.info.fileBytes || "" }
                    Row2 { label: qsTr("DPI"); value: rail.info.dpi || "" }
                    Row2 { visible: rail.info.kind === "scan"; label: qsTr("Prints"); value: rail.info.kind === "scan" ? String(rail.info.prints) : "" }
                    // W-12c (#70): the print's workflow and review state, the words of the Edit panel and the filmstrip
                    Row2 { objectName: "infoStatus"; visible: rail.info.kind === "print"; label: qsTr("Status"); value: rail.info.kind === "print" ? (rail.info.status || "") : "" }
                }
            }
        }
    }
}
