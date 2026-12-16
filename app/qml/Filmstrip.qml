// Filmstrip (148): one cell per print, status badges derived from the project (CONTRACT §3, ui-ref §4.9).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

Rectangle {
    id: strip
    required property var cmd
    required property var canvas
    color: Theme.surfacePanel
    implicitHeight: Theme.filmstrip

    Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: Theme.lineRegion }

    Text {
        visible: App.items.count === 0
        anchors.centerIn: parent
        text: qsTr("Detected prints appear here.")
        font.pixelSize: Theme.fontBody
        color: Theme.textTertiary
    }

    ListView {
        id: list
        anchors.fill: parent
        anchors.topMargin: 8
        anchors.bottomMargin: 8
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        orientation: ListView.Horizontal
        spacing: 8
        clip: true
        model: App.items
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.horizontal: ScrollBar { height: 6 }
        currentIndex: App.items.indexOf(App.currentItemId)
        onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)

        delegate: AbstractButton {
            id: cell
            objectName: "filmstripCell"
            required property string itemId
            required property string scanId
            required property string label
            required property string scanName
            required property string thumb
            required property string confidence
            required property string detection
            required property bool reviewed
            required property bool excluded
            required property bool exported
            required property bool relinked
            required property bool composited
            required property bool finalExported
            required property bool current
            required property bool selected
            required property int rating     // U033: the library's rating, pick and colour label
            required property string pick
            required property string colorLabel
            // audit-perf #3: a project opens its scans when shown; a print's thumbnail asks for its scan
            // only while it is on screen: the edit workspace's views stay alive behind the library (U020)
            Component.onCompleted: if (visible) App.libraryRequestThumb(scanId)
            onVisibleChanged: if (visible) App.libraryRequestThumb(scanId)
            width: Math.min(162, Math.max(72, img.implicitWidth > 0 ? img.implicitWidth * 108 / Math.max(1, img.implicitHeight) : 88))
            height: list.height
            hoverEnabled: true
            focusPolicy: Qt.TabFocus // M2: a click leaves the keyboard focus (Space pans the canvas)
            Accessible.name: label + " " + scanName
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: label + " · " + scanName + "\n" + cmd.statusText(cell)
            onClicked: App.selectItem(itemId, false, false) // the keyboard (Tab, then Space); the mouse: below
            // H1: one handler reads the modifiers (a button click and a modifier tap both ran, the plain click first)
            MouseArea {
                anchors.fill: parent
                z: 1
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: (m) => {
                    if (m.button === Qt.RightButton) {
                        App.selectItem(cell.itemId, false, false)
                        ctx.popup()
                        return
                    }
                    App.selectItem(cell.itemId, (m.modifiers & Qt.ShiftModifier) !== 0,
                                   (m.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0)
                }
                onDoubleClicked: (m) => { if (m.button === Qt.LeftButton) strip.canvas.mode = "print" }
            }
            FkMenu {
                id: ctx
                objectName: "filmstripMenu"
                FkMenuItem { text: qsTr("Mark reviewed"); onTriggered: App.setReviewed(cell.itemId, true) }
                FkMenuItem { text: cell.excluded ? qsTr("Include") : qsTr("Exclude"); onTriggered: App.setExcluded(cell.itemId, !cell.excluded) }
                FkMenuItem { text: qsTr("Reset to detected"); onTriggered: App.resetToDetected(cell.itemId) }
                FkMenuItem { text: qsTr("Export image area…"); onTriggered: cmd.exportImageAreas([cell.itemId]) }
            }
            contentItem: ColumnLayout {
                spacing: 4
                opacity: cell.excluded ? 0.4 : 1
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 108
                    color: Theme.surfaceWell
                    Image {
                        id: img
                        objectName: "filmstripThumb"
                        anchors.fill: parent
                        source: cell.thumb
                        fillMode: Image.PreserveAspectFit
                        // U038d (audit-perf #5): read and scaled on the image loader thread; the picture stays until the
                        // next revision is ready, and a cell scrolled back into view takes it from the pixmap cache at once
                        asynchronous: true
                        retainWhileLoading: true
                        cache: true
                    }
                    // status icons over a scrim (max 4 + "+n")
                    Rectangle {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        height: 20
                        gradient: Gradient {
                            GradientStop { position: 0; color: "transparent" }
                            GradientStop { position: 1; color: Theme.scrim }
                        }
                        Row {
                            anchors.left: parent.left
                            anchors.leftMargin: 4
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 3
                            spacing: 3
                            Icon { visible: cell.confidence === "low" && !cell.reviewed; name: "warning"; size: 14; color: Theme.overlayLow }
                            Icon { visible: cell.confidence === "medium" && !cell.reviewed; name: "warning"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.reviewed; name: "check"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.detection === "manual"; name: "pencil"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.detection === "template"; name: "grid"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.exported && !cell.relinked; name: "export"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.relinked && !cell.finalExported; name: "link"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.finalExported; name: "checks"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                            Icon { visible: cell.excluded; name: "excluded"; size: Theme.iconStatus; color: Theme.glyphOnScrim }
                        }
                    }
                    Icon { // U033: pick flag, top left
                        objectName: "cellFlag"
                        visible: cell.pick === "picked" || cell.pick === "rejected"
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.margins: 3
                        name: cell.pick === "picked" ? "flag" : "reject"
                        size: Theme.iconStatus
                        stroke: 1.4
                        color: cell.pick === "picked" ? Theme.glyphOnScrim : Theme.error
                        fill: cell.pick === "picked" ? Theme.glyphOnScrim : "transparent"
                    }
                    Rectangle { // U033: colour label bar along the thumbnail's bottom edge
                        visible: cell.colorLabel.length > 0 && cell.colorLabel !== "none"
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        height: 3
                        color: Theme.labelColors[cell.colorLabel] || "transparent"
                    }
                    Rectangle {
                        anchors.fill: parent
                        color: "transparent"
                        border.width: cell.current ? 2 : (cell.selected ? 1 : 0)
                        border.color: cell.current ? Theme.accent : Qt.rgba(Theme.textPrimary.r, Theme.textPrimary.g, Theme.textPrimary.b, 0.6)
                    }
                    Icon { visible: cell.selected && !cell.current; name: "check"; size: 14; anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 3 }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 16
                    spacing: Theme.spacingXs
                    Text {
                        Layout.fillWidth: true
                        text: cell.label + " · " + cell.scanName
                        elide: Text.ElideMiddle
                        font.pixelSize: Theme.fontCaption
                        color: cell.confidence === "low" && !cell.reviewed ? Theme.error : (cell.current ? Theme.textPrimary : Theme.textSecondary)
                    }
                    Row { // U033: the rating as one drawn star and its number (the cell is too narrow for five)
                        objectName: "cellRating"
                        visible: cell.rating > 0
                        spacing: Theme.spacing2xs
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: "star"
                            size: Theme.iconInline
                            stroke: 1.4
                            color: Theme.ratingStarFilled
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: cell.rating
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textSecondary
                        }
                    }
                }
            }
            background: Rectangle { color: cell.hovered ? Theme.hoverOverlay : "transparent"; radius: 2 }
        }
    }
}
