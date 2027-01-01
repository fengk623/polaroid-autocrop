// `FrameKeeper --self-test <dir> --scan <tif>` (RFC-0011): drives the real UI controllers offscreen
// through import → detect → export → relink → final (real frame and synthetic), captures window snapshots
// and writes report.json. It cannot prove monitor colour or drawing in a real window (HV-02/HV-03).
#pragma once

#include <QEvent>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QSize>
#include <QString>

#include <functional>

class QQmlEngine;
class QQuickItem;
class QQuickWindow;

namespace fkapp {

class AppController;

class SelfTest : public QObject {
    Q_OBJECT
  public:
    SelfTest(AppController* app, QQuickWindow* window, QString outDir, QString scan,
             QObject* parent = nullptr);
    /// Runs synchronously (spinning the event loop); returns the process exit code.
    int run();
    /// FK-013: outcomes counted apart — "N passed, N failed, N skipped, N known issues (N no longer
    /// reproduce), N not applicable". A skip or a known issue is never counted as passed.
    QString summary() const;
    /// `--scenario <name>`: reproduces reported user flows and records what actually happens (observations,
    /// not assertions) in <dir>/scenario-<name>.json plus snapshots. Names: "relink", "count", "upright",
    /// "miniswhite", "memory".
    int runScenario(const QString& name);

