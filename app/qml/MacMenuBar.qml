// Native macOS menu bar (Qt Labs Platform). Single-key shortcuts appear in the titles only, so that they
// never fire while typing (ui-reference §2.5, typing guard).
import QtQuick
import Qt.labs.platform as P
import FrameKeeper.Core

P.MenuBar {
    id: bar
    property var cmd
    property var canvas
    property var win
    // M14: native key equivalents are not blocked by Qt's modal popups: nothing acts behind an open dialog
    readonly property bool idle: !win || !win.modalOpen

    P.Menu {
        title: qsTr("File")
        P.MenuItem { enabled: bar.idle; text: qsTr("New Project"); shortcut: StandardKey.New; onTriggered: cmd.newProject() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Open Project…"); shortcut: StandardKey.Open; onTriggered: cmd.openProject() }
        P.MenuSeparator {}
        P.MenuItem { enabled: bar.idle; text: qsTr("New Library…"); onTriggered: cmd.newLibrary() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Open Library…"); onTriggered: cmd.openLibrary() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Import Project into New Library…"); onTriggered: cmd.importProjectAsLibrary() }
        P.MenuSeparator {}
        P.MenuItem { enabled: bar.idle; text: qsTr("Recover Unsaved Work…"); onTriggered: cmd.recoverWork() }
        P.MenuSeparator {}
        P.MenuItem { objectName: "menuImportScans"; enabled: bar.idle; text: qsTr("Import Scans…"); shortcut: "Ctrl+I"; onTriggered: cmd.importScans() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Import Folder…"); shortcut: "Ctrl+Shift+I"; onTriggered: cmd.importFolder() }
        P.MenuSeparator {}
        P.MenuItem { text: qsTr("Save"); shortcut: StandardKey.Save; enabled: bar.idle && (!App.readOnly); onTriggered: cmd.save() }
        P.MenuItem { objectName: "menuSaveAs"; enabled: bar.idle; text: App.isLibrary ? qsTr("Save Library as Project…") : qsTr("Save As…"); shortcut: "Ctrl+Shift+S"; onTriggered: cmd.saveAs() }
        P.MenuSeparator {}
        P.MenuItem { text: qsTr("Export Image Areas…"); shortcut: "Ctrl+E"; enabled: bar.idle && (App.counts.prints > 0); onTriggered: cmd.exportImageAreas([]) }
        // F17 A8 (U031): the top bar's export button (the selection) lives here now
        P.MenuItem { objectName: "menuExportSelected"; text: qsTr("Export Selected Image Areas…"); enabled: bar.idle && win.chosenPrints.length > 0; onTriggered: cmd.exportImageAreas() }
        P.MenuItem { text: qsTr("Export Full Prints…"); enabled: bar.idle && (App.counts.prints > 0); onTriggered: cmd.exportFullPrints([]) }
        P.MenuItem { objectName: "menuRelink"; text: qsTr("Relink Graded Files…"); shortcut: "Ctrl+Alt+I"; enabled: bar.idle && (App.counts.prints > 0); onTriggered: cmd.relink() }
        P.MenuItem { text: qsTr("Export Final…"); shortcut: "Ctrl+Shift+E"; enabled: bar.idle && (App.counts.relinked > 0); onTriggered: cmd.exportFinal([]) }
        P.MenuSeparator {}
        P.MenuItem { objectName: "menuClose"; enabled: bar.idle; text: App.isLibrary ? qsTr("Close Library") : qsTr("Close Project"); shortcut: StandardKey.Close; onTriggered: cmd.newProject() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Quit"); role: P.MenuItem.QuitRole; shortcut: StandardKey.Quit; onTriggered: win.close() }
        P.MenuItem { enabled: bar.idle; text: qsTr("About FrameKeeper"); role: P.MenuItem.AboutRole; onTriggered: win.showAbout() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Settings…"); role: P.MenuItem.PreferencesRole; shortcut: "Ctrl+,"; onTriggered: win.showSettings() }
    }
    P.Menu {
        title: qsTr("Edit")
        P.MenuItem { text: qsTr("Undo"); shortcut: StandardKey.Undo; enabled: bar.idle && (App.canUndo); onTriggered: App.undo() }
        P.MenuItem { text: qsTr("Redo"); shortcut: StandardKey.Redo; enabled: bar.idle && (App.canRedo); onTriggered: App.redo() }
        P.MenuSeparator {}
        P.MenuItem { enabled: bar.idle; text: qsTr("Select All"); shortcut: StandardKey.SelectAll; onTriggered: App.selectAllItems() }
    }
    P.Menu {
        title: qsTr("View")
        P.MenuItem { enabled: bar.idle; text: qsTr("Zoom In"); shortcut: "Ctrl+="; onTriggered: canvas.zoomStep(1) }
        P.MenuItem { enabled: bar.idle; text: qsTr("Zoom Out"); shortcut: "Ctrl+-"; onTriggered: canvas.zoomStep(-1) }
        P.MenuItem { enabled: bar.idle; text: qsTr("Fit"); shortcut: "Ctrl+0"; onTriggered: canvas.fit() }
        P.MenuItem { enabled: bar.idle; text: qsTr("100 %"); shortcut: "Ctrl+1"; onTriggered: canvas.zoomTo(100) }
        P.MenuItem { enabled: bar.idle; text: qsTr("Toggle Fit ↔ 100 %") + "   Z"; onTriggered: canvas.toggleFit() }
        P.MenuSeparator {}
        P.MenuItem { enabled: bar.idle; text: qsTr("Scan") + "   1"; onTriggered: canvas.mode = "scan" }
        P.MenuItem { enabled: bar.idle; text: qsTr("Full Print") + "   2"; onTriggered: canvas.mode = "print" }
        P.MenuItem { enabled: bar.idle; text: qsTr("Image Area") + "   3"; onTriggered: canvas.mode = "image" }
        P.MenuItem { enabled: bar.idle; text: qsTr("Composite") + "   4"; onTriggered: canvas.mode = "composite" }
        P.MenuItem { text: qsTr("Compare Split") + "   Y"; enabled: bar.idle && canvas.mode === "composite" && App.currentItem.relinked === true; onTriggered: canvas.compare = !canvas.compare }
        P.MenuItem { text: qsTr("Original ↔ Composite") + "   \\"; enabled: bar.idle && (canvas.mode === "composite"); onTriggered: canvas.showOriginal = !canvas.showOriginal }
        P.MenuItem { enabled: bar.idle; text: qsTr("Show/Hide Overlays"); shortcut: "Ctrl+Shift+H"; onTriggered: canvas.showOverlays = !canvas.showOverlays }
        // F17 A19 (U038c): the image surround (also right-click on the canvas, Settings)
        P.Menu {
            id: surroundSub
            enabled: bar.idle
            title: qsTr("Canvas Background")
            Instantiator {
                model: Theme.surroundChoices
                delegate: P.MenuItem { required property var modelData; enabled: bar.idle; text: modelData.text; checkable: true; checked: (App.settings.canvasSurround || "medium") === modelData.value; onTriggered: App.setSetting("canvasSurround", modelData.value) }
                onObjectAdded: (i, o) => surroundSub.insertItem(i, o)
                onObjectRemoved: (i, o) => surroundSub.removeItem(o)
            }
        }
        // pro-polish §4.6 (U034b): library grid cells
        P.MenuItem { enabled: bar.idle; text: qsTr("Show Badges"); checkable: true; checked: App.settings.libraryBadges !== false; onTriggered: App.setSetting("libraryBadges", App.settings.libraryBadges === false) }
        P.MenuItem { enabled: bar.idle; text: qsTr("Tint Cells with Color Labels"); checkable: true; checked: App.settings.libraryLabelTint === true; onTriggered: App.setSetting("libraryLabelTint", App.settings.libraryLabelTint !== true) }
        P.MenuSeparator {}
        P.MenuItem { enabled: bar.idle; text: qsTr("Left Rail"); shortcut: "Ctrl+Alt+1"; onTriggered: cmd.toggleLeft() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Right Rail"); shortcut: "Ctrl+Alt+2"; onTriggered: cmd.toggleRight() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Filmstrip"); shortcut: "Ctrl+Alt+3"; onTriggered: cmd.toggleFilmstrip() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Ratings and Labels in Filmstrip"); checkable: true; checked: App.settings.filmstripRatings !== false; onTriggered: App.setSetting("filmstripRatings", App.settings.filmstripRatings === false) }
        P.MenuItem { enabled: bar.idle; text: qsTr("All Panels"); shortcut: "Ctrl+Alt+0"; onTriggered: cmd.toggleAll() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Full Screen"); shortcut: "Meta+Ctrl+F"; onTriggered: cmd.toggleFullScreen() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Reset Layout"); onTriggered: cmd.resetLayout() }
    }
    P.Menu {
        title: qsTr("Print")
        P.MenuItem { enabled: bar.idle; text: qsTr("Previous Print") + "   ←"; onTriggered: App.stepItem(-1) }
        P.MenuItem { enabled: bar.idle; text: qsTr("Next Print") + "   →"; onTriggered: App.stepItem(1) }
        P.MenuItem { enabled: bar.idle; text: qsTr("Previous Scan") + "   ⇧←"; onTriggered: App.stepScan(-1) }
        P.MenuItem { enabled: bar.idle; text: qsTr("Next Scan") + "   ⇧→"; onTriggered: App.stepScan(1) }
        P.MenuSeparator {}
        P.MenuItem { enabled: bar.idle && win.currentShown; text: qsTr("Mark Reviewed and Go to Next"); shortcut: "Ctrl+Return"; onTriggered: App.reviewAndNext() }
        P.MenuItem { enabled: bar.idle && win.chosenPrints.length > 0; text: qsTr("Exclude / Include") + "   X"; onTriggered: App.toggleExcludedSelection() }
        P.MenuSeparator {}
        // UX-03: the same as the tool buttons and the Shift tap
        P.MenuItem { enabled: bar.idle && win.currentShown; text: qsTr("Edit Outer") + "   O"; onTriggered: canvas.tool = "outer" }
        P.MenuItem { enabled: bar.idle && win.currentShown; text: qsTr("Edit Inner") + "   I"; onTriggered: canvas.tool = "inner" }
        P.MenuItem { enabled: bar.idle && win.currentShown; text: qsTr("Switch Outer ↔ Inner") + "   " + qsTr("tap ⇧"); onTriggered: win.switchBoundary(false) }
        P.MenuSeparator {}
        // UX-04: the whole scan (every print) vs one print's export orientation — named apart
        P.MenuItem { text: qsTr("Rotate Whole Scan 90° Counterclockwise"); enabled: bar.idle && (win.currentShown && App.currentScanId.length > 0); onTriggered: App.rotateScan(App.currentScanId, -1) }
        P.MenuItem { text: qsTr("Rotate Whole Scan 90° Clockwise"); enabled: bar.idle && (win.currentShown && App.currentScanId.length > 0); onTriggered: App.rotateScan(App.currentScanId, 1) }
        P.MenuItem { enabled: bar.idle && win.currentShown; text: qsTr("Turn This Print Upright Left"); shortcut: "Ctrl+["; onTriggered: App.rotateUpright(App.currentItemId, -1) }
        P.MenuItem { enabled: bar.idle && win.currentShown; text: qsTr("Turn This Print Upright Right"); shortcut: "Ctrl+]"; onTriggered: App.rotateUpright(App.currentItemId, 1) }
        P.MenuItem { enabled: bar.idle && win.currentShown; text: qsTr("Snap Outer to Edges"); onTriggered: App.snapOuter(App.currentItemId) }
        P.MenuItem { enabled: bar.idle && win.currentShown; text: qsTr("Reset to Detected"); onTriggered: App.resetToDetected(App.currentItemId) }
        P.MenuSeparator {}
        P.MenuItem { text: qsTr("Detect Again"); enabled: bar.idle && (win.chosenScans.length > 0); onTriggered: cmd.detectChosen("") }
        P.MenuItem { text: qsTr("Correct Perspective"); enabled: bar.idle && (win.chosenScans.length > 0); onTriggered: cmd.correctChosen() }
        P.MenuItem { enabled: bar.idle; text: qsTr("Show Scan in Finder"); shortcut: "Ctrl+Alt+R"; onTriggered: App.revealInFileManager(App.currentScan.path) }
    }
    P.Menu {
        title: qsTr("Help")
        P.MenuItem { enabled: bar.idle; text: qsTr("FrameKeeper Help"); shortcut: "Ctrl+?"; onTriggered: Qt.openUrlExternally("https://github.com/fengk623/polaroid-autocrop#readme") }
        P.MenuItem { enabled: bar.idle; text: qsTr("Problem Report…"); onTriggered: win.showProblemReport() }
    }
}
