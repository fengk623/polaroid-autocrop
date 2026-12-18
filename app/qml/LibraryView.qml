// UX-05 (U020): inside a library — the prints or the scans as a grid or one at a time, sorted by any of the
// fourteen keys (either direction), filtered by rating, pick, colour and text. Only the cells on screen exist
// and only they ask for thumbnails (FK-005). Double-click a print to edit it; double-click a scan for its prints.
// F17 A15–A16 (U034, pro-polish §4.2/§4.15): one library bar (≤ 36 px) — view · list · scope chips · count ·
// sort · thumbnail size · Filter; the filter row opens below it only when asked (\); every empty view offers a
// way out (EmptyState). The single view is a loupe (LibrarySingleView).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FrameKeeper.Core

Rectangle {
    id: view
    objectName: "libraryView"
    required property var cmd
    color: Theme.surfaceGrid
    readonly property var v: App.libraryView
    readonly property bool single: v.mode === "single"
    readonly property bool scansList: v.show === "scans"
    readonly property string currentId: scansList ? App.currentScanId : App.currentItemId
    property int rev: 0 // the single view's picture is read again when its scan's images change
    // ST-U049-1: where the current entry was in the shown list the last time the list had it
    readonly property int listIndex: { App.libraryView; App.libraryGrid.count; return App.libraryGrid.indexOf(currentId) }
    property int lastIndex: -1
    onListIndexChanged: if (listIndex >= 0) lastIndex = listIndex
    Connections {
        target: App
        function onScanImageChanged(id) { view.rev++ }
    }
    function focusGrid() { if (!single) grid.forceActiveFocus(); else singleView.forceActiveFocus() }
    onVisibleChanged: if (visible) Qt.callLater(focusGrid)
    onSingleChanged: if (visible) Qt.callLater(focusGrid) // keys follow the view that is shown (once it is)

    // the window's typing guard (as Main.qml's): single-key shortcuts never act while a field takes typing
    readonly property bool typing: {
        const f = Window.activeFocusItem
        return f !== null && f.hasOwnProperty("cursorPosition") && !f.readOnly
    }

    // ---- filters and scope
    property bool filterOpen: false
    // F17 A4/A5: with the library's rails hidden (Tab) the bar carries the workspace switch and the activity
    // indicator, which otherwise sit in the left rail (Main.qml sets this)
    property bool showWorkspaceSwitch: false
    readonly property bool filterActive: v.minRating > 0 || v.pick !== "any" || v.color !== "any" || (v.text || "").length > 0
    readonly property bool scanScope: !scansList && (v.scanId || "").length > 0
    readonly property bool folderScope: (v.folder || "").length > 0
    function clearFilter() {
        App.setLibraryView("minRating", 0)
        App.setLibraryView("pick", "any")
        App.setLibraryView("color", "any")
        App.setLibraryView("text", "")
    }
    Shortcut { sequence: "\\"; enabled: view.visible && !view.typing; onActivated: view.filterOpen = !view.filterOpen }

    // ---- thumbnail size (persisted; the slider, Ctrl/⌘ + wheel over the grid)
    readonly property int thumbSize: Math.max(Theme.thumbSizeMin, Math.min(Theme.thumbSizeMax,
                                              App.settings.libraryThumbSize || Theme.thumbSizeDefault))
    function setThumbSize(px) {
        App.setSetting("libraryThumbSize", Math.round(Math.max(Theme.thumbSizeMin, Math.min(Theme.thumbSizeMax, px))))
    }

    component ScopeChip: Rectangle {
        id: chip
        property string text
        property string tip
        signal cleared()
        implicitHeight: Theme.chipH + Theme.spacingXs
        implicitWidth: chipText.implicitWidth + Theme.spacingMd + chipClose.width
        radius: Theme.radiusControl
        color: Theme.controlFill
        border.width: Theme.dark ? 0 : 1
        border.color: Theme.controlStroke
        Layout.fillWidth: true
        Layout.maximumWidth: implicitWidth
        Layout.minimumWidth: chipClose.width + Theme.spacingXl
        Text {
            id: chipText
            objectName: "libraryScopeText"
            anchors.left: parent.left
            anchors.leftMargin: Theme.spacingMd
            anchors.right: chipClose.left
            anchors.verticalCenter: parent.verticalCenter
            text: chip.text
            elide: Text.ElideMiddle
            font.pixelSize: Theme.fontCaption
            color: Theme.textPrimary
        }
        ToolBtn {
            id: chipClose
            objectName: "libraryScopeClear"
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: Theme.chipH + Theme.spacingXs
            implicitHeight: Theme.chipH + Theme.spacingXs
            iconName: "close"
            tip: chip.tip
            iconSize: Theme.iconInline
            onClicked: chip.cleared()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        // ---- the library bar: view · list · scope · count · sort · size · Filter
        Rectangle {
            id: bar
            objectName: "libraryBar"
            Layout.fillWidth: true
            implicitHeight: Theme.libraryBar
            color: Theme.surfacePanel
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.lineSection }
            // what is shown follows the room there is (M10/U039d: the centre can be as narrow as Theme.centreMin)
            readonly property int gap: Theme.spacingSm
            TextMetrics { id: gridWord; font.pixelSize: Theme.fontBody; text: qsTr("Grid") }
            TextMetrics { id: singleWord; font.pixelSize: Theme.fontBody; text: qsTr("Single") }
            readonly property real modeTextW: Math.max(44, Theme.iconButton + Theme.spacingXs + gridWord.advanceWidth + 20)
                                              + Math.max(44, Theme.iconButton + Theme.spacingXs + singleWord.advanceWidth + 20) + 6
            readonly property real modeIconW: 2 * 32 + 6
            // what the bar holds besides the view switch, the scope chips, the count, the sort and the size
            readonly property real switchW: view.showWorkspaceSwitch ? barSwitch.implicitWidth + barActivity.implicitWidth + 2 * gap : 0
            readonly property real baseW: 2 * Theme.spacingMd + showSeg.implicitWidth + Theme.hit + 8 * gap + switchW
            readonly property real chipsMinW: (view.scanScope ? 72 + gap : 0) + (view.folderScope ? 72 + gap : 0)
            readonly property real chipsFullW: (view.scanScope ? scanChip.implicitWidth + gap : 0)
                                               + (view.folderScope ? folderChip.implicitWidth + gap : 0)
            readonly property real sortW: sortCombo.implicitWidth + gap + Theme.hit
            readonly property real sliderW: 96
            // dropped in this order as the room shrinks: the count, the slider (a button), the view words, the
            // sort combo (a button with the same choices)
            readonly property bool showCount: width >= baseW + modeTextW + chipsFullW + countText.implicitWidth + sortW + sliderW + Theme.spacingXl
            readonly property bool showSlider: width >= baseW + modeTextW + chipsMinW + sortW + sliderW
            readonly property bool modeText: width >= baseW + modeTextW + chipsMinW + sortW + Theme.hit
            readonly property bool comboFits: width >= baseW + modeIconW + chipsMinW + sortW + Theme.hit
            RowLayout {
                objectName: "libraryToolbar"
                anchors.fill: parent
                anchors.leftMargin: Theme.spacingMd
                anchors.rightMargin: Theme.spacingMd
                anchors.bottomMargin: 1
                spacing: bar.gap
                WorkspaceSwitch {
                    id: barSwitch
                    objectName: "libraryBarWorkspaceSwitch"
                    visible: view.showWorkspaceSwitch
                }
                ActivityIndicator {
                    id: barActivity
                    objectName: "activityLibraryBar"
                    visible: view.showWorkspaceSwitch
                    cmd: view.cmd
                    popoverEdge: "left"
                    compact: true
                }
                Segmented {
                    objectName: "libraryMode"
                    iconOnly: !bar.modeText
                    model: [{ text: qsTr("Grid"), value: "grid", tip: qsTr("Grid (G)"), icon: "grid" },
                            { text: qsTr("Single"), value: "single", tip: qsTr("Single (E)"), icon: "single" }]
                    value: view.v.mode
                    onActivated: (x) => App.setLibraryView("mode", x)
                }
                Segmented {
                    id: showSeg
                    objectName: "libraryShow"
                    model: [{ text: qsTr("Prints %1").arg(view.v.prints), value: "prints" },
                            { text: qsTr("Scans %1").arg(view.v.scans), value: "scans" }]
                    value: view.v.show
                    onActivated: (x) => App.setLibraryView("show", x)
                }
                // what the list is limited to (one scan's prints, one folder), each with its way back
                RowLayout {
                    objectName: "libraryScope"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: Theme.spacingXs
                    ScopeChip {
                        id: scanChip
                        objectName: "libraryScopeScan"
                        visible: view.scanScope
                        text: qsTr("Prints of %1").arg(view.v.scanName)
                        tip: qsTr("All prints")
                        onCleared: App.setLibraryView("scanId", "")
                    }
                    ScopeChip {
                        id: folderChip
                        objectName: "libraryScopeFolder"
                        visible: view.folderScope
                        text: qsTr("Folder: %1").arg((view.v.folder || "").replace(/^.*[\\/]/, ""))
                        tip: qsTr("All folders")
                        onCleared: App.setLibraryView("folder", "")
                    }
                    Item { Layout.fillWidth: true }
                }
                Text {
                    id: countText
                    objectName: "libraryCount"
                    visible: bar.showCount
                    text: qsTr("%1 of %2 shown").arg(view.v.shown).arg(view.scansList ? view.v.scans : view.v.prints)
                    font.pixelSize: Theme.fontCaption
                    color: Theme.textTertiary
                }
                FkCombo {
                    id: sortCombo
                    objectName: "librarySort"
                    visible: bar.comboFits
                    model: App.librarySortOptions()
                    value: view.v.sort
                    onPicked: (x) => App.setLibraryView("sort", x)
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Sort")
                    ToolTip.delay: 600
                }
                ToolBtn {
                    objectName: "librarySortDirection"
                    visible: bar.comboFits
                    iconName: view.v.descending ? "chevronDown" : "chevronUp"
                    tip: view.v.descending ? qsTr("Descending") : qsTr("Ascending")
                    onClicked: App.setLibraryView("descending", !view.v.descending)
                }
                // the narrowest bar: the same choices from a button
                ToolBtn {
                    id: sortButton
                    objectName: "librarySortButton"
                    visible: !bar.comboFits
                    iconName: "sort"
                    tip: qsTr("Sort: %1").arg(sortCombo.displayText) + " · " + (view.v.descending ? qsTr("Descending") : qsTr("Ascending"))
                    onClicked: sortMenu.popup(sortButton, 0, sortButton.height)
                    FkMenu {
                        id: sortMenu
                        Instantiator {
                            model: App.librarySortOptions()
                            delegate: FkMenuItem {
                                required property var modelData
                                text: modelData.text
                                keys: view.v.sort === modelData.value ? "✓" : ""
                                onTriggered: App.setLibraryView("sort", modelData.value)
                            }
                            onObjectAdded: (i, o) => sortMenu.insertItem(i, o)
                            onObjectRemoved: (i, o) => sortMenu.removeItem(o)
                        }
                        MenuSeparator {}
                        FkMenuItem { text: qsTr("Ascending"); keys: view.v.descending ? "" : "✓"; onTriggered: App.setLibraryView("descending", false) }
                        FkMenuItem { text: qsTr("Descending"); keys: view.v.descending ? "✓" : ""; onTriggered: App.setLibraryView("descending", true) }
                    }
                }
                Slider {
                    id: sizeSlider
                    objectName: "libraryThumbSize"
                    visible: bar.showSlider
                    Layout.preferredWidth: 96
                    from: Theme.thumbSizeMin
                    to: Theme.thumbSizeMax
                    stepSize: 4
                    value: view.thumbSize
                    focusPolicy: Qt.TabFocus
                    onMoved: view.setThumbSize(value)
                    Accessible.name: qsTr("Thumbnail size")
                    // W-13 (#81): an own tip whose text follows the value (the shared tip kept the text it had
                    // when its delay started: after a quick drag it showed the old size)
                    ToolTip {
                        objectName: "libraryThumbSizeTip"
                        parent: sizeSlider
                        visible: sizeSlider.hovered || sizeSlider.pressed
                        delay: 600
                        text: qsTr("Thumbnail size (%1 + wheel)").arg(view.cmd.mod.replace("+", "")) + " · " + view.thumbSize + " px"
                    }
                    background: Rectangle {
                        x: sizeSlider.leftPadding
                        y: sizeSlider.topPadding + sizeSlider.availableHeight / 2 - height / 2
                        width: sizeSlider.availableWidth
                        height: 4
                        radius: 2
                        color: Theme.controlFill
                        Rectangle { width: sizeSlider.visualPosition * parent.width; height: parent.height; radius: 2; color: Theme.textTertiary }
                    }
                    handle: Rectangle {
                        x: sizeSlider.leftPadding + sizeSlider.visualPosition * (sizeSlider.availableWidth - width)
                        y: sizeSlider.topPadding + sizeSlider.availableHeight / 2 - height / 2
                        width: 12; height: 12; radius: 6
                        color: sizeSlider.pressed ? Theme.textPrimary : Theme.textSecondary
                        border.color: Theme.accent
                        border.width: sizeSlider.visualFocus ? Theme.focusRingWidth : 0
                    }
                }
                ToolBtn {
                    objectName: "libraryThumbSizeButton"
                    visible: !bar.showSlider
                    iconName: "thumbSize"
                    tip: qsTr("Thumbnail size")
                    onClicked: sizePopup.open()
                    Popup {
                        id: sizePopup
                        y: parent.height + Theme.spacingXs
                        x: parent.width - width
                        padding: Theme.spacingMd
                        background: Rectangle { color: Theme.surfacePanel; border.color: Theme.lineSection; radius: Theme.radiusCard }
                        contentItem: Slider {
                            implicitWidth: 160
                            from: Theme.thumbSizeMin
                            to: Theme.thumbSizeMax
                            stepSize: 4
                            value: view.thumbSize
                            onMoved: view.setThumbSize(value)
                        }
                    }
                }
                ToolBtn {
                    id: filterToggle
                    objectName: "libraryFilterToggle"
                    iconName: "filter"
                    active: view.filterOpen
                    tip: view.filterActive ? qsTr("Filter (on)") : qsTr("Filter")
                    shortcutText: "\\"
                    onClicked: view.filterOpen = !view.filterOpen
                    Rectangle {
                        objectName: "libraryFilterDot"
                        visible: view.filterActive
                        width: 6; height: 6; radius: 3
                        color: Theme.accent
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 4
                    }
                }
            }
        }
        // ---- the filter row (toggled with \ or the Filter button)
        Rectangle {
            id: filterRow
            visible: view.filterOpen
            readonly property bool narrow: width < 640
            Layout.fillWidth: true
            implicitHeight: Theme.libraryBar
            color: Theme.surfacePanel
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.lineSection }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.spacingMd
                anchors.rightMargin: Theme.spacingMd
                anchors.bottomMargin: 1
                spacing: Theme.spacingSm
                objectName: "libraryFilterBar"
                Text {
                    visible: !filterRow.narrow
                    text: qsTr("Show")
                    font.pixelSize: Theme.fontBody
                    color: Theme.textSecondary
                }
                FkCombo {
                    objectName: "libraryMinRating"
                    Layout.minimumWidth: 92
                    Layout.maximumWidth: filterRow.narrow ? 104 : -1
                    // U033 (F17 A10): words, not star glyphs (a glyph the font lacks draws a box, AGENTS.md T24)
                    model: [{ text: qsTr("Any rating"), value: 0 }, { text: qsTr("1+ stars"), value: 1 }, { text: qsTr("2+ stars"), value: 2 },
                            { text: qsTr("3+ stars"), value: 3 }, { text: qsTr("4+ stars"), value: 4 }, { text: qsTr("5 stars"), value: 5 }]
                    value: view.v.minRating
                    onPicked: (x) => App.setLibraryView("minRating", x)
                }
                FkCombo {
                    objectName: "libraryPick"
                    Layout.minimumWidth: 92
                    Layout.maximumWidth: filterRow.narrow ? 104 : -1
                    model: [{ text: qsTr("Any pick"), value: "any" }, { text: qsTr("Picked"), value: "picked" },
                            { text: qsTr("Unflagged"), value: "unflagged" }, { text: qsTr("Rejected"), value: "rejected" }]
                    value: view.v.pick
                    onPicked: (x) => App.setLibraryView("pick", x)
                }
                FkCombo {
                    objectName: "libraryColor"
                    Layout.minimumWidth: 92
                    Layout.maximumWidth: filterRow.narrow ? 104 : -1
                    model: [{ text: qsTr("Any color"), value: "any" }, { text: qsTr("No color"), value: "none" },
                            { text: qsTr("Red"), value: "red" }, { text: qsTr("Yellow"), value: "yellow" },
                            { text: qsTr("Green"), value: "green" }, { text: qsTr("Blue"), value: "blue" },
                            { text: qsTr("Purple"), value: "purple" }]
                    value: view.v.color
                    onPicked: (x) => App.setLibraryView("color", x)
                }
                TextField {
                    id: search
                    objectName: "librarySearch"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 60
                    Layout.maximumWidth: 240
                    implicitHeight: Theme.controlH
                    placeholderText: filterRow.narrow ? qsTr("Search") : qsTr("File name or label")
                    placeholderTextColor: Theme.textTertiary
                    font.pixelSize: Theme.fontBody
                    color: Theme.textPrimary
                    text: view.v.text
                    background: Rectangle { radius: Theme.radius; color: Theme.controlFill; border.color: search.activeFocus ? Theme.accent : Theme.controlStroke; border.width: search.activeFocus ? 2 : 1 }
                    onTextEdited: App.setLibraryView("text", text)
                    Keys.onEscapePressed: { text = ""; App.setLibraryView("text", ""); view.focusGrid() }
                }
                Item { Layout.fillWidth: true }
                FkButton {
                    objectName: "libraryFilterClear"
                    Layout.minimumWidth: implicitWidth
                    implicitHeight: Theme.controlH
                    text: qsTr("Clear")
                    enabled: view.filterActive
                    onClicked: { view.clearFilter(); view.focusGrid() }
                }
            }
        }
        // ---- the grid (only the cells on screen exist) or one at a time
        Item {
            id: content
            Layout.fillWidth: true
            Layout.fillHeight: true
            GridView {
                id: grid
                objectName: "libraryGrid"
                visible: !view.single
                anchors.fill: parent
                anchors.leftMargin: Theme.spacingXs
                anchors.topMargin: Theme.spacingXs
                clip: true
                focus: true
                cacheBuffer: 0
                // the columns fill the width: cells grow from the chosen size until one more fits
                readonly property int columns: Math.max(1, Math.floor(width / view.thumbSize))
                cellWidth: Math.floor(width / columns)
                cellHeight: cellWidth + Theme.cellCaption
                model: App.libraryGrid
                boundsBehavior: Flickable.StopAtBounds
                keyNavigationEnabled: true
                // re-read whenever the list is rebuilt (a sort, a filter, a new rating): an index is only valid in
                // the order it was taken from
                currentIndex: { App.libraryView; return App.libraryGrid.indexOf(view.currentId) }
                onCurrentIndexChanged: {
                    const id = App.libraryGrid.idAt(currentIndex)
                    // M1: only while the grid is shown (hidden, it kept the keys and changed the edited print)
                    if (id.length && id !== view.currentId && activeFocus && view.visible && grid.visible) App.librarySelect(id)
                }
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                Keys.onReturnPressed: if (view.visible) view.open(App.libraryGrid.idAt(currentIndex), view.scansList ? "scan" : "print")
                delegate: LibraryCell {
                    cmd: view.cmd
                    width: grid.cellWidth
                    height: grid.cellHeight
                    onActivate: (id, kind) => view.open(id, kind)
                    onSelectRequested: (id, mods) => {
                        grid.forceActiveFocus()
                        App.librarySelect(id, (mods & Qt.ShiftModifier) !== 0, (mods & (Qt.ControlModifier | Qt.MetaModifier)) !== 0)
                    }
                }
            }
            // Ctrl/⌘ + wheel over the grid changes the thumbnail size (a plain wheel still scrolls the grid)
            Item {
                objectName: "libraryGridZoom"
                anchors.fill: grid
                visible: grid.visible
                WheelHandler {
                    acceptedModifiers: Qt.ControlModifier
                    onWheel: (w) => {
                        const d = w.angleDelta.y !== 0 ? w.angleDelta.y : w.pixelDelta.y
                        if (d !== 0) view.setThumbSize(view.thumbSize + d / 120 * 16)
                    }
                }
            }
            LibrarySingleView {
                id: singleView
                visible: view.single && App.libraryGrid.count > 0
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: libraryFilmstrip.visible ? libraryFilmstrip.top : parent.bottom
                focus: view.single
                currentId: view.currentId
                scansList: view.scansList
                rev: view.rev
                typing: view.typing
                // ST-U049-1: a key may make the filter hide the print shown; the list then no longer has it, so the
                // step goes on from the place it had (the print after it took that place), not from the start
                onStepRequested: (d) => {
                    const at = App.libraryGrid.indexOf(view.currentId)
                    const id = App.libraryGrid.idAt(at >= 0 ? at + d : view.lastIndex + (d > 0 ? d - 1 : d))
                    if (id.length) App.librarySelect(id)
                }
                onOpenRequested: view.open(view.currentId, view.scansList ? "scan" : "print")
                onVisibleChanged: if (visible && view.currentId.length) App.libraryRequestPreview(view.scansList ? view.currentId : App.currentScanId)
                Connections {
                    target: App
                    function onSelectionChanged() { if (singleView.visible) App.libraryRequestPreview(App.currentScanId) }
                }
            }
            // F17 U035b (pro-polish §4.8 a): the filmstrip under the single view — the library's filtered list; a
            // click shows that print (the single view keeps the keys), a double-click opens it
            Filmstrip {
                id: libraryFilmstrip
                objectName: "libraryFilmstrip"
                library: true
                cmd: view.cmd
                currentId: view.currentId
                visible: singleView.visible && App.settings.showFilmstrip !== false
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: implicitHeight
                onCellActivated: singleView.forceActiveFocus()
                onOpenRequested: (id, kind) => view.open(id, kind)
            }
            // ---- nothing to show: always a way out
            EmptyState {
                id: empty
                objectName: "libraryEmpty"
                anchors.centerIn: parent
                visible: App.libraryGrid.count === 0
                readonly property string reason: view.v.prints + view.v.scans === 0 ? "library"
                                                 : view.filterActive ? "filter"
                                                 : view.scanScope ? "scan"
                                                 : view.folderScope ? "folder"
                                                 : !view.scansList && view.v.prints === 0 ? "noPrints" : "other"
                iconName: reason === "library" ? "import" : reason === "filter" ? "filter" : reason === "folder" ? "folder" : "frame"
                title: reason === "library" ? qsTr("This library is empty")
                       : reason === "filter" ? (view.scansList ? qsTr("No scans match the filter") : qsTr("No prints match the filter"))
                       : reason === "scan" ? qsTr("This scan has no prints")
                       : reason === "folder" ? qsTr("No scans in this folder")
                       : reason === "noPrints" ? qsTr("No prints found yet")
                       : qsTr("Nothing to show")
                text: reason === "library" ? qsTr("Import scans, or drop TIFF, JPEG, PNG, WebP, HEIC or DNG files here.")
                      : reason === "filter" ? qsTr("%n item(s) hidden by the filter.", "", view.scansList ? view.v.scans : view.v.prints)
                      : reason === "scan" ? qsTr("Detect its prints in Edit Photos, or show every print.")
                      : reason === "folder" ? qsTr("The scans of this library are in other folders.")
                      : reason === "noPrints" ? qsTr("No prints were detected in the scans of this library yet.")
                      : ""
                primaryText: reason === "library" ? qsTr("Import Scans…")
                             : reason === "filter" ? qsTr("Clear Filter")
                             : reason === "scan" ? qsTr("All Prints")
                             : reason === "folder" ? qsTr("All Folders")
                             : reason === "noPrints" ? qsTr("Show Scans")
                             : ""
                primaryIcon: reason === "library" ? "import" : ""
                secondaryText: reason === "library" ? qsTr("Import Folder…")
                               : reason === "filter" ? (view.filterOpen ? "" : qsTr("Show Filter"))
                               : reason === "scan" ? qsTr("Edit This Scan")
                               : reason === "noPrints" ? qsTr("Import Scans…")
                               : ""
                onPrimaryClicked: {
                    if (reason === "library") view.cmd.importScans()
                    else if (reason === "filter") view.clearFilter()
                    else if (reason === "scan") App.setLibraryView("scanId", "")
                    else if (reason === "folder") App.setLibraryView("folder", "")
                    else if (reason === "noPrints") App.setLibraryView("show", "scans")
                    Qt.callLater(view.focusGrid)
                }
                onSecondaryClicked: {
                    if (reason === "library") view.cmd.importFolder()
                    else if (reason === "filter") view.filterOpen = true
                    else if (reason === "scan") { App.librarySelect(view.v.scanId); App.setSetting("workspace", "edit") }
                    else if (reason === "noPrints") view.cmd.importScans()
                }
            }
        }
    }
    /// double-click / Enter: a print opens in Edit Photos (same selection); a scan shows its prints
    function open(id, kind) {
        if (!id || !id.length) return
        if (kind === "scan") {
            App.librarySelect(id)
            App.setLibraryView("show", "prints")
            App.setLibraryView("scanId", id)
            return
        }
        App.librarySelect(id)
        App.setSetting("workspace", "edit")
    }
}