  private:
    void check(const QString& name, bool ok, const QString& detail = {});
    /// A check whose precondition this scan does not meet (e.g. an untagged scan for a colour conversion):
    /// recorded as skipped with the reason, never as passed.
    void skip(const QString& name, const QString& why);
    void snapshot(const QString& name);
    QObject* findCanvas() const;
    QQuickItem* findItem(const QString& objectName) const;
    /// A left click through the window (a real input event), at `local` or the item's centre; false when the
    /// item is hidden or outside the window.
    bool click(QQuickItem* item, QPointF local = QPointF(-1, -1));
    void observe(const QString& name, const QJsonObject& data);
    /// Known issue (expected to reproduce until fixed, like ctest WILL_FAIL): reproduced → recorded, run
    /// passes; not reproduced → the run fails so the check is turned into a normal one with the fix.
    void known(const QString& ticket, const QString& name, bool reproduced, const QString& detail = {});
    /// A known-issue check whose precondition this scan does not meet (e.g. an 8-bit scan for a 16-bit
    /// issue): recorded as not applicable, neither reproduced nor a failure.
    void knownNotApplicable(const QString& ticket, const QString& name, const QString& why);
    void runKnownIssues(const QString& exportDir);
    /// FK-001 / FK-008 (U008): the replace guard, failed saves, backup restore, recovery snapshots, output
    /// settings.
    void runDataProtection();
    /// FK-004 (U009): privacy presets on a scan copy carrying identity, outputs read back byte for byte.
    void runPrivacy();
    /// UX-01 (U011): automatic count by default, per-scan override with the left-rail controls (mouse
    /// input), warnings updated without detecting again, single/multi/blank scans in one project, saved.
    void runCountSetting();
    /// UX-03 (U013): Shift tap switches Outer/Inner (real key events), Shift-drag keeps rectangles and
    /// circles, Shift+click / Shift+arrows / typing / dialogs / focus loss never switch, undo/redo, menu and
    /// tool buttons, saved and reopened.
    void runShapeEditing();
    /// UX-04 (U014): whole-scan rotation on a scan with four prints turned 0/90/180/270°: every print follows
    /// (clicks at the expected screen positions), count kept, four turns restore the view, one undo, exports
    /// before the turn relink bit-exact after it, uprights never doubled, saved, source file unchanged.
    void runScanRotation();
    /// UX-08 (U015): natural-blend default for new prints, per-print mask (right rail, typed width, undo,
    /// explicit batch), preview and final with the same mask, edge-change hint, saved, older projects
    /// unchanged.
    void runMaskDefaults();
    /// UX-09 (U016): drag-to-adjust and double-click input on the mask width (real mouse and keys):
    /// thresholds, bounds, Esc, invalid characters, Enter / focus loss, one undo step per drag, no preview
    /// backlog.
    void runScrubFields();
    /// FK-005 (U017): one byte budget for the caches on six generated scans: batch detection, switching
    /// scans, full-resolution view, composite previews given back and recomputed identically, job memory
    /// reserved before the job starts, memory pressure (output unchanged), relink checks independent of the
    /// cache, cancelled detection.
    void runMemoryBudget();
    /// FK-011 (U025): the window moves to a monitor with another profile (simulated): the proxy, the full
    /// resolution and the thumbnails are converted again, Preview and Full agree, outputs unchanged, a proxy
    /// converted for the previous monitor never shown; and back.
    void runDisplayProfile();
    /// FK-012 (U026): a Linear DNG export given back (relink, drag and drop) is refused with guidance and
    /// never imported as a scan.
    void runFormats();
    /// UX-05 (U018): libraries through the user's entry points — New Library (the replace guard), import into
    /// it, ratings and labels saved and reopened, the lock released on close, a library dropped on the
    /// window, a second instance (read-only, named), an abandoned lock taken over only after asking, a
    /// damaged catalog restored with the damaged file kept, an old project imported as a copy (unchanged),
    /// unsaved work recovered into the same library, Save As leaving the library as saved.
    void runLibrary();
    /// UX-05 (U019): the Library workspace and its home page — a fresh start opens it, New Library from the
    /// home page (mouse), cards with cover, counts and times, double-click enters, rename keeps the folder,
    /// Remove from List keeps the folder, a missing folder is shown as missing, G / D switch workspaces,
    /// editing keys idle in the Library workspace.
    void runHome();
    /// UX-05 (U020): inside a library — prints and scans lists, a library of twelve scans opened without
    /// decoding them all (cache, on-screen cells only), rating / colour / pick keys, sort and filters, the
    /// information panel (unknown stays unknown), manual order and everything kept after reopening, scan →
    /// prints, folders, one at a time, edit and back to the same print, edits recorded.
    void runLibraryGrid();
    /// F17 U033 (A10–A13, SelfTestRatings.cpp): icon-drawn stars, swatches and flags (no glyphs), Shift + key
    /// = apply and go to the next item (grid, single view, edit filmstrip), the HUD with its count, the key's
    /// scope (selection in the grid, the current item elsewhere), the information panel's order and rows.
    void runRatings();
    /// F17 U035b (pro-polish §4.8, SelfTestFilmstrip.cpp): the filmstrip under the library single view (a
    /// click shows that print, it follows the view), the current ring with its gap round the thumbnail, stars
    /// and label bar with the option only, the height dragged at the top hairline (96–200 px, stored).
    void runFilmstrip();
    /// F17 U041 (SelfTestLibraryFlows.cpp): exploratory Library-workflow checks — importing what the library
    /// already has, the same file twice, long non-ASCII names, the manual order changed under a filter and
    /// kept after reopening, a filter that hides everything and Clear.
    void runLibraryFlows();
    /// UX-06 part 2 (U021): the A1 flow from a new library to an edited print and back to it; switching
    /// workspaces keeps zoom, position, selection, unsaved changes and running jobs; opening and creating
    /// projects live in the Library workspace and a project opens in Edit Photos.
    void runWorkspaces();
    QString defaultWorkspace_; ///< the workspace of a fresh start, before the self-test chose Edit Photos
    /// U029 (UX-12): the full regression of docs/v1/FEATURE-FREEZE.md for the features no other section
    /// exercises — folder import, relocation, removing a scan, templates, reset and snap, review and exclude,
    /// navigation and view keys, zoom, overlays, compare, full screen, settings, About, typing guard. Checks
    /// are named "FREEZE <id> …" (tools/freeze-regression.py maps every entry of the freeze list to its
    /// evidence).
    void runFreezeRegression();
    /// UX-10 (U022): edge strips fold and unfold each panel (mouse, keyboard, shortcuts), the filmstrip spans
    /// the window, the canvas refits the whole scan and clicks still land on the print under the pointer
    /// after folding and resizing; widths and folded state are stored; Reset Layout.
    void runLayout();
    /// UX-06 (U021): the view switch between the overlays button and the zoom field; the top bar never
    /// overflows or overlaps at any window size and rail width (it compacts in a fixed order); the centre
    /// column keeps its minimum; the workflow steps follow the current print and lead to each step.
    void runToolbar();
    /// F17 U039b: re-detection keeps prints found again (H2) and asks about the scan it re-detects (H1);
    /// removing a scan asks first (H4); a read-only library refuses every edit (M6); exports name the prints
    /// they skip (M12).
    void runDetectSafety();
    /// Audit-logic 2026-12-15 (U039c): recovery snapshots of copies, the final output's depth consent and
    /// profile, files opened by the system, per-project state and settings, file system work off the UI
    /// thread (SelfTestLifecycle.cpp).
    void runLifecycle();
    /// F17 U040 (SelfTestEditFlows.cpp): edit-workflow flows end to end on their edge cases — Reset to
    /// Detected after reopening, non-ASCII folders, very long scan names, exporting into a folder with
    /// earlier exports.
    void runEditFlows();
    /// M-10: Detect Again gives an automatic upright the new detection's; a turn by hand stays (unless hand
    /// edits are replaced); thumbnails and the single view follow.
    void runRedetectUpright();
    /// F17 U031 (A4, A5, A8): the workspace switch always on screen (also with the edit left rail hidden),
    /// one activity indicator per workspace with a popover that cancels jobs, every removed top-bar action in
    /// a menu with the same shortcut, the breadcrumb, toasts (three at most, 4 s / 8 s / until closed)
    /// (SelfTestWorkspace.cpp).
    void runWorkspaceActivity();
    /// FK-009 (U024): every visible text has glyphs in its font (no boxes), stays inside its box and its
    /// clipping parent (no cut words), key controls are not covered; dark and light, three window sizes,
    /// rails shown and folded, the three right-rail tabs and the main dialogs. Language and scale come from
    /// the process (CI runs English and Chinese, 1× and 2×). Returns the number of problems.
    int runTextLayout();
    /// F17 A1/A3 (U030): every Theme token resolves in the dark and the light theme (no undefined value, no
    /// transparent colour where none is intended, the light theme maps every role), and the text and state
    /// colours meet WCAG contrast (text ≥ 4.5:1, state borders and marks ≥ 3:1) on the surfaces they are
    /// used on, in both themes.
    void runThemeTokens();
    /// F17 A6/A7/A9/A23 (U032, SelfTestPanels.cpp): rail sections keep their state across a settings reload,
    /// solo mode and expand/collapse all (mouse with modifiers, header menu, keyboard), the right rail's
    /// full-width tabs and one-row steps, number fields reset by a double-click on the label in one undo
    /// step, the changed dot, the wheel only with the focus.
    void runPanels();
    /// F17 A9: the right rail's label column from the widest label of the current language (also in the
    /// text scenario, which CI runs in Chinese).
    void runLabelColumn();
    QList<QQuickItem*> railSections(const QString& railKey) const;
    QQuickItem* sectionByKey(const QString& key) const;
    QQuickItem* sectionHeader(QQuickItem* section) const;
    void scrollIntoView(QQuickItem* item);
    /// Every rail section open (true) or back to its default state (false).
    void expandSections(bool expanded);
    /// F17 (U038c): a handle-drag frame paints within the budget from the cached scan layer, the cache
    /// changes no pixel (fit, after panning at 100 %, Full Print), the surround setting (A19) changes the
    /// pixels around the scan — also in Full Print — and persists, the context menu offers it, and the canvas
    /// chrome (label capsule, selected handle) takes the Theme's colours in both themes.
    void runCanvasChrome();
    /// F17 A20–A22 (U036, SelfTestDialogs.cpp): every dialog's buttons in both platform orders, Enter / Esc
    /// and the destructive default, the home page's keys and relative dates, Tab / Shift+Tab hiding the
    /// panels from the canvas and the library grid while Tab in a rail or a dialog still moves the focus.
    void runDialogsHome();
    /// F17 A15–A19 (U034, SelfTestLibrary.cpp): the library bar (≤ 36 px, fits), \ and the filter row, Clear,
    /// the thumbnail size (slider, Ctrl/⌘ + wheel, kept), the empty states and their ways out, and the single
    /// view as a loupe (Loading…, surround, Z / click / Space about the pointer, the full-resolution patch, I
    /// and the brief overlay, edge chevrons).
    void runLibraryLoupe();
    /// U034: the library bar fits at 1100 px with the widest rails (scope chips, filter row open) and wider,
    /// in the process's language; the text scenario runs it in Chinese and at 2× (runLibraryBarText).
    void checkLibraryBarFit();
    void runLibraryBarText();
    /// The text of a File-menu entry by objectName, in the menu bar the platform builds ("" when absent).
    QString menuEntryText(const QString& objectName) const;
    /// M-11: File-menu items name the open document: 图库 while a library is open, 工程 for a project.
    void checkFileMenuWording(bool library, const QString& where);
    /// M-12: detection warnings with details read wholly in the UI language (no English detail in zh_CN).
    void checkDetectionWarningText();
    void runLibraryCell();     ///< U034b: the library grid cell (pro-polish §4.6)
    void runLibraryCellText(); ///< U034b: the cell footer fits the smallest cell in this language and scale
    int checkLibraryCellFooter(const QString& where);
    QList<QQuickItem*> libraryCells() const;
    void doubleClick(QQuickItem* item, QPointF local = QPointF(-1, -1));
    /// Real input through the window system interface (as Qt Test): a key, a mouse event on `item` at
    /// `local`.
    void key(int key, Qt::KeyboardModifiers mods, bool press, const QString& text = {});
    void mouse(QQuickItem* item, QPointF local, QEvent::Type type,
               Qt::KeyboardModifiers mods = Qt::NoModifier);
    QQuickItem* findItemIf(const std::function<bool(QQuickItem*)>& pred) const;
    /// A right click / a pointer move with no button held (hover) through the window system interface.
    void rightClick(QQuickItem* item, QPointF local);
    void hover(QQuickItem* item, QPointF local);
    int inputTs_ = 0;
    void runTaskSafety(const QString& exportDir, const QString& projectPath);
    void checkPrintViews(QQuickItem* canvas);
    int scenarioMinIsWhite();
    QJsonArray known_;
    int scenarioRelink();
    int scenarioCount();
    int scenarioUpright();
    /// FK-005: memory after each stage of a batch (`--scan <dir>`, FK_BENCH_SCANS=N).
    int scenarioMemory();
    /// U038c: canvas paint and frame times (`--scenario canvasperf`; FK_BENCH_WINDOW=WxH, default 1440x900).
    int scenarioCanvasPerf();
    /// U038c: press at `from` on the canvas, `frames` moves by `step` (each waits for the frame it causes),
    /// release. Paint ms (ScanCanvas::paint alone) and frame ms (input → frame swapped) per move: median,
    /// p90, max; plus layer rebuilds and scrolls.
    QJsonObject measureCanvasFrames(QQuickItem* canvas, QPointF from, QPointF step, int frames);
    /// U038b: what the user waits for (import, project open, scan switches, full view, composite preview,
    /// a library of FK_BENCH_LIBRARY scans) in <dir>/scenario-timings.json (SelfTestPerf.cpp).
    int scenarioTimings();
    /// U044: time and memory of each step on a very large scan (`--scenario largescan`, SelfTestLarge.cpp).
    int scenarioLargeScan();
    /// U038b: the checks that pin the app-side performance work (SelfTestPerf.cpp).
    void runPerformance();
    /// U038d: scan switches in the edit workspace (`passes` × 6 scans; every other later pass jumps from one
    /// end of the strip to the other); `--scenario thumbs` runs it alone (FK_THUMB_PASSES, default 10).
    void runEditThumbs(const QString& base, int passes);
    /// U038e: a mask change re-blends from the kept samples (timed; compared with the full composite).
    struct CompositeBlend {
        double blendMs = -1, fullMs = -1, blendRequestMs = -1, fullRequestMs = -1;
        bool identical = false;
        QSize size;
    };
    CompositeBlend compositeBlendCheck(const QString& itemId, const QString& what, double budgetS);
    /// A library of `n` scans in `dir` (n names of one small scan, cached thumbnails copied); its folder.
    QString makeLibrary(int n, const QString& dir);
    /// U047: checks for the defects the review of the F17 change found (SelfTestReview.cpp, ST-U047-n).
    void runReview();
    /// U050: the deferred low-severity QML defects (SelfTestLows.cpp, BUGLOG A-Q-L*, ST-1, ST-INT-10):
    /// behaviour (full run, `--scenario lows`) and text fit (text scenario, full run).
    void runLows();
    void runLowsStates();
    void runLowsAccessibility(const QString& base);
    void runLowsThumbRevision(const QString& base);
    void runLowsText();
    /// M-2 (Mac acceptance): files chosen in a file panel (a QML list<url>) reach relinking by name.
    void runFileUrls();
    void runCaptureSource();                     // RFC-0019: where a file comes from, and its switches
    void runUndoWalks(int walks, unsigned seed); // chance sequences of undo steps
    void runMenuKeys();                          // #195: the keyboard and the menus (SelfTestMenuKeys.cpp)
    void runChosenPrints(); // which prints and scans a command takes, and what is left when one goes
    void runPerspective();  // Scott 2026-12-25: perspective correction, off by default
    void runScanFormats();  // F01 U067: JPEG/PNG scans, names in any language
    void runCacheFolders(); // Windows test 2026-12-18: Qt caches follow FK_SETTINGS_DIR
    void runImportScanUrls(QQmlEngine* engine, const QString& base); // W-M2 (#68)
    void runReviewMarks();                                           // W-12 (#70)
    void runShortcutKeyNames();                                      // W-8 (#78)
    void runLanguageTables(); ///< F18: every UI language's table, the system language mapping
    /// U057 (SelfTestWinAcceptanceUi.cpp): the Windows acceptance findings W-2, W-4–W-7, W-9, W-10, W-13
    /// (#73–#81).
    void runWinAcceptance();
    /// U062 (SelfTestWinRound2.cpp): the Windows re-test round 2 — N-1 (#89), N-2 (#90) and the remarks on
    /// #69, #70, #76, #82.
    void runWinRound2();
    /// U063 (SelfTestWinRound3.cpp): the Windows re-test round 3 — #76 (a corner typed back as shown) and
    /// #70 (the review state in the library; a hand-edited print is not accepted automatically).
    void runWinRound3();
    /// U064 (SelfTestWinRound4.cpp): the Windows re-test round 4 — #70 (the library single view's filmstrip
    /// tip) and N-1b (#89: a graded file named without the version).
    void runWinRound4();
    /// W-10 (#80): every shown number field keeps its unit clear of the number (also in the text scenario).
    void checkNumFieldUnits(const QString& where);
    void runUnitText(); ///< W-10 in the text scenario: a print in Edit Photos, every right-rail tab
    QJsonArray observations_;

    AppController* app_;
    QQuickWindow* window_;
    QString dir_, scan_;
    QJsonArray checks_;
    bool allOk_ = true;
};

} // namespace fkapp
