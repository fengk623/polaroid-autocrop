// UX-05 (U019): the library home page — one card per known library (cover, name, counts, last opened); New, Open,
// Import project; double-click enters a library; Rename, Show in the file manager and Remove from List (never
// deletes) on the card's menu.
// F17 A21 (U036, spec §4.16): cards in the grid's cell language on surfaceGrid (cellFill, no border; selected =
// cellSelected + border, with the keyboard focus cellCurrent + an accent ring with a dark gap around the cover);
// one meta line with the relative time (the full dates in its tooltip); the explanation in an (i) tooltip;
// keyboard: arrows move, Enter opens, F2 renames, Delete / Backspace removes from the list after confirming.
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

Rectangle {
    id: home
    objectName: "homePage"
    required property var cmd
    color: Theme.surfaceGrid
    /// The folder of the selected card (kept when the list refreshes).
    property string selected: ""
    readonly property alias removeConfirm: removeConfirm
    readonly property var selectedCard: grid.currentItem ? grid.currentItem.modelData : null
    onVisibleChanged: if (visible) { App.refreshHome(); Qt.callLater(() => { if (home.visible) grid.forceActiveFocus() }) }

    function indexOfFolder(folder) {
        const cards = grid.model || []
        for (let i = 0; i < cards.length; ++i)
            if (cards[i].folder === folder) return i
        return -1
    }
    function select(index) {
        grid.currentIndex = index
        grid.forceActiveFocus()
    }
    function openCurrent() {
        const c = home.selectedCard
        if (c && c.exists) home.cmd.enterLibrary(c.folder)
    }
    function canRename(c) { return c && c.exists && c.readable && !c.inUse }
    function renameCurrent() {
        const c = home.selectedCard
        if (home.canRename(c)) home.cmd.renameLibrary(c.folder, c.name)
    }
    function askRemove(c) { if (c) removeConfirm.ask(c.folder, c.name) }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.spacing2xl
        spacing: Theme.spacingXl
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingMd
            Text {
                text: qsTr("Libraries")
                font.pixelSize: Theme.fontPageTitle
                font.weight: Font.DemiBold
                color: Theme.textPrimary
                Layout.minimumWidth: implicitWidth // never elided: the spacer below takes the free width
            }
            // the explanation, asked for (principle 4): hover or keyboard focus shows it
            ToolBtn {
                id: infoBtn
                objectName: "homeInfo"
                iconName: "info"
                Accessible.name: qsTr("About libraries")
                Accessible.description: infoTip.text
                ToolTip {
                    id: infoTip
                    visible: infoBtn.hovered || infoBtn.visualFocus
                    delay: infoBtn.visualFocus ? 0 : 300
                    width: Math.min(implicitWidth, 360)
                    text: qsTr("A library keeps your scans, prints, ratings and edits together. The scans stay where they are on disk. Double-click a library or press Enter to open it.")
                }
            }
            Item { Layout.fillWidth: true }
            FkButton { objectName: "homeOpen"; text: qsTr("Open Library…"); onClicked: home.cmd.openLibrary() }
            FkButton { objectName: "homeImport"; text: qsTr("Import Project…"); onClicked: home.cmd.importProjectAsLibrary() }
            FkButton { objectName: "homeNew"; primary: true; text: qsTr("New Library…"); onClicked: home.cmd.newLibrary() }
        }
        GridView {
            id: grid
            objectName: "libraryCards"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            focus: true
            keyNavigationEnabled: true
            highlightFollowsCurrentItem: false
            cellWidth: 232
            // cover 16:10 inside the card's padding, then the name row and the meta line (ST-U042-4: measured, so
            // a Chinese caption line or a larger font never pushes the meta line out of the card)
            cellHeight: Math.round((cellWidth - 4 * Theme.spacingMd) * 10 / 16) + 4 * Theme.spacingMd
                        + 3 * Theme.spacingXs + Theme.spacing2xs + Theme.controlH + Math.ceil(metaProbe.implicitHeight)
            Text { id: metaProbe; visible: false; text: "国Ag"; font.pixelSize: Theme.fontCaption }
            model: App.libraryCards
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            onCurrentIndexChanged: if (currentIndex >= 0 && currentIndex < count) home.selected = model[currentIndex].folder
            // a refreshed list keeps the selected library selected
            onCountChanged: Qt.callLater(() => {
                const i = home.indexOfFolder(home.selected)
                grid.currentIndex = i >= 0 ? i : Math.min(Math.max(grid.currentIndex, 0), grid.count - 1)
            })
            Keys.onReturnPressed: home.openCurrent()
            Keys.onEnterPressed: home.openCurrent()
            Keys.onPressed: (e) => {
                if (e.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) return
                if (e.key === Qt.Key_F2) { home.renameCurrent(); e.accepted = true }
                else if (e.key === Qt.Key_Delete || e.key === Qt.Key_Backspace) { home.askRemove(home.selectedCard); e.accepted = true }
            }
            delegate: Item {
                id: cell
                required property var modelData
                required property int index
                objectName: "libraryCard"
                Accessible.role: Accessible.ListItem // A-Q-L13 (the grid's arrows, Enter, F2 and Delete act on it)
                Accessible.name: modelData.name
                readonly property bool isSelected: grid.currentIndex === index
                readonly property bool isCurrent: isSelected && grid.activeFocus
                width: grid.cellWidth
                height: grid.cellHeight
                HoverHandler { id: cardHover }
                Rectangle {
                    id: card
                    objectName: "libraryCardBody"
                    anchors.fill: parent
                    anchors.margins: Theme.spacingMd
                    radius: Theme.radiusCard
                    color: cell.isCurrent ? Theme.cellCurrent : cell.isSelected ? Theme.cellSelected
                         : cardHover.hovered ? Theme.cellHover : Theme.cellFill
                    border.width: cell.isSelected && !cell.isCurrent ? Theme.cellSelectedBorderWidth : 0
                    border.color: Theme.cellSelectedBorder
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: Theme.spacingMd
                        spacing: Theme.spacingXs
                        Item {
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.round(width * 10 / 16)
                            // current: accent ring with a dark gap around the cover (visible on white covers)
                            Rectangle {
                                objectName: "libraryCardRing"
                                visible: cell.isCurrent
                                anchors.fill: parent
                                anchors.margins: -(Theme.cellCurrentGapWidth + Theme.cellCurrentRingWidth)
                                radius: Theme.radiusControl + Theme.cellCurrentGapWidth + Theme.cellCurrentRingWidth
                                color: "transparent"
                                border.width: Theme.cellCurrentRingWidth
                                border.color: Theme.cellCurrentRing
                                Rectangle {
                                    anchors.fill: parent
                                    anchors.margins: Theme.cellCurrentRingWidth
                                    radius: Theme.radiusControl + Theme.cellCurrentGapWidth
                                    color: "transparent"
                                    border.width: Theme.cellCurrentGapWidth
                                    border.color: Theme.cellCurrentGap
                                }
                            }
                            Rectangle {
                                anchors.fill: parent
                                radius: Theme.radiusControl
                                color: Theme.surfaceWell
                                clip: true
                                Image {
                                    anchors.fill: parent
                                    visible: cell.modelData.cover.length > 0
                                    source: cell.modelData.cover
                                    fillMode: Image.PreserveAspectCrop
                                    asynchronous: true
                                    cache: false
                                }
                                Text {
                                    anchors.centerIn: parent
                                    visible: cell.modelData.cover.length === 0
                                    text: cell.modelData.name.length ? cell.modelData.name.charAt(0).toUpperCase() : "?"
                                    font.pixelSize: Theme.fontDisplay
                                    font.weight: Font.DemiBold
                                    color: Theme.textTertiary
                                }
                                Badge {
                                    objectName: "libraryCardStatus"
                                    anchors.left: parent.left
                                    anchors.top: parent.top
                                    anchors.margins: Theme.spacingSm
                                    visible: cell.modelData.current || cell.modelData.inUse || !cell.modelData.exists
                                    textColor: !cell.modelData.exists ? Theme.warning : Theme.textPrimary
                                    text: !cell.modelData.exists ? qsTr("Missing")
                                          : cell.modelData.current ? (cell.modelData.readOnly ? qsTr("Open · read-only") : qsTr("Open"))
                                          : qsTr("In use elsewhere")
                                }
                            }
                        }
                        Item { Layout.preferredHeight: Theme.spacing2xs }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.spacingXs
                            Text {
                                Layout.fillWidth: true
                                text: cell.modelData.name
                                elide: Text.ElideRight
                                font.pixelSize: Theme.fontCardTitle
                                font.weight: Font.DemiBold
                                color: Theme.textPrimary
                            }
                            // hover-only (cell language); the keyboard has F2 / Delete / Enter
                            ToolBtn {
                                objectName: "libraryCardMenu"
                                implicitWidth: Theme.controlH
                                implicitHeight: Theme.controlH
                                opacity: cardHover.hovered || cardMenu.visible || visualFocus ? 1 : 0
                                iconName: "more"
                                tip: qsTr("More")
                                onClicked: { home.select(cell.index); cardMenu.popup() }
                            }
                        }
                        Text {
                            objectName: "libraryCardMeta"
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontCaption
                            color: Theme.textSecondary
                            text: !cell.modelData.exists ? qsTr("Folder not found")
                                  : cell.modelData.scans < 0 ? qsTr("Not saved yet")
                                  : qsTr("%1 scans · %2 prints").arg(cell.modelData.scans).arg(cell.modelData.prints)
                                    + (cell.modelData.openedAgo ? " · " + qsTr("opened %1").arg(cell.modelData.openedAgo) : "")
                            readonly property string fullDates: [cell.modelData.openedFull ? qsTr("Opened %1").arg(cell.modelData.openedFull) : "",
                                                                 cell.modelData.modifiedFull ? qsTr("Modified %1").arg(cell.modelData.modifiedFull) : ""]
                                                                .filter(s => s.length).join("\n")
                            HoverHandler { id: metaHover }
                            ToolTip.visible: metaHover.hovered && fullDates.length > 0
                            ToolTip.delay: 600
                            ToolTip.text: fullDates
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        z: -1
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (m) => {
                            home.select(cell.index)
                            if (m.button === Qt.RightButton) cardMenu.popup()
                        }
                        onDoubleClicked: (m) => { if (m.button === Qt.LeftButton && cell.modelData.exists) home.cmd.enterLibrary(cell.modelData.folder) }
                    }
                    FkMenu {
                        id: cardMenu
                        FkMenuItem { text: qsTr("Open"); enabled: cell.modelData.exists; onTriggered: home.cmd.enterLibrary(cell.modelData.folder) }
                        FkMenuItem { text: qsTr("Rename…"); enabled: home.canRename(cell.modelData); onTriggered: home.cmd.renameLibrary(cell.modelData.folder, cell.modelData.name) }
                        FkMenuItem { text: App.platform === "macos" ? qsTr("Show in Finder") : qsTr("Show in Explorer"); enabled: cell.modelData.exists; onTriggered: App.revealInFileManager(cell.modelData.folder) }
                        MenuSeparator {}
                        FkMenuItem { text: qsTr("Remove from List…"); onTriggered: home.askRemove(cell.modelData) }
                    }
                }
            }
            // nothing yet: one clear first step
            Column {
                anchors.centerIn: parent
                visible: grid.count === 0
                spacing: Theme.spacingLg
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("No libraries yet")
                    font.pixelSize: Theme.fontDialogTitle
                    font.weight: Font.DemiBold
                    color: Theme.textPrimary
                }
                FkButton { anchors.horizontalCenter: parent.horizontalCenter; primary: true; text: qsTr("Create a Library…"); onClicked: home.cmd.newLibrary() }
            }
        }
    }

    // Delete: Remove from List asks first (the folder stays on disk; Cancel is the default)
    FkDialog {
        id: removeConfirm
        objectName: "removeLibraryConfirm"
        parent: Overlay.overlay
        property string folder: ""
        property string name: ""
        function ask(f, n) { folder = f; name = n; open() }
        title: qsTr("Remove from list?")
        contentItem: ColumnLayout {
            spacing: Theme.spacingLg
            Text {
                Layout.fillWidth: true; wrapMode: Text.WordWrap; font.pixelSize: Theme.fontBody; color: Theme.textPrimary
                text: qsTr("“%1” is removed from this list. The library folder and everything in it stay on disk; open it again with Open Library….").arg(removeConfirm.name)
            }
            FkButtonRow {
                Layout.fillWidth: true
                dialog: removeConfirm
                destructive: true
                primaryName: "removeLibraryAccept"
                primaryText: qsTr("Remove")
                onAccepted: { removeConfirm.close(); App.forgetLibrary(removeConfirm.folder) }
            }
        }
        onClosed: Qt.callLater(() => { if (home.visible) grid.forceActiveFocus() })
    }
}
