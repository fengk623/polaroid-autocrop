// UX-05 (U020) / pro-polish §4.6 (U034b): one cell of the library grid — the picture (asked for when the cell is
// created, i.e. on screen) whole in a square area, the pick flag top-left, the filmstrip's status badges on a scrim
// at the picture's bottom-right (View ▸ Show Badges), one footer line (title, stars), the colour label as a 3 px
// bar along the bottom and, optionally, a whole-cell tint (View ▸ Tint Cells with Colour Labels). Fill levels:
// rest → hover → selected (+ 1 px border) → current (+ a 2 px accent ring with a 1 px dark gap around the picture).
// Click selects (Shift extends, Ctrl/⌘ toggles), double-click opens, the ⋯ menu edits, opens or moves it in the
// manual order.
import QtQuick
import QtQuick.Controls.Basic
import FrameKeeper.Core

Item {
    id: cell
    Accessible.role: Accessible.ListItem // A-Q-L13 (the grid's keys move and open the current cell)
    Accessible.name: cell.title
    objectName: "libraryCell"
    required property var cmd
    required property string entryId
    required property string scanId
    required property string kind
    required property string title
    required property string subtitle
    required property string thumb
    required property int rating
    required property string pick
    required property string colorLabel
    required property bool current
    required property bool selected
    required property bool missing
    required property bool excluded
    required property var badges // "low", "edited", "exported", "relinked", "final" (the filmstrip's set)
    required property string status // W-12c (#70): a print's workflow and review state ("Exported · Accepted automatically")
    signal activate(string id, string kind)
    signal selectRequested(string id, int mods)
    Component.onCompleted: App.libraryRequestThumb(scanId)

    readonly property bool labelled: colorLabel.length > 0 && colorLabel !== "none"
    readonly property color labelColor: Theme.labelColors[colorLabel] || Theme.textTertiary
    readonly property color baseFill: current ? Theme.cellCurrent
                                    : selected ? Theme.cellSelected
                                    : cellHover.hovered ? Theme.cellHover : Theme.cellFill
    readonly property bool tinted: labelled && App.settings.libraryLabelTint === true
    readonly property var shownBadges: (badges || []).slice(0, 3)
    readonly property int hiddenBadges: Math.max(0, (badges || []).length - 3)
    readonly property int footerH: 18
    readonly property int labelBarH: 3
    readonly property int padding: 8
    readonly property int ringGap: Theme.cellCurrentGapWidth
    readonly property int ringWidth: Theme.cellCurrentRingWidth

    function badgeIcon(key) {
        return ({ "low": "warning", "edited": "pencil", "exported": "export", "relinked": "link", "final": "checks" })[key] || "info"
    }

    // M11: hover over the cell and everything on it (the MouseArea lost it to the ⋯ button above it: the button
    // hid itself under the pointer)
    HoverHandler {
        id: cellHover
        // the pointer really moved over the cell (a hover sent again at the same place when a dialog closes
        // does not count)
        onPointChanged: if (cell.tipBlocked && cell.movedSinceBlock()) cell.tipBlocked = false
    }
    // W-13 (#81): a dialog opened over the grid leaves the hover state stale; the tip waits for a real move
    property bool tipBlocked: false
    property point blockedAt: Qt.point(0, 0)
    function movedSinceBlock() {
        const p = cellHover.point.scenePosition
        return Math.abs(p.x - blockedAt.x) > 3 || Math.abs(p.y - blockedAt.y) > 3
    }
    Connections {
        target: cell.Window.window
        ignoreUnknownSignals: true
        function onModalOpenChanged() {
            if (!cell.Window.window.modalOpen) return
            cell.blockedAt = cellHover.point.scenePosition
            cell.tipBlocked = true
        }
    }
    // the whole title (the footer elides it), the subtitle (file name, or a scan's print count) and, for a print,
    // its state (W-12c, #70: the review state the Edit panel and the filmstrip show).
    // W-13 (#81): inside the cell, over the bottom of its own picture — never over the tabs, the filter row or
    // the neighbouring cells' ratings (the default place, above the cell, covered them)
    ToolTip {
        id: cellTip
        objectName: "libraryCellTip"
        parent: cell
        visible: cellHover.hovered && !menu.visible && !cell.tipBlocked
                 && !(cell.Window.window && cell.Window.window.modalOpen === true)
        delay: 1000
        text: [cell.title, cell.subtitle, cell.status].filter((t) => t.length > 0).join("\n")
        width: Math.min(implicitWidth, cell.width - 12)
        x: Math.round((cell.width - width) / 2)
        y: Math.max(4, cell.height - cell.footerH - cell.padding - height - 4)
    }

    Rectangle {
        id: bg
        objectName: "cellBg"
        anchors.fill: parent
        anchors.margins: 2
        radius: Theme.radiusCell
        color: cell.tinted ? Qt.tint(cell.baseFill, Qt.rgba(cell.labelColor.r, cell.labelColor.g, cell.labelColor.b, Theme.labelTint))
                           : cell.baseFill
        border.width: cell.selected && !cell.current ? Theme.cellSelectedBorderWidth : 0
        border.color: Theme.cellSelectedBorder

        MouseArea {
            id: ma
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onClicked: (m) => {
                cell.selectRequested(cell.entryId, m.modifiers)
                if (m.button === Qt.RightButton) menu.popup()
            }
            onDoubleClicked: (m) => { if (m.button === Qt.LeftButton) cell.activate(cell.entryId, cell.kind) }
        }

        // the square picture area above the footer; the picture fits whole inside its 8 px padding
        Item {
            id: area
            objectName: "cellThumbArea"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: footer.top
            Image {
                id: pic
                objectName: "cellThumb"
                anchors.fill: parent
                anchors.margins: cell.padding
                source: cell.thumb
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                cache: false
                opacity: cell.pick === "rejected" ? 0.35 : (cell.excluded ? 0.45 : 1)
                // the picture's drawn rectangle in the area (whole pixels; the box while nothing is loaded)
                readonly property real pw: paintedWidth > 0 ? paintedWidth : width
                readonly property real ph: paintedHeight > 0 ? paintedHeight : height
                readonly property int picL: Math.floor(x + (width - pw) / 2)
                readonly property int picT: Math.floor(y + (height - ph) / 2)
                readonly property int picR: Math.ceil(x + (width + pw) / 2)
                readonly property int picB: Math.ceil(y + (height + ph) / 2)
            }
            // current: a 2 px accent ring with a 1 px dark gap around the picture (visible on white frames)
            Rectangle {
                objectName: "cellRing"
                visible: cell.current
                x: pic.picL - cell.ringGap - cell.ringWidth
                y: pic.picT - cell.ringGap - cell.ringWidth
                width: pic.picR - pic.picL + 2 * (cell.ringGap + cell.ringWidth)
                height: pic.picB - pic.picT + 2 * (cell.ringGap + cell.ringWidth)
                color: "transparent"
                border.width: cell.ringWidth
                border.color: Theme.cellCurrentRing
                Rectangle {
                    objectName: "cellRingGap"
                    anchors.fill: parent
                    anchors.margins: cell.ringWidth
                    color: "transparent"
                    border.width: cell.ringGap
                    border.color: Theme.cellCurrentGap
                }
            }
            Text {
                anchors.centerIn: parent
                visible: cell.missing
                text: qsTr("Missing")
                font.pixelSize: Theme.fontCaption
                color: Theme.warning
            }
            // status badges on a scrim at the picture's bottom-right (max 3 + "+n"; View ▸ Show Badges)
            Rectangle {
                objectName: "cellBadges"
                visible: App.settings.libraryBadges !== false && (cell.badges || []).length > 0
                x: pic.picR - width - 3
                y: pic.picB - height - 3
                width: badgeRow.implicitWidth + 6
                height: badgeRow.implicitHeight + 4
                radius: Theme.radiusCell
                color: Theme.scrim
                Row {
                    id: badgeRow
                    anchors.centerIn: parent
                    spacing: 3
                    Repeater {
                        model: cell.shownBadges
                        Icon {
                            required property string modelData
                            objectName: "cellBadge"
                            name: cell.badgeIcon(modelData)
                            size: Theme.iconStatus
                            color: modelData === "low" ? Theme.overlayLow : Theme.glyphOnScrim
                        }
                    }
                    Text {
                        objectName: "cellBadgeMore"
                        visible: cell.hiddenBadges > 0
                        anchors.verticalCenter: parent.verticalCenter
                        text: "+" + cell.hiddenBadges
                        font.pixelSize: Theme.fontCaption
                        color: Theme.glyphOnScrim
                    }
                }
            }
            // pick flag (only when set) and excluded, top left (U033: drawn, not glyphs)
            Row {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.margins: 3
                spacing: 2
                Icon {
                    objectName: "cellFlag"
                    visible: cell.pick === "picked" || cell.pick === "rejected"
                    name: cell.pick === "picked" ? "flag" : "reject"
                    size: 16
                    stroke: 1.4
                    color: cell.pick === "picked" ? Theme.textPrimary : Theme.error
                    fill: cell.pick === "picked" ? Theme.textPrimary : "transparent"
                }
                Icon {
                    objectName: "cellExcluded"
                    visible: cell.excluded
                    name: "excluded"
                    size: 16
                    color: Theme.textSecondary
                }
            }
            ToolBtn {
                objectName: "libraryCellMenu"
                anchors.right: parent.right
                anchors.top: parent.top
                visible: cellHover.hovered
                iconName: "more"
                tip: qsTr("More")
                onClicked: { cell.selectRequested(cell.entryId, 0); menu.popup() }
            }
        }

        // one footer line: title (600, elided in the middle) left, icon stars right (empty ones on hover)
        Item {
            id: footer
            objectName: "cellFooter"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.leftMargin: 6
            anchors.rightMargin: 4
            anchors.bottomMargin: cell.labelBarH
            height: cell.footerH
            // a small cell at rest: one star and the number, so a short title still shows whole (all five
            // stars come back on hover, where they can be clicked)
            readonly property bool compact: !cellHover.hovered && cell.rating > 0 &&
                                            width < title.implicitWidth + stars.implicitWidth + 4
            readonly property Item ratingItem: compact ? compactStars : stars
            Text {
                id: title
                objectName: "cellTitle"
                anchors.left: parent.left
                anchors.right: footer.ratingItem.left
                anchors.rightMargin: footer.ratingItem.width > 0 ? 4 : 0
                anchors.verticalCenter: parent.verticalCenter
                text: cell.title
                elide: Text.ElideMiddle
                maximumLineCount: 1
                wrapMode: Text.NoWrap
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.textPrimary
            }
            Row {
                id: compactStars
                objectName: "cellStarsCompact"
                visible: footer.compact
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Icon { name: "star"; size: Theme.iconStatus; color: Theme.ratingStarFilled; anchors.verticalCenter: parent.verticalCenter }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: cell.rating
                    font.pixelSize: Theme.fontCaption
                    font.weight: Font.DemiBold
                    color: Theme.textSecondary
                }
            }
            RatingStars {
                id: stars
                objectName: "cellStars"
                visible: !footer.compact
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                value: cell.rating
                size: Theme.iconStatus
                showEmpty: cellHover.hovered && !App.readOnly
                interactive: cellHover.hovered && !App.readOnly
                onPicked: (v) => App.setLibraryMeta(cell.entryId, { rating: v })
            }
        }

        Rectangle { // colour label: a 3 px bar along the cell's bottom edge
            objectName: "cellLabelBar"
            visible: cell.labelled
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: cell.labelBarH
            color: cell.labelColor
        }

        FkMenu {
            id: menu
            FkMenuItem { text: cell.kind === "scan" ? qsTr("Show Its Prints") : qsTr("Edit in Edit Photos"); onTriggered: cell.activate(cell.entryId, cell.kind) }
            MenuSeparator {}
            FkMenuItem { text: qsTr("Move to Start"); enabled: !App.readOnly; onTriggered: App.libraryMove(cell.entryId, "first") }
            FkMenuItem { text: qsTr("Move Earlier"); enabled: !App.readOnly; onTriggered: App.libraryMove(cell.entryId, "earlier") }
            FkMenuItem { text: qsTr("Move Later"); enabled: !App.readOnly; onTriggered: App.libraryMove(cell.entryId, "later") }
            FkMenuItem { text: qsTr("Move to End"); enabled: !App.readOnly; onTriggered: App.libraryMove(cell.entryId, "last") }
        }
    }
}
