// Main window: left rail · centre column (top bar, canvas, filmstrip) · right rail (ui-reference §4.1).
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtCore
import FrameKeeper
import FrameKeeper.Core

ApplicationWindow {
    id: win
    visible: true
    width: Math.min(1440, Screen.desktopAvailableWidth * 0.9)
    height: Math.min(900, Screen.desktopAvailableHeight * 0.9)
    minimumWidth: Theme.minWindowW
    minimumHeight: Theme.minWindowH
    title: (App.dirty ? "• " : "") + App.projectName + " — FrameKeeper"
    color: Theme.surfacePanel
    font.pixelSize: Theme.fontBody

    readonly property bool isMac: App.platform === "macos"
    // M4: a read-only field (a scrub field before its double-click) has the focus but takes no typing
    readonly property bool typing: activeFocusItem !== null && activeFocusItem.hasOwnProperty("cursorPosition")
                                   && !activeFocusItem.readOnly
    // UX-05/06 (U019): "library" (home page) or "edit" (the canvas); remembered between sessions
    readonly property string workspace: App.settings.workspace === "library" ? "library" : "edit"
    // single-key editing shortcuts only act where their canvas is shown
    // (#184: and not behind an open dialog, whose question they would answer with another change)
    readonly property bool editKeys: !typing && !modalOpen && workspace === "edit"
    // U020: inside a library the Library workspace shows its prints; "All Libraries" goes back to the home page
    property bool homeShown: false
    readonly property bool showHome: !App.isLibrary || homeShown
    readonly property bool libraryKeys: !typing && !modalOpen && workspace === "library" && !showHome
    // M1: the canvas takes the keys when Edit Photos is shown (the hidden library grid kept them: arrows changed
    // the print, Space did not pan); the library view takes them back when it is shown (LibraryView)
    onWorkspaceChanged: if (workspace === "edit") Qt.callLater(() => canvasArea.canvas.forceActiveFocus())
    // the prints that "Export…" and the menus' "selected" take, read again with whatever changes them
    readonly property var chosenPrints: (App.selectedItemIds, App.currentScanId, App.libraryView, App.counts, App.settings.workspace,
                                         App.chosenPrintIds())
    // the scans Detect Again and Correct Perspective take; none while the library's filter hides them (#192)
    readonly property var chosenScans: (App.selectedItemIds, App.currentScanId, App.libraryView, App.counts, App.settings.workspace, showHome,
                                        cmd.chosenScans())
    // the current scan and print can be seen (#192: not while the library's filter hides them)
    readonly property bool currentShown: (App.currentItemId, App.currentScanId, App.libraryView, App.counts, App.settings.workspace,
                                          App.currentShown())
    // M14: a modal dialog is open (the native macOS menu's key equivalents are not blocked by Qt's popups)
    readonly property bool modalOpen: modalDialogs.some((d) => d.visible)

    // M6: context menus, tooltips and scroll bars of the Basic style draw from the palette: the app's theme
    palette {
        window: Theme.surfacePanel
        windowText: Theme.textPrimary
        base: Theme.controlFill
        alternateBase: Theme.surfaceWell
        text: Theme.textPrimary
        button: Theme.controlFill
        buttonText: Theme.textPrimary
        brightText: Theme.textPrimary
        highlight: Theme.selectionFill
        highlightedText: Theme.textPrimary
        toolTipBase: Theme.surfacePanel
        toolTipText: Theme.textPrimary
        placeholderText: Theme.textTertiary
        light: Theme.selectionFill
        midlight: Theme.selectionFill
        mid: Theme.textTertiary
        dark: Theme.textSecondary
        link: Theme.accent
    }

    Binding {
        target: Theme
        property: "dark"
        value: App.settings.theme === "light" ? false
             : App.settings.theme === "dark" ? true
             : Qt.styleHints.colorScheme !== Qt.ColorScheme.Light
    }

    // ---------------------------------------------------------------- commands
    QtObject {
        id: cmd
        readonly property string mod: win.isMac ? "⌘" : "Ctrl+"
        // L1: as the menus write them (the Mac order is ⌥⌘ / ⇧⌘; Windows and Linux spell the words)
        readonly property string altMod: win.isMac ? "⌥⌘" : "Ctrl+Alt+"
        readonly property string shiftMod: win.isMac ? "⇧⌘" : "Ctrl+Shift+"
        function importScans() { scanDialog.open() }
        function importFolder() { folderDialog.purpose = "import"; folderDialog.open() }
        // FK-001: every way of replacing the open project goes through win.replaceProject (save / don't save / cancel)
        function openProject() { projectOpenDialog.open() }
        // UX-05 (U018): libraries — created, opened and imported through the same replace guard
        function newLibrary() { libraryDialog.openNew() }
        function openLibrary() { libraryOpenDialog.open() }
        function importProjectAsLibrary() { libraryImportDialog.open() }
        // U019: double-click on the home page; the open library is entered without asking
        function enterLibrary(folder) {
            if (App.isLibrary && App.libraryFolder === folder) win.homeShown = false
            else win.replaceProject("enterLibrary", folder)
        }
        function renameLibrary(folder, name) {
            renameDialog.folder = folder; renameDialog.text = name; renameDialog.open()
        }
        function recoverWork() {
            const snaps = App.recoverySnapshots()
            if (snaps.length) recoveryDialog.show(snaps)
            else App.notify(qsTr("No unsaved work to recover."))
        }
        function save() { if (App.projectPath.length === 0) projectSaveDialog.ask(); else App.saveProject() }
        function saveAs() { projectSaveDialog.ask() }
        function newProject() { win.replaceProject("new", "") }
        function newProjectToEdit() { win.replaceProject("newEdit", "") }
        function relocate() { folderDialog.purpose = "relocate"; folderDialog.open() }
        function chooseExportFolder() { folderDialog.purpose = "export"; folderDialog.open() }
        // without ids: the selected prints, in the library those it shows (an empty list would mean every print)
        function exportChosen(open) { const ids = App.chosenPrintIds(); if (ids.length > 0) open(ids) }
        function exportImageAreas(ids) {
            if (ids === undefined) exportChosen((l) => exportDialog.openFor(l, false))
            else exportDialog.openFor(ids, false)
        }
        function exportFullPrints(ids) {
            if (ids === undefined) exportChosen((l) => exportDialog.openFor(l, true))
            else exportDialog.openFor(ids, true)
        }
        // target-first relink: with a print id only that print is considered (UX-07)
        function relink(target) { relinkFileDialog.target = target || ""; relinkFileDialog.open() }
        function exportFinal(ids) {
            if (ids === undefined) exportChosen((l) => finalDialog.openFor(l))
            else finalDialog.openFor(ids)
        }
        // F17 H1: the question is about the scan being detected (its prints), never the current one
        function detectAgain(scanId, tmpl) {
            const info = App.scanDataInfo(scanId)
            if (info.prints > 0) redetectConfirm.ask({ scan: scanId, tmpl: tmpl || "", all: false, info: info })
            else App.detectScan(scanId, tmpl || "", false)
        }
        // #185: the menu and the rail take the same scans as the photo source: all the selected ones
        function chosenScans() {
            return win.workspace === "library" && !win.showHome ? App.libraryScanIds(win.rateScope) : App.selectedScanIds()
        }
        function detectChosen(tmpl) {
            const ids = chosenScans()
            if (ids.length < 1) return
            if (ids.length < 2) { detectAgain(ids[0], tmpl); return }
            const info = App.scansDataInfo(ids)
            if (info.prints > 0) redetectConfirm.ask({ scan: "", scans: ids, tmpl: tmpl || "", all: false, info: info })
            else App.detectScans(ids, tmpl || "", false)
        }
        // one click: no question first (prints found again keep everything; ones that are not are asked about)
        function correctPerspective(scanId) { App.correctPerspective(scanId) }
        function correctChosen() {
            const ids = chosenScans()
            if (ids.length) App.correctPerspectives(ids)
        }
        function detectAll(tmpl) { redetectConfirm.ask({ scan: "", tmpl: tmpl || "", all: true, info: App.scanDataInfo("") }) }
        // F17 H4: removing a scan asks first and says what goes with it (refused read-only)
        function removeScan(scanId) {
            if (App.readOnly) { App.removeScan(scanId); return }
            removeScanConfirm.ask(scanId, App.scanDataInfo(scanId))
        }
        function saveTemplate() { nameDialog.title = qsTr("Save template"); nameDialog.label = qsTr("Template name"); nameDialog.text = ""; nameDialog.open() }
        function cancelJob(id) { App.cancelJob(id) }
        function toggleLeft() { App.setSetting("showLeftRail", !App.settings.showLeftRail) }
        function toggleRight() { App.setSetting("showRightRail", !App.settings.showRightRail) }
        function toggleFilmstrip() { App.setSetting("showFilmstrip", !App.settings.showFilmstrip) }
        // U036: Tab — both side rails (shown if both were hidden, else hidden)
        function toggleRails() {
            const on = !(App.settings.showLeftRail || App.settings.showRightRail)
            App.setSetting("showLeftRail", on); App.setSetting("showRightRail", on)
        }
        // U036: Tab in the Library workspace (it has no filmstrip): its two rails, for this session
        function toggleLibraryRails() { win.libraryRailsHidden = !win.libraryRailsHidden }
        function toggleAll() {
            const on = !(App.settings.showLeftRail || App.settings.showRightRail || App.settings.showFilmstrip)
            App.setSetting("showLeftRail", on); App.setSetting("showRightRail", on); App.setSetting("showFilmstrip", on)
        }
        // W-9 (#79): leaving full screen goes back to how the window was (maximised stays maximised)
        property int visibilityBeforeFullScreen: Window.Windowed
        function toggleFullScreen() {
            if (win.visibility === Window.FullScreen) {
                win.visibility = visibilityBeforeFullScreen === Window.Maximized ? Window.Maximized : Window.Windowed
            } else {
                visibilityBeforeFullScreen = win.visibility
                win.visibility = Window.FullScreen
            }
        }
        // UX-10: default widths and every panel shown
        function resetLayout() {
            App.setSetting("leftRailWidth", Theme.leftRailDefault); App.setSetting("rightRailWidth", Theme.rightRailDefault)
            App.setSetting("showLeftRail", true); App.setSetting("showRightRail", true); App.setSetting("showFilmstrip", true)
            App.setSetting("filmstripHeight", Theme.filmstrip) // U035b: the filmstrip's default height
        }
        function filmTypeName(id) {
            return ({ "polaroid_600": qsTr("Polaroid 600 / i-Type / SX-70"), "polaroid_round": qsTr("Polaroid round frame"),
                      "instax_mini": qsTr("Instax Mini"), "instax_square": qsTr("Instax Square"), "instax_wide": qsTr("Instax Wide") })[id] || qsTr("Unknown size")
        }
        // "No prints found … scan on a contrasting background" is the wrong advice for prints that were only
        // photographed at an angle: that warning says what to do
        function warningsShown(all) {
            const angled = all.some(w => w.indexOf("prints_at_an_angle") === 0)
            return all.filter(w => !(angled && w === "no_prints_found"))
        }
        function warningText(w) {
            if (w.indexOf("count_mismatch") === 0) {
                const m = /found (\d+), expected (\d+)/.exec(w)
                return m ? qsTr("Found %1 prints, %2 expected.").arg(m[1]).arg(m[2])
                         : qsTr("Print count differs from the expected number.")
            }
            if (w.indexOf("possible_missed") === 0)
                return qsTr("%1 more objects might be prints that weren’t detected. To catch them, use a template or scan on a contrasting background.").arg(w.split(": ")[1] || "")
            if (w.indexOf("prints_at_an_angle") === 0) // U135 (#115); the button is right below the warnings
                return qsTr("At least %n print(s) photographed at an angle. “Correct perspective” finds and straightens such prints.", "", parseInt(w.split(": ")[1]) || 0)
            if (w === "no_prints_found")
                return qsTr("No prints found. If the scan has prints, their frames may match the background: use a template or scan on a contrasting background.")
            if (w.indexOf("dpi_rescaled") === 0) {
                // M-12: the core's detail ("tagged 1200, measured 1237") is English: only its numbers are shown
                const m = /tagged (\d+), measured (\d+)/.exec(w)
                return m ? qsTr("Scanner output was scaled; resolution measured from the prints (file says %1 dpi, measured %2 dpi).").arg(m[1]).arg(m[2])
                         : qsTr("Scanner output was scaled; resolution measured from the prints.")
            }
            if (w.indexOf("dpi_untrusted") === 0) {
                // #95: a 72/96 dpi tag (phones, WeChat, exports) is not a scan's resolution
                const m = /tagged (\d+), measured (\d+)/.exec(w)
                return m ? qsTr("The file says %1 dpi, which can’t be a scan’s resolution; measured from the prints: %2 dpi.").arg(m[1]).arg(m[2])
                         : qsTr("The file’s resolution can’t be right; it was measured from the prints.")
            }
            if (w.indexOf("dpi_measured") === 0) {
                const m = /dpi_measured: (\d+)/.exec(w)
                return m ? qsTr("The file has no resolution; measured from the prints: %1 dpi.").arg(m[1])
                         : qsTr("The file has no resolution; it was measured from the prints.")
            }
            if (w === "dpi_unknown") return qsTr("The scan has no resolution; sizes are estimated.")
            if (w === "too_many_candidates") return qsTr("More than 12 objects were found; only the 12 largest are kept as prints.")
            return w
        }
        function statusText(c) {
            const s = []
            s.push(c.confidence === "high" ? qsTr("high confidence") : c.confidence === "medium" ? qsTr("check recommended") : qsTr("review required"))
            // W-12 wording (#70): a person's review, or an automatic acceptance of a high-confidence print
            if (c.reviewed) s.push(qsTr("reviewed"))
            else if (c.detection === "manual") s.push(qsTr("edited · not reviewed")) // W-12c: not the automatic result
            else if (c.confidence === "high") s.push(qsTr("accepted automatically"))
            if (c.excluded) s.push(qsTr("excluded"))
            if (c.exported) s.push(qsTr("exported"))
            if (c.relinked) s.push(qsTr("relinked"))
            if (c.finalExported) s.push(qsTr("final exported"))
            return s.join(" · ")
        }
    }
    // ---------------------------------------------------------------- single-key shortcuts (typing guard)
    Shortcut { sequence: "V"; enabled: win.editKeys; onActivated: canvasArea.canvas.tool = "select" }
    Shortcut { sequence: "H"; enabled: win.editKeys; onActivated: canvasArea.canvas.tool = "hand" }
    Shortcut { sequence: "O"; enabled: win.editKeys; onActivated: canvasArea.canvas.tool = "outer" }
    Shortcut { sequence: "I"; enabled: win.editKeys; onActivated: canvasArea.canvas.tool = "inner" }
    Shortcut { sequence: "1"; enabled: win.editKeys; onActivated: canvasArea.canvas.mode = "scan" }
    Shortcut { sequence: "2"; enabled: win.editKeys; onActivated: canvasArea.canvas.mode = "print" }
    Shortcut { sequence: "3"; enabled: win.editKeys; onActivated: canvasArea.canvas.mode = "image" }
    Shortcut { sequence: "4"; enabled: win.editKeys; onActivated: canvasArea.canvas.mode = "composite" }
    Shortcut { sequence: "Z"; enabled: win.editKeys; onActivated: canvasArea.canvas.toggleFit() }
    Shortcut { sequence: "X"; enabled: win.editKeys; onActivated: App.toggleExcludedSelection() }
    // A-Q-L9: as the top-bar button, only with a relinked graded file
    Shortcut { sequence: "Y"; enabled: win.editKeys && canvasArea.canvas.mode === "composite" && App.currentItem.relinked === true; onActivated: canvasArea.canvas.compare = !canvasArea.canvas.compare }
    Shortcut { sequence: "\\"; enabled: win.editKeys && canvasArea.canvas.mode === "composite"; onActivated: canvasArea.canvas.showOriginal = !canvasArea.canvas.showOriginal }
    Shortcut { sequence: "Left"; enabled: win.editKeys && !canvasArea.canvas.handleActive; onActivated: App.stepItem(-1) }
    Shortcut { sequence: "Right"; enabled: win.editKeys && !canvasArea.canvas.handleActive; onActivated: App.stepItem(1) }
    // W-4 (#74): Home / End go to the first / last print (the filmstrip follows)
    Shortcut { sequence: "Home"; enabled: win.editKeys; onActivated: { App.stepItem(-1000000); filmstrip.revealCurrent() } }
    Shortcut { sequence: "End"; enabled: win.editKeys; onActivated: { App.stepItem(1000000); filmstrip.revealCurrent() } }
    // a selected handle owns the arrows (Shift = 10 px nudge), also with Shift (UX-03)
    Shortcut { sequence: "Shift+Left"; enabled: win.editKeys && !canvasArea.canvas.handleActive; onActivated: App.stepScan(-1) }
    Shortcut { sequence: "Shift+Right"; enabled: win.editKeys && !canvasArea.canvas.handleActive; onActivated: App.stepScan(1) }
    // U036: not with a dialog open — Esc is its Cancel (window shortcuts are not blocked by Qt's modal popups)
    Shortcut { sequence: "Escape"; enabled: win.editKeys && !(activeFocusItem && activeFocusItem.takesEscape === true); onActivated: canvasArea.canvas.tool = "select" }
    // F17 A22 (U036, spec §4.17): Tab hides / shows both side rails, Shift+Tab the rails and the filmstrip — only
    // while the canvas, the library grid or single view, or the filmstrip has the keyboard focus; anywhere else
    // (rails, dialogs, fields) Tab keeps moving the focus (accessibility)
    // M-2 (Mac acceptance): a native panel's `selectedFiles` (and a drop's `urls`) reach C++ as a list whose
    // elements may not convert to text there (on macOS the paths came out empty: relink rows with no file). Plain
    // strings are passed instead, the same as a single `selectedFile` (which worked).
    // M-4 (Mac acceptance): file and folder panels opened at the disk root; they now start in the folder last
    // used in a panel, or in Pictures
    readonly property url dialogFolder: App.settings.lastDialogFolder
                                        ? App.settings.lastDialogFolder
                                        : StandardPaths.standardLocations(StandardPaths.PicturesLocation)[0]
    function rememberFolder(u, isFolder) {
        const s = String(u)
        if (!s.length) return
        App.setSetting("lastDialogFolder", isFolder ? s : s.substring(0, s.lastIndexOf("/")))
    }
    function urlStrings(list) {
        const out = []
        if (!list) return out
        for (let i = 0; i < list.length; ++i) out.push(String(list[i]))
        return out
    }
    // W-M2: File ▸ Import Scans' list, also run by the self-test "fileurls" with a real list<url>
    function importChosenScans(list) { App.importScans(win.urlStrings(list)) }
    function panelKeysFocus(item) {
        for (let p = item; p; p = p.parent)
            if (p === canvasArea.canvas || p === filmstrip || p.objectName === "libraryGrid" || p.objectName === "librarySingle" || p.objectName === "libraryFilmstrip")
                return true
        return false
    }
    readonly property bool panelKeys: !typing && !modalOpen && panelKeysFocus(activeFocusItem)
    Shortcut { sequence: "Tab"; enabled: win.panelKeys; onActivated: win.workspace === "library" ? cmd.toggleLibraryRails() : cmd.toggleRails() }
    Shortcut { sequence: "Shift+Tab"; enabled: win.panelKeys; onActivated: win.workspace === "library" ? cmd.toggleLibraryRails() : cmd.toggleAll() }
    // UX-05/06 (U019): G = Library, D = Edit Photos (as in Lightroom)
    Shortcut { sequence: "G"; enabled: !win.typing && !win.modalOpen; onActivated: { App.setSetting("workspace", "library"); if (App.isLibrary) App.setLibraryView("mode", "grid") } }
    Shortcut { sequence: "D"; enabled: !win.typing && !win.modalOpen; onActivated: App.setSetting("workspace", "edit") }
    // U020: in the library — E one at a time, 0–5 stars, 6–9 colour labels, P / X / U pick, reject, unflag.
    // F17 U033 (A11–A13): in the grid a key applies to every selected print, in the single view only to the print
    // shown; Shift + the same key applies and moves to the next one — also in Edit Photos, to the current print
    // (there the plain digits stay the canvas views and X excludes). A HUD on the image confirms each key.
    Shortcut { sequence: "E"; enabled: !win.typing && !win.modalOpen && App.isLibrary; onActivated: { App.setSetting("workspace", "library"); win.homeShown = false; App.setLibraryView("mode", "single") } }
    readonly property string rateScope: workspace === "edit" ? "edit" : (App.libraryView.mode === "single" ? "current" : "selection")
    readonly property bool rateShiftKeys: libraryKeys || (editKeys && App.currentItemId.length > 0)
    function rateKey(values, advance) {
        const scope = rateScope
        const n = App.libraryApplyKey(values, scope, advance)
        if (n <= 0) return
        if (scope === "edit") editHud.show(values, n, false)
        else libraryHud.show(values, n, App.libraryView.show === "scans")
    }
    Shortcut { sequence: "0"; enabled: win.libraryKeys; onActivated: win.rateKey({ rating: 0 }, false) }
    Shortcut { sequence: "1"; enabled: win.libraryKeys; onActivated: win.rateKey({ rating: 1 }, false) }
    Shortcut { sequence: "2"; enabled: win.libraryKeys; onActivated: win.rateKey({ rating: 2 }, false) }
    Shortcut { sequence: "3"; enabled: win.libraryKeys; onActivated: win.rateKey({ rating: 3 }, false) }
    Shortcut { sequence: "4"; enabled: win.libraryKeys; onActivated: win.rateKey({ rating: 4 }, false) }
    Shortcut { sequence: "5"; enabled: win.libraryKeys; onActivated: win.rateKey({ rating: 5 }, false) }
    Shortcut { sequence: "6"; enabled: win.libraryKeys; onActivated: win.rateKey({ colorLabel: "red" }, false) }
    Shortcut { sequence: "7"; enabled: win.libraryKeys; onActivated: win.rateKey({ colorLabel: "yellow" }, false) }
    Shortcut { sequence: "8"; enabled: win.libraryKeys; onActivated: win.rateKey({ colorLabel: "green" }, false) }
    Shortcut { sequence: "9"; enabled: win.libraryKeys; onActivated: win.rateKey({ colorLabel: "blue" }, false) }
    Shortcut { sequence: "P"; enabled: win.libraryKeys; onActivated: win.rateKey({ pick: "picked" }, false) }
    Shortcut { sequence: "X"; enabled: win.libraryKeys; onActivated: win.rateKey({ pick: "rejected" }, false) }
    Shortcut { sequence: "U"; enabled: win.libraryKeys; onActivated: win.rateKey({ pick: "none" }, false) }
    Shortcut { sequence: "Shift+0"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ rating: 0 }, true) }
    Shortcut { sequence: "Shift+1"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ rating: 1 }, true) }
    Shortcut { sequence: "Shift+2"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ rating: 2 }, true) }
    Shortcut { sequence: "Shift+3"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ rating: 3 }, true) }
    Shortcut { sequence: "Shift+4"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ rating: 4 }, true) }
    Shortcut { sequence: "Shift+5"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ rating: 5 }, true) }
    Shortcut { sequence: "Shift+6"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ colorLabel: "red" }, true) }
    Shortcut { sequence: "Shift+7"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ colorLabel: "yellow" }, true) }
    Shortcut { sequence: "Shift+8"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ colorLabel: "green" }, true) }
    Shortcut { sequence: "Shift+9"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ colorLabel: "blue" }, true) }
    Shortcut { sequence: "Shift+P"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ pick: "picked" }, true) }
    Shortcut { sequence: "Shift+X"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ pick: "rejected" }, true) }
    Shortcut { sequence: "Shift+U"; enabled: win.rateShiftKeys; onActivated: win.rateKey({ pick: "none" }, true) }
    // UX-03: a lone tap of Shift switches the edited boundary (Outer ↔ Inner). Holding Shift only constrains a
    // drag; Shift+click, Shift+arrows, Shift+wheel and Shift shortcuts never switch (ShiftTap). Not while typing,
    // not with a dialog or menu open, never mid-drag (the canvas refuses).
    ShiftTap {
        id: shiftTap
        objectName: "shiftTap"
        window: win
        enabled: App.settings.shiftSwitchesBoundary === true && win.workspace === "edit"
        onTapped: win.switchBoundary(true)
    }
    function inPopup(item) {
        for (let p = item; p; p = p.parent)
            if (p === Overlay.overlay) return true
        return false
    }
    function dialogOpen() {
        for (const d of modalDialogs)
            if (d.visible) return true
        return false
    }
    function switchBoundary(fromShift) {
        if (fromShift && (typing || inPopup(activeFocusItem) || dialogOpen())) return false
        return canvasArea.canvas.switchBoundary()
    }
    // modifier shortcuts are owned by the menu bar (native on macOS); these cover non-macOS
    Shortcut { sequences: [StandardKey.ZoomIn, "Ctrl+="]; enabled: !win.isMac && !win.modalOpen; onActivated: canvasArea.canvas.zoomStep(1) }
    Shortcut { sequence: StandardKey.ZoomOut; enabled: !win.isMac && !win.modalOpen; onActivated: canvasArea.canvas.zoomStep(-1) }
    Shortcut { sequence: "Ctrl+Y"; enabled: !win.isMac && !win.modalOpen && App.canRedo; onActivated: App.redo() }

    // ---------------------------------------------------------------- menus
    Loader {
        objectName: "macMenuLoader"
        active: win.isMac
        source: "MacMenuBar.qml"
        onLoaded: { item.cmd = cmd; item.canvas = canvasArea.canvas; item.win = win }
    }
    menuBar: Loader {
        objectName: "menuBarLoader"
        active: !win.isMac
        source: "AppMenuBar.qml"
        onLoaded: { item.cmd = cmd; item.canvas = canvasArea.canvas; item.win = win }
    }

    // ---------------------------------------------------------------- layout
    // UX-06: the centre column keeps Theme.centreMin; when the window is too narrow for the rails' widths, both
    // rails narrow (towards their minimums, in proportion to what they can give) without changing the stored widths
    readonly property var railWidths: fitRails(
        App.settings.showLeftRail ? (leftGrip.dragWidth >= 0 ? leftGrip.dragWidth : App.settings.leftRailWidth) : 0,
        App.settings.showRightRail ? (rightGrip.dragWidth >= 0 ? rightGrip.dragWidth : App.settings.rightRailWidth) : 0,
        2 * Theme.edgeStrip)
    // M10: the Library workspace keeps the centre's minimum the same way (its rails: libraries, information)
    readonly property var libraryRailWidths: fitRails(libraryRailsHidden && !showHome ? 0 : App.settings.leftRailWidth,
                                                      showHome || libraryRailsHidden ? 0 : App.settings.rightRailWidth, 0)
    property bool libraryRailsHidden: false // U036: Tab in the library grid or single view
    /// The widths of the left and right rails (0 = not shown) that leave the centre Theme.centreMin; `fixed` is
    /// what else the row holds besides the rails' 1 px lines.
    function fitRails(L, R, fixed) {
        const room = width - fixed - (L > 0 ? 1 : 0) - (R > 0 ? 1 : 0) - Theme.centreMin
        const excess = L + R - room
        if (excess <= 0) return [L, R]
        const gl = L > 0 ? L - Theme.leftRailMin : 0, gr = R > 0 ? R - Theme.rightRailMin : 0
        if (gl + gr <= 0) return [L, R]
        const k = Math.min(1, excess / (gl + gr))
        return [Math.round(L - gl * k), Math.round(R - gr * k)]
    }
    // UX-10 (ui-reference §4.1): left rail · centre column (top bar, canvas) · right rail above a filmstrip that
    // spans the whole window; each panel folds with a strip on the window edge outside it (also View menu and
    // shortcuts). The canvas refits when its size changes at fit.
    // UX-05 (U019): the Library workspace — libraries on the left, the home page in the middle
    RowLayout {
        id: libraryWorkspace
        objectName: "libraryWorkspace"
        anchors.fill: parent
        spacing: 0
        visible: win.workspace === "library"
        LibraryRail {
            objectName: "libraryRail"
            visible: !win.libraryRailsHidden || win.showHome
            cmd: cmd
            home: win.showHome
            onHomeRequested: (h) => win.homeShown = h
            Layout.preferredWidth: win.libraryRailWidths[0]
            Layout.fillHeight: true
        }
        Rectangle { visible: !win.libraryRailsHidden || win.showHome; Layout.fillHeight: true; implicitWidth: 1; color: Theme.lineRegion }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            HomePage {
                id: homePage
                cmd: cmd
                anchors.fill: parent
                visible: win.showHome
            }
            LibraryView {
                id: libraryView
                cmd: cmd
                showWorkspaceSwitch: win.libraryRailsHidden
                anchors.fill: parent
                visible: !win.showHome && win.workspace === "library"
            }
            Hud { // U033 (A12): what a rating, label or pick key did, centred low over the grid or the picture
                id: libraryHud
                objectName: "libraryHud"
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Math.max(64, parent.height * 0.14)
            }
            Toasts {
                id: libraryToasts
                objectName: "libraryToasts"
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 16
                width: Math.min(parent.width - 40, 600)
            }
        }
        Rectangle { visible: !win.showHome && !win.libraryRailsHidden; Layout.fillHeight: true; implicitWidth: 1; color: Theme.lineRegion }
        LibraryInfo {
            visible: !win.showHome && !win.libraryRailsHidden
            Layout.preferredWidth: win.libraryRailWidths[1]
            Layout.fillHeight: true
        }
    }
    ColumnLayout {
        objectName: "editWorkspace"
        anchors.fill: parent
        spacing: 0
        visible: win.workspace === "edit"
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            EdgeStrip {
                objectName: "edgeLeft"
                edge: "left"
                open: leftRail.visible
                showText: qsTr("Show Left Rail"); hideText: qsTr("Hide Left Rail")
                shortcutText: win.isMac ? "⌥⌘1" : "Ctrl+Alt+1"
                Layout.fillHeight: true
                onToggled: cmd.toggleLeft()
            }
            LeftRail {
                id: leftRail
                objectName: "leftRail"
                visible: App.settings.showLeftRail
                cmd: cmd
                canvas: canvasArea.canvas
                Layout.preferredWidth: win.railWidths[0]
                // FK-009 (ja, Windows CI, dialogs open at 1100 px): the row must not squeeze the rail below the
                // width its contents are laid out for (254 px rail, 256 px contents); the canvas column gives way
                Layout.minimumWidth: win.railWidths[0]
                Layout.fillHeight: true
            }
            RailGrip { id: leftGrip; objectName: "leftRailGrip"; visible: leftRail.visible; target: "leftRailWidth"; current: win.railWidths[0]; minW: Theme.leftRailMin; maxW: Theme.leftRailMax; defW: Theme.leftRailDefault; sign: 1 }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0
                // F17 A4 (U031): with the left rail hidden the workspace switch moves to the top bar's leading edge
                TopBar { objectName: "topBar"; Layout.fillWidth: true; canvas: canvasArea.canvas; cmd: cmd; showWorkspaceSwitch: !leftRail.visible }
                CanvasArea {
                    id: canvasArea
                    cmd: cmd
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Hud { // U033 (A12): a Shift + rating, label or pick key, centred low over the canvas
                        id: editHud
                        objectName: "editHud"
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: Math.max(64, parent.height * 0.14)
                    }
                    Toasts {
                        id: toasts
                        objectName: "toasts"
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 16
                        width: Math.min(parent.width - 40, 600)
                    }
                }
            }
            RailGrip { id: rightGrip; objectName: "rightRailGrip"; visible: rightRail.visible; target: "rightRailWidth"; current: win.railWidths[1]; minW: Theme.rightRailMin; maxW: Theme.rightRailMax; defW: Theme.rightRailDefault; sign: -1 }
            RightRail {
                id: rightRail
                objectName: "rightRail"
                visible: App.settings.showRightRail
                cmd: cmd
                canvas: canvasArea.canvas
                Layout.preferredWidth: win.railWidths[1]
                Layout.fillHeight: true
            }
            EdgeStrip {
                objectName: "edgeRight"
                edge: "right"
                open: rightRail.visible
                reach: open ? 0 : Theme.edgeStripReach // the right rail's scroll bar is next to the strip
                showText: qsTr("Show Right Rail"); hideText: qsTr("Hide Right Rail")
                shortcutText: win.isMac ? "⌥⌘2" : "Ctrl+Alt+2"
                Layout.fillHeight: true
                onToggled: cmd.toggleRight()
            }
        }
        Filmstrip {
            id: filmstrip
            objectName: "filmstrip"
            visible: App.settings.showFilmstrip
            Layout.fillWidth: true
            cmd: cmd
            canvas: canvasArea.canvas
        }
        EdgeStrip {
            objectName: "edgeBottom"
            edge: "bottom"
            open: filmstrip.visible
            reach: open ? Theme.edgeStripReach : 0 // folded: the rails' scroll bars end right above it
            showText: qsTr("Show Filmstrip"); hideText: qsTr("Hide Filmstrip")
            shortcutText: win.isMac ? "⌥⌘3" : "Ctrl+Alt+3"
            Layout.fillWidth: true
            onToggled: cmd.toggleFilmstrip()
        }
    }

    // window-wide drop: projects open; graded files (our IDs, an export name, or not a TIFF) relink; other TIFFs
    // import as scans (classification in App.dropFiles)
    DropArea {
        anchors.fill: parent
        onDropped: (drop) => App.dropFiles(win.urlStrings(drop.urls))
    }

    // ---------------------------------------------------------------- dialogs
    FileDialog {
        currentFolder: win.dialogFolder
        id: scanDialog
        title: qsTr("Import scans")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("Scans (*.tif *.tiff *.jpg *.jpeg *.png *.webp *.heic *.heif *.dng *.arw *.srf *.sr2 *.rw2 *.raw *.cr2 *.cr3 *.crw *.nef *.nrw *.raf *.x3f *.rwl *.orf *.iiq)")]
        onAccepted: { win.rememberFolder(selectedFiles[0], false); win.importChosenScans(selectedFiles) }
    }
    FileDialog {
        currentFolder: win.dialogFolder
        id: relinkFileDialog
        property string target: ""
        title: target.length ? qsTr("Choose the graded file for this print") : qsTr("Choose graded files")
        fileMode: target.length ? FileDialog.OpenFile : FileDialog.OpenFiles
        nameFilters: [qsTr("Images (*.tif *.tiff *.png *.jpg *.jpeg)")]
        onAccepted: { win.rememberFolder(target.length ? selectedFile : selectedFiles[0], false); App.relinkFiles(target.length ? [String(selectedFile)] : win.urlStrings(selectedFiles), target) }
    }
    FileDialog {
        currentFolder: win.dialogFolder
        id: projectOpenDialog
        title: qsTr("Open project")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("FrameKeeper projects (*.fkproj)")]
        onAccepted: { win.rememberFolder(selectedFile, false); win.replaceProject("openUrl", selectedFile) }
    }
    FileDialog {
        currentFolder: win.dialogFolder
        id: projectSaveDialog
        function ask() {
            const file = App.suggestedProjectFile(win.dialogFolder)
            if (String(file).length > 0) selectedFile = file
            open()
        }
        title: App.isLibrary ? qsTr("Save Library as Project") : qsTr("Save project")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "fkproj"
        nameFilters: [qsTr("FrameKeeper projects (*.fkproj)")]
        onAccepted: {
            const ok = App.saveProjectAs(selectedFile)
            const p = win.saveThen
            win.saveThen = null
            if (ok && p) win.doReplace(p.action, p.url)
        }
        onRejected: win.saveThen = null // no path chosen: the project stays as it is, unsaved
    }
    FolderDialog {
        currentFolder: win.dialogFolder
        id: libraryOpenDialog
        title: qsTr("Open library (a folder ending in .fklibrary)")
        onAccepted: {
            win.rememberFolder(selectedFolder, true)
            if (App.isLibraryPath(selectedFolder)) win.replaceProject("openLibrary", selectedFolder)
            else App.notify(qsTr("This folder is not a FrameKeeper library."), "error")
        }
    }
    FileDialog {
        currentFolder: win.dialogFolder
        id: libraryImportDialog
        title: qsTr("Project to import into a new library")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("FrameKeeper projects (*.fkproj)")]
        onAccepted: {
            const path = App.localFile(selectedFile)
            const base = path.replace(/^.*[\\/]/, "").replace(/\.fkproj$/i, "")
            libraryDialog.openImport(selectedFile, base)
        }
    }
    LibraryDialog {
        id: libraryDialog
        onAccepted2: (mode, parentFolder, name, projectUrl) =>
            win.replaceProject(mode === "import" ? "importLibrary" : "newLibrary",
                               { parent: parentFolder, name: name, project: projectUrl })
    }
    FolderDialog {
        currentFolder: win.dialogFolder
        id: folderDialog
        property string purpose: "import"
        title: purpose === "export" ? qsTr("Export folder") : purpose === "relocate" ? qsTr("Folder with the moved scans") : qsTr("Import folder")
        onAccepted: {
            win.rememberFolder(selectedFolder, true)
            if (purpose === "export") App.setExportFolder(selectedFolder)
            else if (purpose === "relocate") App.relocateMissing(selectedFolder)
            else App.importFolder(selectedFolder)
        }
    }
    ExportDialog { id: exportDialog; objectName: "exportDialog"; onChooseFolder: cmd.chooseExportFolder() }
    RelinkDialog { id: relinkDialog; objectName: "relinkDialog" }
    FinalDialog { id: finalDialog; objectName: "finalDialog" }
    SettingsDialog { id: settingsDialog }
    AboutDialog { id: aboutDialog }
    ProblemReportDialog { id: problemReportDialog }
    NameDialog { id: nameDialog; objectName: "templateNameDialog"; onDone: (t) => App.saveTemplate(t) }
    NameDialog {
        id: renameDialog
        objectName: "renameLibraryDialog"
        property string folder: ""
        title: qsTr("Rename library")
        label: qsTr("Name (the folder keeps its name)")
        onDone: (t) => App.renameLibrary(folder, t)
    }
    FkDialog {
        id: redetectConfirm
        objectName: "redetectConfirm"
        property var pending: ({})
        function ask(p) { pending = p; replaceManualCheck.checked = false; open() }
        readonly property var info: pending.info || ({})
        readonly property string message: !pending.info ? ""
            : (pending.all
               ? qsTr("All %n scan(s) of the project are detected again.", "", info.scans || 0) + " "
                 + qsTr("Prints found again keep their ratings, labels, exports and relinks; their detected boundaries are replaced.")
               : pending.scans
               ? qsTr("The %n selected scan(s) are detected again.", "", info.scans || 0) + " "
                 + qsTr("Prints found again keep their ratings, labels, exports and relinks; their detected boundaries are replaced.")
               : qsTr("“%1” is detected again.").arg(info.name) + " "
                 + qsTr("Its %n print(s) keep their ratings, labels, exports and relinks when they are found again; their detected boundaries are replaced.", "", info.prints || 0))
              + " " + qsTr("If a print is not found again, you are asked before it is removed.")
        title: pending.all ? qsTr("Detect all scans again?") : qsTr("Detect again?")
        contentItem: ColumnLayout {
            spacing: 10
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: Theme.fontBody
                color: Theme.textPrimary
                text: Theme.sentences(redetectConfirm.message)
            }
            FkCheck {
                id: replaceManualCheck
                objectName: "replaceManualCheck"
                visible: (redetectConfirm.info.manual || 0) > 0
                text: qsTr("Also replace boundaries and upright turns made by hand (%n print(s))", "", redetectConfirm.info.manual || 0)
            }
            // U036: replaces detected boundaries — Cancel is the default; the primary names the verb
            FkButtonRow {
                Layout.fillWidth: true
                dialog: redetectConfirm
                destructive: true
                primaryName: "redetectAccept"
                primaryText: redetectConfirm.pending.all ? qsTr("Detect All") : qsTr("Detect Again")
                onAccepted: {
                    const p = redetectConfirm.pending
                    const replace = replaceManualCheck.visible && replaceManualCheck.checked
                    redetectConfirm.close()
                    if (p.all) App.detectAllScans(p.tmpl, replace)
                    else if (p.scans) App.detectScans(p.scans, p.tmpl, replace)
                    else App.detectScan(p.scan, p.tmpl, replace)
                }
            }
        }
    }
    // F17 H2: a re-detection that did not find some prints again: they go only when the user says so
    FkDialog {
        id: redetectReviewDialog
        objectName: "redetectReviewDialog"
        property string scanId: ""
        property string choice: ""
        // #193: as it was when the question opened; another scan's result may come while it is open, and the
        // answer is for the scan it names
        property var review: ({})
        readonly property string message: review.message || ""
        function refresh() {
            const r = App.redetectReview
            if (r.scanId && !visible) { review = r; scanId = r.scanId; choice = ""; open() }
            else if (!r.scanId && visible) close() // answered elsewhere (or the project was replaced)
        }
        function answer(c) { choice = c; close() }
        onClosed: {
            const id = scanId, c = choice || "cancel"
            scanId = ""; choice = ""
            if (id.length) App.resolveRedetection(id, c)
            Qt.callLater(refresh)
        }
        title: qsTr("Some prints were not found again")
        contentItem: ColumnLayout {
            spacing: 10
            Text {
                Layout.fillWidth: true; wrapMode: Text.WordWrap; font.pixelSize: Theme.fontBody; color: Theme.textPrimary
                text: redetectReviewDialog.message
            }
            FkButtonRow {
                Layout.fillWidth: true
                dialog: redetectReviewDialog
                destructive: true
                primaryName: "redetectRemove"
                primaryText: qsTr("Remove %n print(s)", "", redetectReviewDialog.review.removed || 0)
                alternateName: "redetectKeep"
                alternateText: qsTr("Keep Them")
                onAccepted: redetectReviewDialog.answer("remove")
                onAlternate: redetectReviewDialog.answer("keep")
                // Cancel / Esc: rejected → closed with no choice → "cancel"
            }
        }
    }
    FkDialog {
        id: removeScanConfirm
        objectName: "removeScanConfirm"
        property string scanId: ""
        property var info: ({})
        function ask(id, i) { scanId = id; info = i; open() }
        readonly property string message: !info.name ? ""
            : qsTr("“%1” and its %n print(s) leave the project; the scan file is not touched.", "", info.prints || 0).arg(info.name)
              + ((info.prints || 0) > 0 ? " " + qsTr("Removed with it: %1.").arg(info.lossText) : "")
              + " " + qsTr("You can undo this right after.")
        title: qsTr("Remove from project?")
        contentItem: ColumnLayout {
            spacing: 10
            Text {
                Layout.fillWidth: true; wrapMode: Text.WordWrap; font.pixelSize: Theme.fontBody; color: Theme.textPrimary
                text: Theme.sentences(removeScanConfirm.message)
            }
            FkButtonRow {
                Layout.fillWidth: true
                dialog: removeScanConfirm
                destructive: true
                primaryName: "removeScanAccept"
                primaryText: qsTr("Remove")
                onAccepted: { removeScanConfirm.close(); App.removeScan(removeScanConfirm.scanId) }
            }
        }
    }

    Connections {
        target: App
        function onNotification(text, kind) { (win.workspace === "library" ? libraryToasts : toasts).push(text, kind) }
        function onRedetectReviewChanged() { redetectReviewDialog.refresh() }
        function onScanRemoved(name) {
            (win.workspace === "library" ? libraryToasts : toasts).push(qsTr("Removed %1 from the project.").arg(name), "info",
                                                                     function() { App.undoRemoveScan() }, qsTr("Undo"))
        }
        function onRelinkResults(rows) { relinkDialog.show(rows) }
        function onOpenRequested(url) { win.replaceProject("openUrl", url) }
        function onBackupAvailable(path, backupName, backupTime) { backupDialog.show(path, backupName, backupTime) }
        function onLibraryLockStale(host, user, lastSeen) { staleLockDialog.show(host, user, lastSeen) }
        function onRelinkRowUpdated(row) { relinkDialog.updateRow(row) }
        function onExportFinished(folder, written, failed) {
            if (written + failed === 0) return // canceled before the first file: that was said
            // M8: in the workspace that is shown (the library has an Export button too)
            (win.workspace === "library" ? libraryToasts : toasts).push(failed > 0 ? qsTr("%1 written, %2 failed.").arg(written).arg(failed) : qsTr("%n file(s) written.", "", written),
                        failed > 0 ? "warning" : "info", function() { App.revealInFileManager(folder) },
                        qsTr("Show"))
        }
    }

    // ---------------------------------------------------------------- data protection (FK-001, FK-008)
    property var pendingReplace: null
    property var saveThen: null
    property bool quitConfirmed: false
    onClosing: (close) => {
        const info = App.replaceInfo()
        if (!quitConfirmed && (info.unsaved || info.jobs > 0)) {
            close.accepted = false
            replaceProject("quit", "")
        }
    }
    /// Asks before anything replaces the open project: new, open (menu, recent, drop), restore, recover, quit.
    function replaceProject(action, url) {
        const info = App.replaceInfo()
        if (!info.unsaved && info.jobs === 0) { doReplace(action, url); return }
        pendingReplace = { action: action, url: url || "", unsaved: info.unsaved, jobs: info.jobs }
        replaceConfirm.open()
    }
    /// Returns whether the replacement happened (audit L9: "Don't save" drops the snapshot only then).
    function doReplace(action, url) {
        if (action === "new") { App.newProject(); return true }
        // U021: a new or opened project file is edited in Edit Photos (the Library workspace shows libraries)
        if (action === "newEdit") { App.newProject(); App.setSetting("workspace", "edit"); return true }
        if (action === "openUrl") {
            if (!App.openProject(url)) return false
            if (App.isLibrary) win.homeShown = false
            else App.setSetting("workspace", "edit")
            return true
        }
        if (action === "restore") return App.restoreBackup(url)
        // U020: entering a library from the home page shows its prints in the Library workspace
        if (action === "openLibrary" || action === "enterLibrary") { if (!App.openLibrary(url)) return false; win.homeShown = false; return true }
        if (action === "newLibrary") { if (!App.newLibrary(url.parent, url.name)) return false; win.homeShown = false; return true }
        if (action === "importLibrary") { if (!App.importProjectAsLibrary(url.project, url.parent, url.name)) return false; win.homeShown = false; return true }
        if (action === "recover") return App.recoverSnapshot(url)
        if (action === "quit") { quitConfirmed = true; win.close(); return true }
        return false
    }
    /// "save", "dontsave" or "cancel".
    function finishReplace(choice) {
        const p = pendingReplace
        pendingReplace = null
        replaceConfirm.close()
        if (!p || choice === "cancel") return
        if (choice === "dontsave") {
            // audit L9: the unsaved work's snapshot goes only once the replacement succeeded; a failed open
            // keeps the project open, unsaved, with its snapshot
            const snapshot = App.currentRecoveryFile()
            if (doReplace(p.action, p.url)) App.discardSnapshot(snapshot)
            return
        }
        if (App.projectPath.length === 0) { saveThen = p; projectSaveDialog.ask(); return }
        if (App.saveProject()) doReplace(p.action, p.url)
        // a failed save keeps everything as it was; the error has been shown
    }
    FkDialog {
        id: replaceConfirm
        objectName: "replaceConfirm"
        title: win.pendingReplace && win.pendingReplace.unsaved ? qsTr("Unsaved changes") : qsTr("Tasks running")
        onRejected: win.pendingReplace = null
        contentItem: ColumnLayout {
            spacing: 10
            Text {
                Layout.fillWidth: true; wrapMode: Text.WordWrap; font.pixelSize: Theme.fontBody; color: Theme.textPrimary
                text: Theme.sentences(!win.pendingReplace ? ""
                      // M-7: a library is not a project (the Mac acceptance saw "保存工程" with a library open)
                      : (win.pendingReplace.unsaved ? (App.isLibrary
                                                       ? (win.pendingReplace.action === "quit" ? qsTr("Save the library before quitting?")
                                                                                              : qsTr("Save the library before closing it?"))
                                                       : (win.pendingReplace.action === "quit" ? qsTr("Save the project before quitting?")
                                                                                              : qsTr("Save the project before closing it?")))
                                                    : qsTr("Continue?"))
                        + (win.pendingReplace.jobs > 0 ? " " + qsTr("%n background task(s) will be canceled.", "", win.pendingReplace.jobs) : ""))
            }
            // unsaved: Save (default) · Don't Save · Cancel; only jobs running: Continue (default) · Cancel
            FkButtonRow {
                readonly property bool unsaved: win.pendingReplace !== null && win.pendingReplace.unsaved
                Layout.fillWidth: true
                dialog: replaceConfirm
                primaryName: unsaved ? "replaceSave" : "replaceContinue"
                primaryText: unsaved ? qsTr("Save") : qsTr("Continue")
                alternateName: "replaceDontSave"
                alternateText: unsaved ? qsTr("Don't Save") : ""
                onAccepted: win.finishReplace(unsaved ? "save" : "dontsave")
                onAlternate: win.finishReplace("dontsave")
                onCancelled: win.finishReplace("cancel")
            }
        }
    }
    FkDialog {
        id: backupDialog
        property string path: ""
        property string backupName: ""
        property string backupTime: ""
        property bool library: false
        function show(p, n, t) { path = p; backupName = n; backupTime = t; library = App.isLibraryPath(p); open() }
        title: library ? qsTr("The library's catalog is damaged") : qsTr("The project file is damaged")
        contentItem: ColumnLayout {
            spacing: 10
            Text {
                Layout.fillWidth: true; wrapMode: Text.WordWrap; font.pixelSize: Theme.fontBody; color: Theme.textPrimary
                text: (backupDialog.library
                       ? qsTr("A readable copy of the catalog is available (%1, %2). Restore it? The damaged catalog is kept in the library folder under a new name.")
                       : qsTr("A backup from the last save is available (%1, %2). Restore it? The damaged file is kept next to it under a new name."))
                      .arg(backupDialog.backupName).arg(backupDialog.backupTime)
            }
            FkButtonRow {
                Layout.fillWidth: true
                dialog: backupDialog
                primaryName: "restoreBackup"
                primaryText: qsTr("Restore Backup")
                onAccepted: { backupDialog.close(); win.replaceProject("restore", backupDialog.path) }
            }
        }
    }
    // UX-05 (RFC-0018 §5): a lock nobody has renewed for a while — taken over only when the user says so
    FkDialog {
        id: staleLockDialog
        objectName: "staleLockDialog"
        property string host: ""
        property string user: ""
        property string lastSeen: ""
        function show(h, u, t) { host = h; user = u; lastSeen = t; open() }
        title: qsTr("Library in use?")
        contentItem: ColumnLayout {
            spacing: 10
            Text {
                Layout.fillWidth: true; wrapMode: Text.WordWrap; font.pixelSize: Theme.fontBody; color: Theme.textPrimary
                text: qsTr("FrameKeeper on %1 (user %2) last used this library at %3 and probably quit unexpectedly. It’s open read-only here. Take it over to edit it? If FrameKeeper is still running on %1, its unsaved changes will be lost.")
                      .arg(staleLockDialog.host).arg(staleLockDialog.user).arg(staleLockDialog.lastSeen)
            }
            // taking over may lose the other instance's unsaved changes: Keep Read-Only is the default
            FkButtonRow {
                Layout.fillWidth: true
                dialog: staleLockDialog
                destructive: true
                cancelText: qsTr("Keep Read-Only")
                primaryName: "takeOverLibrary"
                primaryText: qsTr("Take Over")
                onAccepted: { staleLockDialog.close(); App.takeOverLibrary() }
            }
        }
    }
    FkDialog {
        id: recoveryDialog
        property var snaps: []
        function show(list) { snaps = list; open() }
        title: qsTr("Recover unsaved work")
        contentItem: ColumnLayout {
            spacing: 8
            Text {
                Layout.fillWidth: true; wrapMode: Text.WordWrap; font.pixelSize: Theme.fontBody; color: Theme.textPrimary
                text: qsTr("FrameKeeper was closed with unsaved changes. Recovered work opens unsaved; save it to keep it.")
            }
            Repeater {
                model: recoveryDialog.snaps
                RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 6
                    Text {
                        Layout.fillWidth: true; elide: Text.ElideMiddle; font.pixelSize: Theme.fontBody; color: Theme.textPrimary
                        text: qsTr("%1 · %2").arg(modelData.name).arg(modelData.savedAt)
                              + (modelData.projectPath ? " · " + modelData.projectPath : " · " + qsTr("never saved"))
                    }
                    // #117: the list is read before it is replaced: replacing it destroys this button mid-handler
                    FkButton { text: qsTr("Discard"); onClicked: { App.discardSnapshot(modelData.file); const left = App.recoverySnapshots(); if (!left.length) recoveryDialog.close(); recoveryDialog.snaps = left } }
                    FkButton { primary: true; text: qsTr("Recover"); onClicked: { recoveryDialog.close(); win.replaceProject("recover", modelData.file) } }
                }
            }
            FkButtonRow {
                Layout.fillWidth: true
                dialog: recoveryDialog
                showPrimary: false
                cancelText: qsTr("Later")
            }
        }
    }
    Component.onCompleted: {
        const snaps = App.recoverySnapshots()
        if (snaps.length) recoveryDialog.show(snaps)
        // problem reports: the last session crashed, froze or was forced to quit
        if (Diag.previousSessionAbnormal)
            toasts.push(qsTr("FrameKeeper did not close normally last time."), "warning",
                        function() { problemReportDialog.show() }, qsTr("View Report"))
    }
    function showSettings() { settingsDialog.open() }
    readonly property var commands: cmd // self-test: the same commands as the menus
    readonly property var modalDialogs: [relinkDialog, exportDialog, finalDialog, settingsDialog, aboutDialog, problemReportDialog,
                                         nameDialog, redetectConfirm, redetectReviewDialog, removeScanConfirm, replaceConfirm, backupDialog, recoveryDialog,
                                         libraryDialog, staleLockDialog, renameDialog, homePage.removeConfirm]
    // M-12 (self-test): a detection warning as the left rail shows it
    function warningTextOf(w) { return cmd.warningText(w) }
    function warningsShownOf(all) { return cmd.warningsShown(all) }
    function closeDialogs() {
        for (const d of modalDialogs)
            d.close()
    }
    function showAbout() { aboutDialog.open() }
    function showProblemReport() { problemReportDialog.show() }
}
