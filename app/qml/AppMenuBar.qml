// In-window menu bar (Windows/Linux), Alt mnemonics. Single-key shortcuts are shown in the item text
// only (handled behind the typing guard in Main.qml), never as accelerators (ui-reference §2.11).
import QtQuick
import QtQuick.Controls.Basic
import FrameKeeper.Core

MenuBar {
    id: bar
    property var cmd
    property var canvas
    property var win
    background: Rectangle { color: Theme.surfacePanel; Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.lineRegion } }
    delegate: MenuBarItem {
        id: mbi
        contentItem: Text { text: mbi.text.replace("&", ""); font.pixelSize: Theme.fontBody; color: Theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
        background: Rectangle { color: mbi.highlighted ? Theme.hoverOverlay : "transparent" }
    }

    // M6: the shared themed menu (also every context menu); M5: shortcuts shown in the platform's words
    component Item2: FkMenuItem {}
    // #184: the keys of an action are not blocked by Qt's modal popups: nothing acts behind an open dialog (the
    // Mac's menu does the same). Rows without keys cannot be reached there.
    readonly property bool idle: !win || !win.modalOpen
    component Act: Action { enabled: bar.idle }
    component Menu2: FkMenu { minWidth: 280 }

    Menu2 {
        title: qsTr("&File")
        Item2 { objectName: "menuNewProject"; action: Act { text: qsTr("New Project"); shortcut: StandardKey.New; onTriggered: cmd.newProject() } }
        Item2 { action: Act { text: qsTr("Open Project…"); shortcut: StandardKey.Open; onTriggered: cmd.openProject() } }
        MenuSeparator {}
        Item2 { action: Act { text: qsTr("New Library…"); onTriggered: cmd.newLibrary() } }
        Item2 { action: Act { text: qsTr("Open Library…"); onTriggered: cmd.openLibrary() } }
        Item2 { action: Act { text: qsTr("Import Project into New Library…"); onTriggered: cmd.importProjectAsLibrary() } }
        MenuSeparator {}
        Item2 { action: Act { text: qsTr("Recover Unsaved Work…"); onTriggered: cmd.recoverWork() } }
        MenuSeparator {}
        Item2 { objectName: "menuImportScans"; action: Act { text: qsTr("Import Scans…"); shortcut: "Ctrl+I"; onTriggered: cmd.importScans() } }
        Item2 { action: Act { text: qsTr("Import Folder…"); shortcut: "Ctrl+Shift+I"; onTriggered: cmd.importFolder() } }
        MenuSeparator {}
        Item2 { action: Act { text: qsTr("Save"); shortcut: StandardKey.Save; enabled: bar.idle && (!App.readOnly); onTriggered: cmd.save() } }
        Item2 { objectName: "menuSaveAs"; action: Act { text: App.isLibrary ? qsTr("Save Library as Project…") : qsTr("Save As…"); shortcut: "Ctrl+Shift+S"; onTriggered: cmd.saveAs() } }
        MenuSeparator {}
        Item2 { action: Act { text: qsTr("Export Image Areas…"); shortcut: "Ctrl+E"; enabled: bar.idle && (App.counts.prints > 0); onTriggered: cmd.exportImageAreas([]) } }
        // F17 A8 (U031): the top bar's export button (the selection) lives here now
        Item2 { objectName: "menuExportSelected"; action: Act { text: qsTr("Export Selected Image Areas…"); enabled: bar.idle && win.chosenPrints.length > 0; onTriggered: cmd.exportImageAreas() } }
        Item2 { action: Act { text: qsTr("Export Full Prints…"); enabled: bar.idle && (App.counts.prints > 0); onTriggered: cmd.exportFullPrints([]) } }
        Item2 { objectName: "menuRelink"; action: Act { text: qsTr("Relink Graded Files…"); shortcut: "Ctrl+Alt+I"; enabled: bar.idle && (App.counts.prints > 0); onTriggered: cmd.relink() } }
        Item2 { action: Act { text: qsTr("Export Final…"); shortcut: "Ctrl+Shift+E"; enabled: bar.idle && (App.counts.relinked > 0); onTriggered: cmd.exportFinal([]) } }
        MenuSeparator {}
        Item2 { objectName: "menuClose"; action: Act { text: App.isLibrary ? qsTr("Close Library") : qsTr("Close Project"); shortcut: StandardKey.Close; onTriggered: cmd.newProject() } }
        Item2 { action: Act { text: qsTr("Quit"); shortcut: "Ctrl+Q"; onTriggered: win.close() } }
    }
    Menu2 {
        title: qsTr("&Edit")
        Item2 { action: Act { text: qsTr("Undo"); shortcut: StandardKey.Undo; enabled: bar.idle && (App.canUndo); onTriggered: App.undo() } }
        Item2 { action: Act { text: qsTr("Redo"); shortcut: "Ctrl+Shift+Z"; enabled: bar.idle && (App.canRedo); onTriggered: App.redo() } }
        MenuSeparator {}
        Item2 { action: Act { text: qsTr("Select All"); shortcut: StandardKey.SelectAll; onTriggered: App.selectAllItems() } }
        MenuSeparator {}
        Item2 { action: Act { text: qsTr("Settings…"); shortcut: "Ctrl+,"; onTriggered: win.showSettings() } }
    }
    Menu2 {
        title: qsTr("&View")
        Item2 { action: Act { text: qsTr("Zoom In"); onTriggered: canvas.zoomStep(1) } keys: "Ctrl+=" }
        Item2 { action: Act { text: qsTr("Zoom Out"); onTriggered: canvas.zoomStep(-1) } keys: "Ctrl+-" }
        Item2 { action: Act { text: qsTr("Fit"); shortcut: "Ctrl+0"; onTriggered: canvas.fit() } }
        Item2 { action: Act { text: qsTr("100 %"); shortcut: "Ctrl+1"; onTriggered: canvas.zoomTo(100) } }
        Item2 { text: qsTr("Toggle Fit ↔ 100 %"); keys: "Z"; onTriggered: canvas.toggleFit() }
        MenuSeparator {}
        Item2 { text: qsTr("Scan"); keys: "1"; onTriggered: canvas.mode = "scan" }
        Item2 { text: qsTr("Full Print"); keys: "2"; onTriggered: canvas.mode = "print" }
        Item2 { text: qsTr("Image Area"); keys: "3"; onTriggered: canvas.mode = "image" }
        Item2 { text: qsTr("Composite"); keys: "4"; onTriggered: canvas.mode = "composite" }
        Item2 { text: qsTr("Compare Split"); keys: "Y"; enabled: canvas.mode === "composite" && App.currentItem.relinked === true; onTriggered: canvas.compare = !canvas.compare }
        Item2 { text: qsTr("Original ↔ Composite"); keys: "\\"; enabled: canvas.mode === "composite"; onTriggered: canvas.showOriginal = !canvas.showOriginal }
        Item2 { action: Act { text: qsTr("Show/Hide Overlays"); shortcut: "Ctrl+Shift+H"; onTriggered: canvas.showOverlays = !canvas.showOverlays } }
        // F17 A19 (U038c): the image surround (also right-click on the canvas, Settings)
        Menu2 {
            objectName: "menuCanvasSurround"
            title: qsTr("Canvas Background")
            Repeater {
                model: Theme.surroundChoices
                Item2 { required property var modelData; text: modelData.text; keys: (App.settings.canvasSurround || "medium") === modelData.value ? "✓" : ""; onTriggered: App.setSetting("canvasSurround", modelData.value) }
            }
        }
        // pro-polish §4.6 (U034b): library grid cells
        Item2 { objectName: "menuShowBadges"; text: qsTr("Show Badges"); keys: App.settings.libraryBadges !== false ? "✓" : ""; onTriggered: App.setSetting("libraryBadges", App.settings.libraryBadges === false) }
        Item2 { objectName: "menuLabelTint"; text: qsTr("Tint Cells with Color Labels"); keys: App.settings.libraryLabelTint === true ? "✓" : ""; onTriggered: App.setSetting("libraryLabelTint", App.settings.libraryLabelTint !== true) }
        MenuSeparator {}
        Item2 { action: Act { text: qsTr("Left Rail"); shortcut: "Ctrl+Alt+1"; onTriggered: cmd.toggleLeft() } }
        Item2 { action: Act { text: qsTr("Right Rail"); shortcut: "Ctrl+Alt+2"; onTriggered: cmd.toggleRight() } }
        Item2 { action: Act { text: qsTr("Filmstrip"); shortcut: "Ctrl+Alt+3"; onTriggered: cmd.toggleFilmstrip() } }
        Item2 { objectName: "menuFilmstripRatings"; text: qsTr("Ratings and Labels in Filmstrip"); keys: App.settings.filmstripRatings !== false ? "✓" : ""; onTriggered: App.setSetting("filmstripRatings", App.settings.filmstripRatings === false) }
        Item2 { action: Act { text: qsTr("All Panels"); shortcut: "Ctrl+Alt+0"; onTriggered: cmd.toggleAll() } }
        Item2 { action: Act { text: qsTr("Full Screen"); shortcut: "F11"; onTriggered: cmd.toggleFullScreen() } }
        Item2 { text: qsTr("Reset Layout"); onTriggered: cmd.resetLayout() }
    }
    Menu2 {
        objectName: "menuPrint"
        title: qsTr("&Print")
        Item2 { text: qsTr("Previous Print"); keys: "←"; onTriggered: App.stepItem(-1) }
        Item2 { text: qsTr("Next Print"); keys: "→"; onTriggered: App.stepItem(1) }
        Item2 { text: qsTr("Previous Scan"); keys: "Shift+←"; onTriggered: App.stepScan(-1) }
        Item2 { text: qsTr("Next Scan"); keys: "Shift+→"; onTriggered: App.stepScan(1) }
        MenuSeparator {}
        Item2 { objectName: "menuReviewAndNext"; action: Act { text: qsTr("Mark Reviewed and Go to Next"); shortcut: "Ctrl+Return"; enabled: bar.idle && win.currentShown; onTriggered: App.reviewAndNext() } }
        Item2 { objectName: "menuExclude"; text: qsTr("Exclude / Include"); keys: "X"; enabled: win.chosenPrints.length > 0; onTriggered: App.toggleExcludedSelection() }
        MenuSeparator {}
        // UX-03: the same as the tool buttons and the Shift tap
        Item2 { objectName: "menuEditOuter"; text: qsTr("Edit Outer"); keys: "O"; enabled: win.currentShown; onTriggered: canvas.tool = "outer" }
        Item2 { objectName: "menuEditInner"; text: qsTr("Edit Inner"); keys: "I"; enabled: win.currentShown; onTriggered: canvas.tool = "inner" }
        Item2 { objectName: "menuSwitchBoundary"; text: qsTr("Switch Outer ↔ Inner"); keys: qsTr("tap Shift"); enabled: win.currentShown; onTriggered: win.switchBoundary(false) }
        MenuSeparator {}
        // UX-04: the whole scan (every print) vs one print's export orientation — named apart
        Item2 { objectName: "menuRotateScanLeft"; text: qsTr("Rotate Whole Scan 90° Counterclockwise"); enabled: win.currentShown && App.currentScanId.length > 0; onTriggered: App.rotateScan(App.currentScanId, -1) }
        Item2 { objectName: "menuRotateScanRight"; text: qsTr("Rotate Whole Scan 90° Clockwise"); enabled: win.currentShown && App.currentScanId.length > 0; onTriggered: App.rotateScan(App.currentScanId, 1) }
        Item2 { objectName: "menuTurnUprightLeft"; action: Act { text: qsTr("Turn This Print Upright Left"); shortcut: "Ctrl+["; enabled: bar.idle && win.currentShown; onTriggered: App.rotateUpright(App.currentItemId, -1) } }
        Item2 { objectName: "menuTurnUprightRight"; action: Act { text: qsTr("Turn This Print Upright Right"); shortcut: "Ctrl+]"; enabled: bar.idle && win.currentShown; onTriggered: App.rotateUpright(App.currentItemId, 1) } }
        Item2 { objectName: "menuSnapOuter"; text: qsTr("Snap Outer to Edges"); enabled: win.currentShown; onTriggered: App.snapOuter(App.currentItemId) }
        Item2 { objectName: "menuResetToDetected"; text: qsTr("Reset to Detected"); enabled: win.currentShown; onTriggered: App.resetToDetected(App.currentItemId) }
        MenuSeparator {}
        Item2 { text: qsTr("Detect Again"); enabled: win.chosenScans.length > 0; onTriggered: cmd.detectChosen("") }
        Item2 { objectName: "menuCorrectPerspective"; text: qsTr("Correct Perspective"); enabled: win.chosenScans.length > 0; onTriggered: cmd.correctChosen() }
        Item2 { action: Act { text: qsTr("Show Scan in Explorer"); shortcut: "Ctrl+Alt+R"; onTriggered: App.revealInFileManager(App.currentScan.path) } }
    }
    Menu2 {
        title: qsTr("&Help")
        Item2 { action: Act { text: qsTr("Help"); shortcut: "F1"; onTriggered: Qt.openUrlExternally("https://github.com/fengk623/polaroid-autocrop#readme") } }
        Item2 { text: qsTr("Problem Report…"); onTriggered: win.showProblemReport() }
        Item2 { text: qsTr("About FrameKeeper"); onTriggered: win.showAbout() }
    }
}
