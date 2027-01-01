// AppController (RFC-0011, CONTRACT-ui-core §2): owns the fk::Project (source of truth), publishes read-only
// models, and turns every user action into a validated core command. QML never computes geometry.
#pragma once

#include "Display.hpp"
#include "ImageProvider.hpp"
#include "Jobs.hpp"
#include "Models.hpp"

#include "fk/cache.hpp"
#include "fk/composite.hpp"
#include "fk/glare.hpp"
#include "fk/library.hpp"
#include "fk/project.hpp"
#include "fk/redetect.hpp"

#include <QElapsedTimer>
#include <QImage>
#include <QLockFile>
#include <QObject>
#include <QRectF>
#include <QSettings>
#include <QTimer>
#include <QVariant>

#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>

/// U038b's app-side performance work is in this build (self-test checks that need its test hooks).
#define FK_U038B 1
/// U038e: the composite preview keeps a core fk::CompositePreview per print (a mask change only blends
/// again).
#define FK_U038E 1

namespace fkapp {

struct ExportOutcome;

class AppController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString projectName READ projectName NOTIFY projectChanged)
    Q_PROPERTY(QString projectPath READ projectPath NOTIFY projectChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY projectChanged)
    Q_PROPERTY(bool readOnly READ readOnly NOTIFY projectChanged)
    Q_PROPERTY(bool isLibrary READ isLibrary NOTIFY projectChanged)
    Q_PROPERTY(QString libraryFolder READ libraryFolder NOTIFY projectChanged)
    Q_PROPERTY(QVariantList libraryCards READ libraryCards NOTIFY librariesChanged)
    Q_PROPERTY(QObject* libraryGrid READ libraryGridObj CONSTANT)
    Q_PROPERTY(QVariantMap libraryView READ libraryView NOTIFY libraryViewChanged)
    Q_PROPERTY(QObject* scans READ scansObj CONSTANT)
    Q_PROPERTY(QObject* items READ itemsObj CONSTANT)
    Q_PROPERTY(QObject* jobs READ jobsObj CONSTANT)
    Q_PROPERTY(QString currentScanId READ currentScanId NOTIFY selectionChanged)
    Q_PROPERTY(QString currentItemId READ currentItemId NOTIFY selectionChanged)
    // P3: QML reads cached copies, rebuilt once per change (and announced only when they differ); C++ callers
    // of currentScan() / currentItem() / counts() still get them computed afresh
    Q_PROPERTY(QVariantMap currentScan READ currentScanView NOTIFY currentScanChanged)
    Q_PROPERTY(QVariantMap currentItem READ currentItemView NOTIFY currentItemChanged)
    Q_PROPERTY(QStringList selectedItemIds READ selectedItemIds NOTIFY selectionChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QVariantMap settings READ settings NOTIFY settingsChanged)
    Q_PROPERTY(QStringList templates READ templates NOTIFY templatesChanged)
    Q_PROPERTY(QVariantMap counts READ countsView NOTIFY countsChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY currentChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY currentChanged)
    /// F17 H2: a re-detection that would remove prints, waiting for the user (empty when none).
    Q_PROPERTY(QVariantMap redetectReview READ redetectReview NOTIFY redetectReviewChanged)
    /// F17 H4: the last removed scan can be put back.
    Q_PROPERTY(bool canUndoRemoveScan READ canUndoRemoveScan NOTIFY projectChanged)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString buildCommit READ buildCommit CONSTANT)
    Q_PROPERTY(QString buildId READ buildId CONSTANT)
    Q_PROPERTY(QString platform READ platform CONSTANT)
    Q_PROPERTY(QString displayProfileName READ displayProfileName NOTIFY displayProfileChanged)

  public:
    explicit AppController(QObject* parent = nullptr);
    ~AppController() override;

    // ---- properties ----
    QString projectName() const;
    QString projectPath() const { return projectPath_; }
    bool dirty() const { return dirty_; }
    bool readOnly() const { return readOnly_; }
    /// UX-05: a library (`<Name>.fklibrary/`) is open rather than a project file.
    bool isLibrary() const { return !libraryFolder_.isEmpty(); }
    QString libraryFolder() const { return libraryFolder_; }
    QObject* scansObj() { return scans_; }
    QObject* itemsObj() { return items_; }
    QObject* libraryGridObj() { return libraryGrid_; }
    /// U020: how the library lists its prints or scans: {show ("prints"/"scans"), sort (LibrarySortKey name),
    /// descending, minRating, pick, color, text, scanId (one scan's prints), folder, mode ("grid"/"single"),
    /// scans, prints, shown}.
    QVariantMap libraryView() const;
    QObject* jobsObj() { return jobs_->model(); }
    QString currentScanId() const { return QString::fromStdString(curScan_); }
    QString currentItemId() const { return QString::fromStdString(curItem_); }
    QVariantMap currentScan() const;
    QVariantMap currentItem() const;
    QVariantMap currentScanView() const { return currentScanView_; }
    QVariantMap currentItemView() const { return currentItemView_; }
    QVariantMap countsView() const { return countsView_; }
    /// Diagnostics (self-test P3): how often currentItem() was built (each build plans the export).
    int currentItemBuilds() const { return currentItemBuilds_; }
    QStringList selectedItemIds() const;
    bool busy() const { return jobs_->busy(); }
    QVariantMap settings() const;
    /// What the next start reads for `key` (the stored value, text in INI storage); self-test UX-10.
    QVariant storedSetting(const QString& key) const;
    QStringList templates() const;
    QVariantMap counts() const;
    bool canUndo() const;
    bool canRedo() const;
    QString version() const;
    QString buildCommit() const;
    QString buildId() const;
    QString platform() const;
    /// FK-011: the display profile the canvas converts to and where it came from (About dialog).
    QString displayProfileName() const;

    // ---- project ----
    Q_INVOKABLE void newProject();
    Q_INVOKABLE bool openProject(const QVariant& url);
    Q_INVOKABLE bool saveProject();
    Q_INVOKABLE bool saveProjectAs(const QVariant& url);
    // ---- libraries (UX-05, U018, RFC-0018) ----
    /// Q4: new libraries go into the user's Documents folder unless another one is chosen.
    Q_INVOKABLE QString defaultLibraryParent() const;
    /// The folder a library named `name` gets in `parentUrl`: {folder, folderName, free}.
    Q_INVOKABLE QVariantMap libraryTarget(const QVariant& parentUrl, const QString& name) const;
    /// Creates `<parent>/<name>.fklibrary` and opens it (read-write, locked).
    Q_INVOKABLE bool newLibrary(const QVariant& parentUrl, const QString& name);
    /// Opens a library folder: read-write with our lock, or read-only when another instance holds it (the
    /// notice names who), when its lock is stale (libraryLockStale asks first) or when a later version wrote
    /// it.
    Q_INVOKABLE bool openLibrary(const QVariant& folderUrl);
    /// Pre-check of "Import project into a new library": {ok, error, scans, prints, missingScans,
    /// exportRecords, destination}.
    Q_INVOKABLE QVariantMap checkProjectImport(const QVariant& projectUrl, const QVariant& parentUrl,
                                               const QString& name) const;
    /// Copies an old project into a new library (the project file is only read) and opens the library.
    Q_INVOKABLE bool importProjectAsLibrary(const QVariant& projectUrl, const QVariant& parentUrl,
                                            const QString& name);
    /// The user agreed to take over the stale lock libraryLockStale asked about.
    Q_INVOKABLE bool takeOverLibrary();
    /// UX-05 (RFC-0018 §2): a print's or scan's library data — rating (0–5), pick ("none", "picked",
    /// "rejected"), colorLabel ("none", "red", "yellow", "green", "blue", "purple"), textLabels, manualOrder.
    /// Keys left out are unchanged; invalid values are refused (false).
    Q_INVOKABLE bool setLibraryMeta(const QString& id, const QVariantMap& values);
    Q_INVOKABLE QVariantMap libraryMeta(const QString& id) const;
    /// The library's lock as this instance sees it: {present, ours, host, user, heartbeatAt}.
    Q_INVOKABLE QVariantMap libraryLockInfo() const;
    /// U019 (home page): the libraries this app knows (opened before, newest first): {folder, name, exists,
    /// readable, cover (image URL or ""), scans, prints (−1 unknown), opened, modified (local text), current,
    /// inUse (another instance writes it), readOnly}; U036: openedAgo (relative: "2 days ago"), openedFull
    /// and modifiedFull (long local date and time, for the tooltip).
    QVariantList libraryCards() const;
    /// U036 (spec §4.16): `then` relative to `now` (seconds since the epoch; `now` < 0 = the current time) in
    /// the UI language: "just now", "5 minutes ago", "3 hours ago", "yesterday", "4 days ago", "2 weeks ago",
    /// "3 months ago", "2 years ago". A time in the future reads "just now".
    Q_INVOKABLE QString relativeTime(qint64 then, qint64 now = -1) const;
    /// Diagnostic (audit M11): library folders read for the cards since start.
    int libraryCardDiskReads() const { return cardDiskReads_; }
    /// Writes the open library's cover thumbnail into its cache (when this instance writes the library) and
    /// refreshes libraryCards.
    Q_INVOKABLE void refreshHome();
    /// Renames a library (its name; the folder is kept). Refused while another instance writes it.
    Q_INVOKABLE bool renameLibrary(const QVariant& folderUrl, const QString& name);
    /// Removes a library from the home page list; the folder and everything in it stay on disk.
    Q_INVOKABLE void forgetLibrary(const QVariant& folderUrl);
    // ---- the library workspace (U020) ----
    /// Changes one of libraryView's keys; the sort is kept per list in the library (`library.json` sort).
    Q_INVOKABLE void setLibraryView(const QString& key, const QVariant& value);
    /// The sort keys in the order offered: {key, text}.
    Q_INVOKABLE QVariantList librarySortOptions() const;
    /// The folders the library's scans come from: {path, name, scans, exists}.
    Q_INVOKABLE QVariantList libraryFolders() const;
    /// What the information panel shows for a print or a scan (unknown values are empty; the capture time is
    /// never the scan date).
    Q_INVOKABLE QVariantMap libraryInfo(const QString& id);
    /// Selects a print (also in Edit Photos) or, in the scans list, a scan.
    Q_INVOKABLE void librarySelect(const QString& id, bool extend = false, bool toggle = false);
    /// Library data for the selection: the selected prints, or the current scan in the scans list
    /// (setLibraryMeta's keys).
    Q_INVOKABLE bool libraryApply(const QVariantMap& values);
    /// F17 A11–A13 (U033): a rating, colour label or pick given with a key. `scope` "selection" (the grid):
    /// every selected print the grid shows (ST-U049-2: never one the filter hides); "current" (the single
    /// view): only the print shown; "edit" (Edit Photos, the filmstrip): only the current print; in the
    /// library's scans list the current scan. With `advance` the next entry (grid order; filmstrip order in
    /// Edit Photos) becomes the current one, taken before the change (a filter may hide the changed entry).
    /// Returns how many entries it was applied to (0: refused, read-only or nothing current); the catalog
    /// changes once, as one undo step (ST-U049-3; setLibraryMeta too, when it changes a rating, pick or
    /// label).
    Q_INVOKABLE int libraryApplyKey(const QVariantMap& values, const QString& scope, bool advance);
    /// Manual order: moves `id` "first", "earlier", "later" or "last" in the shown list (switches the sort to
    /// manual, numbering every entry in the order shown).
    Q_INVOKABLE void libraryMove(const QString& id, const QString& where);
    /// A grid cell is on screen: its scan's thumbnails are decoded when neither memory nor the library's
    /// cache has them (FK-005: never every scan at once).
    Q_INVOKABLE void libraryRequestThumb(const QString& scanId);
    /// The single view shows this scan's print: its preview is read when not in memory.
    Q_INVOKABLE void libraryRequestPreview(const QString& scanId);
    /// F17 A17/A18 (U034) the single view (loupe) of a print or a scan: its picture's size in scan pixels as
    /// shown (upright print, turned scan), the proxy's scale, whether the preview is read yet, and the info
    /// overlay's fields {kind, width, height, proxyScale, preview, loading, title, scanName, rating,
    /// colorLabel, pick, dpi, status}.
    Q_INVOKABLE QVariantMap libraryLoupe(const QString& id) const;
    /// The loupe at 100 %: reads the rectangle (x, y, w, h in the picture's shown pixels) of the current
    /// scan at full resolution on the io lane; libraryDetailReady gives it as image://fk/loupe/<id>?<gen>.
    /// Only one patch is kept (counted in the cache budget as "loupe").
    Q_INVOKABLE void libraryRequestDetail(const QString& id, double x, double y, double w, double h);
    /// Drops the loupe's full-resolution patch (back to fit, another print, single view left).
    Q_INVOKABLE void libraryReleaseDetail();
    /// Diagnostics (self-test): scans decoded for a preview since the start.
    Q_INVOKABLE int previewDecodes() const { return previewDecodes_; }
    /// A folder holding a library (or a file inside one).
    Q_INVOKABLE bool isLibraryPath(const QVariant& url) const;
    /// The local path of a file: URL (dialogs give URLs).
    Q_INVOKABLE QString localFile(const QVariant& url) const;
    // ---- data protection (FK-001, FK-008, RFC-0017) ----
    /// What replacing the open project would lose: {unsaved (dirty with content), jobs (running/queued
    /// count)}.
    Q_INVOKABLE QVariantMap replaceInfo() const;
    /// FK-008: the damaged project at `url` is moved aside (kept) and its backup opened at the same path,
    /// unsaved.
    Q_INVOKABLE bool restoreBackup(const QVariant& url);
    /// Recovery snapshots of unsaved work (crash or forced quit): {file, name, projectPath, savedAt}.
    Q_INVOKABLE QVariantList recoverySnapshots() const;
    Q_INVOKABLE bool recoverSnapshot(const QString& file);
    Q_INVOKABLE void discardSnapshot(const QString& file);
    /// The user chose "Don't save": the snapshot of the current project is no longer wanted.
    Q_INVOKABLE void discardCurrentRecovery();
    /// Writes the recovery snapshot now (normally a few seconds after the last change).
    Q_INVOKABLE void writeRecovery();
    /// What the timer does a few seconds after the last change: the project is copied here and written on
    /// the io lane (audit-perf #10).
    void writeRecoveryInBackground();
    /// The current work's snapshot file: the one this session last wrote or recovered, else the one it would
    /// write — named by the document's id and its file (audit H3).
    Q_INVOKABLE QString currentRecoveryFile() const;
    Q_INVOKABLE void importScans(const QVariantList& urls);
    Q_INVOKABLE void importFolder(const QVariant& url);
    /// F17 H4: removes a scan and all its work from the project (never its file); refused read-only. The
    /// UI asks first (scanDataInfo); undoRemoveScan puts the last removed scan back.
    Q_INVOKABLE bool removeScan(const QString& scanId);
    Q_INVOKABLE bool undoRemoveScan();
    bool canUndoRemoveScan() const;
    /// F17 H1/H2/H4: what a scan's prints carry (all scans when `scanId` is empty): {name, scans,
    /// scansWithPrints, prints, rated, picked, labelled, ordered, exported, relinked, finals, strokes,
    /// manual, userData, lossText}.
    Q_INVOKABLE QVariantMap scanDataInfo(const QString& scanId) const;
    /// F17 H2: prints found again keep their id and data; boundaries edited by hand are kept unless
    /// `replaceManual`; prints not found again are removed only after resolveRedetection.
    Q_INVOKABLE void detectScan(const QString& scanId, const QString& templateName = {},
                                bool replaceManual = false);
    /// The same for several scans: {name (empty), scans, …} of all of them together.
    Q_INVOKABLE QVariantMap scansDataInfo(const QStringList& scanIds) const;
    /// Several scans, as one undo step (#185).
    Q_INVOKABLE void detectScans(const QStringList& scanIds, const QString& templateName = {},
                                 bool replaceManual = false);
    /// Every scan of the project, as one undo step.
    Q_INVOKABLE void detectAllScans(const QString& templateName = {}, bool replaceManual = false);
    /// F17 H2: the answer to redetectReview: "remove" (apply, the prints not found again are removed),
    /// "keep" (apply, they stay) or "cancel" (the scan keeps its prints as they were).
    Q_INVOKABLE void resolveRedetection(const QString& scanId, const QString& choice);
    QVariantMap redetectReview() const;
    /// UX-01: the scan's count — automatic (no count warning) or the expected number of prints (1–12, kept
    /// while automatic). Updates the count warning at once; does not detect again.
    Q_INVOKABLE void setScanCount(const QString& scanId, bool autoCount, int expectedCount);
    /// #191: for several scans, as one undo step; an `expectedCount` of 0 leaves each scan's number.
    Q_INVOKABLE void setScanCounts(const QStringList& scanIds, bool autoCount, int expectedCount);
    Q_INVOKABLE void relocateMissing(const QVariant& folderUrl);

    // ---- selection ----
    Q_INVOKABLE void selectScan(const QString& scanId);
    /// #161: a click in the Edit workspace's list of scans. `extend`: the scans from the current one to this;
    /// `toggle`: this one more or less. All prints of the chosen scans are selected.
    Q_INVOKABLE void selectScanInList(const QString& scanId, bool extend, bool toggle);
    Q_INVOKABLE void selectItem(const QString& itemId, bool extend = false, bool toggle = false);
    Q_INVOKABLE void selectAllItems();
    Q_INVOKABLE void stepItem(int delta);
    Q_INVOKABLE void stepScan(int delta);

    // ---- item edits (one undo step each) ----
    Q_INVOKABLE void setOuter(const QString& itemId, const QVariantMap& shape);
    Q_INVOKABLE void setInner(const QString& itemId, const QVariantMap& shape);
    Q_INVOKABLE void setOuterNumeric(const QString& itemId, int corner, double x, double y);
    Q_INVOKABLE void setInnerKind(const QString& itemId, const QString& kind);
    Q_INVOKABLE void resetToDetected(const QString& itemId);
    /// W-6 (#76): one outer corner back to its detected position (double-click on the corner's label); one
    /// undo step; nothing when the detected outline was not kept or the corner is already there.
    Q_INVOKABLE void resetOuterCorner(const QString& itemId, int corner);
    Q_INVOKABLE void rotateUpright(const QString& itemId, int delta);
    /// UX-04: turns the whole scan's view by `delta` quarter turns (clockwise positive). Every print follows;
    /// no boundary, file or export record changes; one undo step for the whole scan.
    Q_INVOKABLE void rotateScan(const QString& scanId, int delta);
    /// F12 (U066): how an untagged scan's colors are read: "srgb", "display_p3", "adobe_rgb", "prophoto",
    /// "none", or "" for the app's default ("untaggedAs" setting).
    Q_INVOKABLE void setScanColorReadAs(const QString& scanId, const QString& id);
    /// UX-08: the print's mask. A mode comes with its natural-blend preset (mm when the DPI is reliable); the
    /// width keeps the choice's unit. Undoable, saved per print; the preview and the final output use it.
    Q_INVOKABLE void setItemMaskMode(const QString& itemId, const QString& mode);
    Q_INVOKABLE void setItemMaskWidth(const QString& itemId, double width);
    Q_INVOKABLE void resetItemMask(const QString& itemId);
    /// Explicit batch: the listed prints take `fromItemId`'s mask. Returns how many changed.
    Q_INVOKABLE int applyMaskToItems(const QString& fromItemId, const QStringList& itemIds);
    /// UX-09: a drag on a value (scrubbing). begin remembers the mask; live changes update the print (and its
    /// coalesced preview) without undo steps; end commits one undo step for the whole drag, or restores
    /// (Esc).
    Q_INVOKABLE void beginMaskEdit(const QString& itemId);
    Q_INVOKABLE void setItemMaskWidthLive(const QString& itemId, double width);
    Q_INVOKABLE void endMaskEdit(const QString& itemId, bool commit);
    Q_INVOKABLE void setReviewed(const QString& itemId, bool reviewed);
    /// One click for a photo of prints: detects the scan's prints at any angle and corrects the perspective
    /// of those photographed at one, whatever the "autoPerspective" setting.
    Q_INVOKABLE void correctPerspective(const QString& scanId);
    /// Several scans, as one undo step (#185).
    Q_INVOKABLE void correctPerspectives(const QStringList& scanIds);
    Q_INVOKABLE void setPerspective(const QString& itemId, bool corrected);
    /// RFC-0019: where the files come from ("" not set, "scan", "copy", "phone"). To or from "phone" detects
    /// them again.
    Q_INVOKABLE void setCaptureSource(const QStringList& scanIds, const QString& source);
    /// Phone photos: the correction of all their prints, on or off (one undo step per file).
    Q_INVOKABLE void setPhonePerspective(const QStringList& scanIds, bool corrected);
    /// Copy shots and phone photos: reflected light taken out of previews and exports.
    Q_INVOKABLE void setReduceGlare(const QStringList& scanIds, bool on);
    /// Where the user marked reflections in a file (scan coordinates): Reduce glare then works only there.
    /// One undo step each.
    void addGlareMark(const std::string& scanId, const fk::Ellipse& mark);
    void removeGlareMark(const std::string& scanId, size_t index);
    Q_INVOKABLE void clearGlareMarks(const QString& scanId);
    /// How much is taken away at the marks (GlareMarks::strength, 0–1).
    Q_INVOKABLE void setGlareStrength(const QString& scanId, double strength);
    /// The files behind the entries that the library's keys act on (`scope` as in libraryApplyKey).
    Q_INVOKABLE QStringList libraryScanIds(const QString& scope) const;
    /// The files of the selected prints, or the current file (Edit panel, #162).
    Q_INVOKABLE QStringList selectedScanIds() const;
    /// What these files have in common: captureSource, correctPerspective, reduceGlare; where they differ
    /// (#163), mixedSource, mixedPerspective, mixedGlare. anyPhone, anyGlare: some of them offer the switch.
    Q_INVOKABLE QVariantMap sourceInfo(const QStringList& scanIds) const;
    Q_INVOKABLE void setExcluded(const QString& itemId, bool excluded);
    Q_INVOKABLE void reviewAndNext();
    /// Scott 2026-12-18: marks (or unmarks) the print, or every selected print when it is one of them, in one
    /// undo step.
    Q_INVOKABLE void setReviewedWithSelection(const QString& itemId, bool reviewed);
    Q_INVOKABLE void toggleExcludedSelection();
    /// Several prints, as one undo step.
    Q_INVOKABLE void setExcludedFor(const QStringList& itemIds, bool excluded);
    Q_INVOKABLE void resetPrintsToDetected(const QStringList& itemIds);
    /// The prints that commands on "the selected prints" take: the selection, and in the library only what it
    /// shows — in its scans view every print of the selected scans.
    Q_INVOKABLE QStringList chosenPrintIds() const;
    /// false while the library's grid hides the current scan or print (filter, folder): no command changes it
    /// then
    Q_INVOKABLE bool currentShown() const;
    /// the file the save panel starts with; empty without a scan
    Q_INVOKABLE QUrl suggestedProjectFile(const QUrl& folder) const;
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void snapOuter(const QString& itemId);

    // ---- settings ----
    Q_INVOKABLE void setSetting(const QString& key, const QVariant& value);
    /// A setting's default (F17 A23: a number field's double-click reset and its "changed" dot).
    Q_INVOKABLE QVariant settingDefault(const QString& key) const;
    /// F17 A6/A7 (U032): panel layout state under `ui/v1/<key>` (section open/closed, solo mode per rail):
    /// stored at once, no settingsChanged (nothing else depends on it). `fallback` gives the type.
    Q_INVOKABLE QVariant uiState(const QString& key, const QVariant& fallback) const;
    Q_INVOKABLE void setUiState(const QString& key, const QVariant& value);
    Q_INVOKABLE void setExportFolder(const QVariant& url);
    Q_INVOKABLE void cancelJob(int id);

    // ---- export / relink / final ----
    /// Items an export would include, with the unreviewed low-confidence ones listed for confirmation.
    /// `fullPrint`: the plan of the print with its frame, not of its image area (#151).
    Q_INVOKABLE QVariantMap prepareExport(const QStringList& itemIds, bool fullPrint = false);
    /// `allowDepthReduction`: the user's explicit consent to write 8 bits from a 16-bit scan (FK-010).
    Q_INVOKABLE void exportImageAreas(const QStringList& itemIds, bool allowDepthReduction = false);
    Q_INVOKABLE void exportFullPrints(const QStringList& itemIds, bool allowDepthReduction = false);
    /// Assesses graded files by weighing all evidence (RFC-0006 §Relink v2). With `targetItemId` only that
    /// print is considered and, if none of its exports matches, a new alignment is offered. `update`
    /// re-assesses rows already shown (result: relinkRowUpdated instead of relinkResults).
    Q_INVOKABLE void relinkFiles(const QVariantList& urls, const QString& targetItemId = QString(),
                                 bool update = false);
    Q_INVOKABLE void applyRelink(const QVariantList& rows);
    /// Every print of the project, for choosing a relink target: {id, label, scanName}.
    Q_INVOKABLE QVariantList relinkTargets() const;
    /// Window drop: projects open, scans import, graded files (our metadata, an export name, or not a TIFF)
    /// relink.
    Q_INVOKABLE void dropFiles(const QVariantList& urls);
    /// Files the system asks to open (command line, Finder's QFileOpenEvent): the same path as a drop, so a
    /// project or a library asks about unsaved changes first (audit M5, L4).
    void openSystemFiles(const QStringList& paths);
    /// Audit M5: macOS delivers a double-clicked document as QEvent::FileOpen (installed on the
    /// application).
    bool eventFilter(QObject* watched, QEvent* event) override;
    /// Reads an ICC profile chosen to interpret a graded file (FK-003): {ok, id "file", label, sha256} or
    /// {ok false, error}. Unreadable profiles are refused.
    Q_INVOKABLE QVariantMap loadIccProfile(const QVariant& url);
    /// FK-004: the descriptive fields an export of the current scan would carry with the current preset and
    /// format
    /// ({name, value, identity}); empty when the scan's metadata is not known yet.
    Q_INVOKABLE QVariantList privacyPreview() const;
    Q_INVOKABLE QVariantMap prepareFinal(const QStringList& itemIds);
    Q_INVOKABLE void exportFinal(const QStringList& itemIds, const QVariantMap& confirmations);
    Q_INVOKABLE void requestCompositePreview(const QString& itemId);

    // ---- templates ----
    Q_INVOKABLE bool saveTemplate(const QString& name);
    Q_INVOKABLE void deleteTemplate(const QString& name);

    // ---- misc ----
    Q_INVOKABLE void revealInFileManager(const QString& path);
    /// M5: a shortcut as the platform writes it ("Ctrl+N", "⌘N"); a StandardKey (a number in QML) is shown as
    /// its letter binding when it has one.
    Q_INVOKABLE QString shortcutText(const QVariant& shortcut) const;
    Q_INVOKABLE QString defaultExportFolder() const;
    Q_INVOKABLE QString fileUrl(const QString& path) const;
    Q_INVOKABLE void notify(const QString& text, const QString& kind = QStringLiteral("info"));
    /// FK-005: process memory (RSS, private, accounted buffers) and the cache budget with what it holds
    /// (bytes and counts per kind, reserved job memory, evictions, memory-pressure events).
    Q_INVOKABLE QVariantMap memoryReport() const;

    // ---- canvas support (C++ only) ----
    struct CanvasScan {
        QImage display;     ///< proxy in display space
        int proxyScale = 1; ///< scan px per proxy px
        int64_t width = 0, height = 0;
        int rotation = 0; ///< UX-04: view quarter turns clockwise
        bool ready = false;
        QString state, error;
        std::vector<const fk::ItemRecord*> items;
        fk::GlareMarks glareMarks; ///< the places marked as reflections
    };
    CanvasScan canvasScan() const;
    /// UX-08 (self-test): {preview, final} masks last used for the print (mode -1 = not made yet).
    std::pair<fk::MaskParams, fk::MaskParams> masksUsed(const std::string& itemId) const;
    // test access (self-test): generations and the job runner
    quint64 itemGeneration(const std::string& itemId) const;
    /// Item generation the cached composite preview was computed for (0 = no preview).
    quint64 compositePreviewGeneration(const std::string& itemId) const;
    JobRunner* jobRunner() const { return jobs_; }
    int exportRecordCount() const { return static_cast<int>(project_.exportRecords.size()); }
    const fk::ItemRecord* item(const std::string& itemId) const;
    const fk::ScanRecord* scanOf(const std::string& itemId) const;
    /// Live (uncommitted) geometry while dragging; committed with setOuter/setInner on release.
    void commitShape(const std::string& itemId, bool outer, const fk::Shape& s);
    /// W-12c (#70): a print's state in the library ("Exported · Accepted automatically"): the single view,
    /// the info panel and the grid cell's tip read the same
    static QString libraryPrintStatus(const fk::ItemRecord& it);
    /// Full-resolution view: renders scan rect `r` (scan px) at `outW`×`outH` on the io lane.
    using DetailFn = std::function<void(QImage, QRectF, quint64)>;
    /// Audit-perf #3: a newer request of the same `requester` (a canvas) cancels the one it supersedes.
    void requestDetail(QRectF r, int outW, int outH, quint64 generation, DetailFn done,
                       const QObject* requester = nullptr);
    QImage compositePreview(const std::string& itemId) const;
    /// Test hook (self-test, #203): shows `img` as the print's composite preview.
    void setTestCompositePreview(const QString& itemId, const QImage& img);
    QImage thumbnail(const QString& id) const;
    /// U038b: the open library's cached thumbnails that are read on the image loader thread.
    const DiskThumbIndex& diskThumbs() const { return diskThumbs_; }
    /// Test hook (self-test R6): the whole-file fingerprint of the next imports fails as on an I/O error.
    void setTestFingerprintFailure(bool fail) { failFingerprintForTest_ = fail; }
    /// Diagnostics (self-test, audit-perf #6): composite previews made from cached inputs (no scan or
    /// graded-file read).
    int compositeInputReuses() const { return compositeInputReuses_; }
    /// Test hook (self-test, U038e): composite previews read and resample everything again with
    /// fk::compositeToBuffer, as before U038e (the reference for the pixel-identity check and the timings).
    void setTestFullCompositePreview(bool full) { fullCompositePreviewForTest_ = full; }
    /// Diagnostics (self-test, U038e): seconds the last composite preview spent compositing (blend or full).
    double lastCompositeSeconds() const { return lastCompositeSeconds_; }
    JobRunner* jobRunner() { return jobs_; }
    bool waitIdle(int timeoutMs);
    // ---- memory budget (FK-005) ----
    /// The canvas's own images (pyramid levels above the proxy, the full-resolution patch): counted, kept.
    void setCanvasBytes(uint64_t bytes);
    /// Drops every cache that can be rebuilt (OS memory pressure; the self-test calls it directly).
    void onMemoryPressure();
    /// Test hook: another cache budget (0 = the device default).
    void setCacheBudget(uint64_t bytes);
    const fk::CacheLedger& cacheLedger() const { return cache_; }
    // ---- display profile (FK-011) ----
    /// The window is on `screen` now, or its ICC may have changed: read the profile and convert again if it
    /// differs (main.cpp calls it on screen changes and every 5 s).
    void refreshDisplayProfile(QScreen* screen);
    /// Test hook: behave as if the window had moved to a monitor with this profile (the screen is ignored
    /// until it is cleared with std::nullopt).
    void setDisplayProfileOverride(std::optional<DisplayProfileInfo> p);
    /// Display-space images in use were made for this generation (bumped when the display profile changes).
    quint64 displayGeneration() const { return displayGen_; }
    fk::Project& project() { return project_; }

  Q_SIGNALS:
    void projectChanged();
    void selectionChanged();
    void currentChanged();
    void busyChanged();
    void settingsChanged();
    void templatesChanged();
    void scanImageChanged(const QString& scanId);
    /// The picture's reflected light was taken out, or put back: full-resolution patches are read again.
    void glareChanged(const QString& scanId);
    void geometryChanged(const QString& itemId);
    void compositePreviewReady(const QString& itemId);
    void notification(const QString& text, const QString& kind);
    void relinkResults(const QVariantList& rows);
    /// FK-008: opening failed because the file is damaged; a backup from the last save can be restored.
    void backupAvailable(const QString& path, const QString& backupName, const QString& backupTime);
    /// A project file was dropped: QML asks about unsaved changes before opening it (FK-001).
    void openRequested(const QString& url);
    void relinkRowUpdated(const QVariantMap& row);
    void exportFinished(const QString& folder, int written, int failed);
    void confirmationNeeded(const QString& title, const QString& text);
    /// FK-011: the display profile changed (another monitor, another ICC): display images were converted
    /// again.
    void displayProfileChanged();
    /// UX-05: the library was opened read-only because its lock looks abandoned; QML asks whether to take it
    /// over (takeOverLibrary). Never taken silently.
    void libraryLockStale(const QString& host, const QString& user, const QString& lastSeen);
    /// The known libraries or what their cards show changed (U019).
    void librariesChanged();
    void libraryViewChanged();
    /// U034: the loupe's full-resolution patch for `id` (picture pixels x, y, w, h), generation `gen`.
    void libraryDetailReady(const QString& id, double x, double y, double w, double h, int gen);
    void redetectReviewChanged();
    /// F17 H4: a scan was removed; QML offers Undo.
    void scanRemoved(const QString& name);
    void currentScanChanged();
    void currentItemChanged();
    void countsChanged();

  private:
    struct ScanRuntime {
        QImage display;
        // RFC-0019: `display` without reflected light, made in the background for these areas of it
        QImage withoutGlare;
        qint64 withoutGlareOf = 0; ///< cacheKey of the display it was made from
        std::vector<fk::Shape> glareAreas;
        fk::GlareMarks glareMarks; ///< the user's marks it was made with
        std::shared_ptr<const std::vector<fk::GlareMap>> glare;
        int glareJob = 0;
        /// What is shown: `withoutGlare` when it belongs to the display, else the display.
        const QImage& picture() const {
            return !withoutGlare.isNull() && withoutGlareOf == display.cacheKey() ? withoutGlare : display;
        }
        int proxyScale = 1;
        QImage thumb;
        std::map<std::string, QImage> itemThumbs;
        QString state = QStringLiteral("pending"); // pending, detecting, ready, error, missing, changed
        QString error;
        fk::MetadataSet meta; ///< descriptive metadata of the scan (privacy panel, FK-004)
        bool metaKnown = false;
        bool profileFitsPng = true; ///< #175: false when a PNG file cannot carry the scan's profile
        quint64 rev = 0;
        std::shared_ptr<std::mutex> sourceMutex = std::make_shared<std::mutex>();
        std::shared_ptr<fk::TiffSource> source; ///< for full-resolution view tiles
        DisplayConverter display2;
        bool converterReady = false;
    };
    struct Snapshot {
        fk::Shape outer, inner;
        fk::BoundarySource outerSource, innerSource;
        int upright = 0;
        bool reviewed = false;
        quint64 seq = 0; ///< order across the print's and the scan's steps (one undo history)
        fk::MaskChoice mask{};
        bool maskSet = false;
        bool excluded = false;                                          ///< U040: Exclude is an undo step
        fk::UprightSource uprightSource = fk::UprightSource::automatic; ///< M-10
        bool perspective = false;
    };
    struct UndoState {
        std::vector<Snapshot> undo, redo;
    };
    /// A scan with its prints, their undo history and their detected boundaries, kept to be put back.
    struct KeptScan {
        fk::ScanRecord scan;
        std::map<std::string, UndoState> undo;
        std::map<std::string, std::pair<fk::Shape, fk::Shape>> detected;
    };
    KeptScan keepScan(const fk::ScanRecord& scan) const;
    /// What startDetect was asked for, while that detection is waiting or running.
    /// How Undo takes a detection back: print by print, or with the scan's step made when it was asked for:
    /// a detection by command (#176) or a new photo source (#171)
    enum class DetectStep { prints, scan, source };
    struct DetectRun {
        quint64 number = 0; ///< only the latest run of a scan is applied
        std::shared_ptr<fk::Template> tmpl;
        bool replaceManual = false, perspective = false;
        DetectStep step = DetectStep::prints;
    };
    std::map<std::string, DetectRun> detectRuns_;
    quint64 detectRunCount_ = 0;
    /// Whole-scan steps (UX-04 the view rotation, the marked reflections, RFC-0019 the photo source and its
    /// switches), ordered with the prints' steps by `seq`.
    struct ScanStep {
        int rotation = 0;
        fk::GlareMarks glareMarks;
        quint64 seq = 0;
        std::string captureSource;
        bool reduceGlare = false, correctPerspective = true;
        bool autoCount = true; ///< #191
        int expectedCount = 0;
        /// #171: a new source has the prints detected again; Undo puts those of before back
        std::shared_ptr<const KeptScan> prints;
        bool nothing = false; ///< #187: this scan is as before; the step is there for the others of its run
        std::optional<DetectRun> run; ///< with `prints`: the detection that was still to be done
    };
    struct ScanUndo {
        std::vector<ScanStep> undo, redo;
    };

    fk::ScanRecord* findScan(const std::string& id);
    const fk::ScanRecord* findScan(const std::string& id) const;
    fk::ItemRecord* findItemMut(const std::string& id, fk::ScanRecord** scan = nullptr);
    void touch(bool structural);
    void pushUndo(fk::ItemRecord& it);
    void addStep(const fk::ScanRecord& scan, const std::string& itemId, Snapshot before);
    /// While one of these exists, the undo steps of all prints are one step: Undo takes them back together,
    /// and Redo brings them back together (#148).
    class OneUndoStep {
      public:
        explicit OneUndoStep(AppController& app) : app_(app), outer_(app.undoGroup_) {
            if (!outer_) app_.undoGroup_ = ++app_.undoSeq_;
        }
        ~OneUndoStep() { app_.undoGroup_ = outer_; }
        OneUndoStep(const OneUndoStep&) = delete;
        OneUndoStep& operator=(const OneUndoStep&) = delete;

      private:
        AppController& app_;
        quint64 outer_;
    };
    /// Undo or redo of the item steps numbered `seq`: every print whose latest step has that number.
    void stepItems(quint64 seq, bool forward);
    /// Undo or redo of everything numbered `seq`: scans and prints.
    void stepAll(quint64 seq, bool forward);
    Snapshot snap(const fk::ItemRecord& it) const;
    void restore(fk::ItemRecord& it, const Snapshot& s);
    void rebuildModels();
    void refreshItemThumbs(const std::string& scanId);
    /// ST-U047-1: a library's cached print thumbnails follow an upright turn (or its undo) while the scan's
    /// preview is not in memory: the file's picture is turned, or dropped when it shows other boundaries.
    void followDiskItemThumbs(const fk::ScanRecord& s);
    /// `DetectStep::source`: the file's photo source was just chosen; prints that carry nothing of the user's
    /// then make way without a question.
    void startDetect(const std::string& scanId, std::shared_ptr<fk::Template> tmpl,
                     bool replaceManual = false, bool perspective = false,
                     DetectStep step = DetectStep::prints);
    /// F17 M6: every entry point that changes the project asks first; false (and a notice) when read-only.
    bool canEdit();
    // ---- F17 H2: identity-preserving re-detection ----
    struct DetectResult;
    struct PendingRedetect {
        std::shared_ptr<DetectResult> result;
        fk::RedetectOptions options;
        quint64 project = 0;
        std::vector<std::string> removedIds; ///< what the user is asked about
        fk::ItemDataSummary removedData;
        int found = 0;
        DetectStep step = DetectStep::prints;
    };
    std::map<std::string, PendingRedetect> pendingRedetect_;
    /// Applies a finished detection to the scan's prints (mergeRedetection) and updates scan and runtime.
    /// Not `DetectStep::prints`: it belongs to an undo step of the scan, so the prints get none.
    void applyDetection(const std::string& scanId, const DetectResult& res, const fk::RedetectOptions& o,
                        DetectStep step = DetectStep::prints);
    QString dataLossText(const fk::ItemDataSummary& d) const;
    /// F17 M12: names the prints of `itemIds` whose scan file is missing (an error notice); returns how many.
    /// What an export found out only while writing, told once for all its prints.
    void tellExportCanceled(size_t left); ///< the prints a cancel left without a file
    void tellExportNotes(const std::vector<ExportOutcome>& outcomes);
    int reportMissingScans(const std::vector<std::string>& itemIds);
    // ---- F17 H4: undo of a removed scan ----
    struct RemovedScan {
        KeptScan kept;
        size_t position = 0;
        quint64 project = 0;
        std::optional<DetectRun> run; ///< a detection that was running
        quint64 seq = 0;              ///< #189: its place among the undo steps
    };
    std::vector<RemovedScan> removedScans_;
    QElapsedTimer readOnlyNotice_;
    /// Opens a scan for display (proxy, thumbnails) on the detect lane. `priority`: the scan on screen 1,
    /// thumbnails only −1 (audit-perf #3); `forDisplay`: only the canvas wants it, so leaving the scan
    /// cancels it (thumbnails wanted too: kept, at low priority).
    /// The print as its full-print export will show it, from the preview (#153).
    QImage straightened(const fk::ScanRecord& s, const fk::ItemRecord& it, const ScanRuntime& r) const;
    QImage navigatorPicture(const fk::ScanRecord& s, const std::string& itemId, const ScanRuntime& r,
                            const QString& kind) const;
    /// Brings the shown picture up to date with the scan's glare switch and its image areas.
    void refreshGlare(const std::string& scanId);
    void showGlareChange(const std::string& scanId);
    QStringList libraryActsOn(const QString& scope) const;
    bool libraryShowsScans() const;
    QStringList scansOf(const QStringList& itemIds) const; ///< their files, in the project's order
    void setScanSelection(std::vector<std::string> scans, const QString& current);
    QStringList selectedScans() const; ///< scans view of the library: the selected ones the grid shows
    void loadPreview(const std::string& scanId, int priority = 0, bool forDisplay = true);
    struct OpenJob {
        int id = 0;
        bool forDisplay = true;
        bool superseded = false; ///< cancelled because another scan was shown
    };
    std::map<std::string, OpenJob> openJobs_;  ///< scan → its opening in flight
    std::map<std::string, int> detectJobs_;    ///< scan → its detection in flight
    std::map<const QObject*, int> detailJobs_; ///< requester → its full-resolution request in flight
    /// The scan on screen changed from `before`: its opening (display only) is cancelled, its jobs go back
    /// to normal priority, and the new scan's jobs go first.
    void reprioritiseOnScreen(const std::string& before);
    bool failFingerprintForTest_ = false;
    fk::ExportRequest baseExportRequest(const fk::ItemRecord& it, bool fullPrint,
                                        bool allowDepthReduction = false) const;
    /// FK-010: the core's plan of the real output of `it` with the current settings, worded for the UI.
    QVariantMap outputPlan(const fk::ItemRecord& it, bool fullPrint) const;
    QString statusOf(const fk::ItemRecord& it) const;
    /// Audit M1/H5: a final output of material with `srcBits` would be written with fewer bits.
    bool finalReducesDepth(int srcBits) const;
    void loadSettings();
    /// The user's stored value of a setting, in the type of `fallback` (its default).
    QVariant storedOrDefault(const QString& key, const QVariant& fallback) const;
    /// Audit M10: the project-level settings (export folder, formats, output parameters…) back to the user's
    /// own defaults, so that one project's values never carry over into the next or into a new project.
    void restoreProjectSettingDefaults();
    /// Audit M7: everything kept per open project (undo histories, previews, checks, offers…) forgotten in
    /// one place.
    void resetProjectRuntime();
    QString templatesDir() const;
    /// The file of the template `name` (made safe as a file name inside templatesDir()).
    QString templateFile(const QString& name) const;
    std::vector<std::string> resolveItems(const QStringList& ids) const;

    fk::Project project_;
    QString projectPath_;
    bool dirty_ = false, readOnly_ = false;
    std::string curScan_, curItem_;
    std::vector<std::string> selection_;
    /// #161: several scans selected in a list of scans; counts only while curScan_ is among them.
    std::vector<std::string> scanSelection_;
    std::map<std::string, ScanRuntime> rt_;
    std::map<std::string, UndoState> undo_;
    std::map<std::string, ScanUndo> scanUndo_;
    /// #176: a detection by command that just ended without a change (its undo step is gone).
    struct EndedRun {
        std::string scanId;
        quint64 seq = 0; ///< `undoSeq_` then: a step made since is what Undo means
        QElapsedTimer since;
    };
    static constexpr qint64 kUndoMeantForRunMs = 1000;
    EndedRun endedUnchanged_;
    /// #176: a detection that Undo has just stopped: one key press that arrives twice takes back only that
    static constexpr qint64 kUndoArrivedTwiceMs = 500;
    EndedRun stoppedByUndo_;
    std::map<std::string, double> edgeChange_; ///< UX-08: last composite preview's edge change (ΔE00)
    /// UX-08 (self-test): the mask the last composite preview and the last final output of a print were made
    /// with
    std::map<std::string, std::pair<fk::MaskParams, fk::MaskParams>> masksUsed_;
    void setMask(const std::string& itemId, const fk::MaskChoice& m, bool undoStep = true);
    std::map<std::string, std::pair<fk::MaskChoice, bool>> maskEditStart_; ///< UX-09: mask before a drag
    quint64 undoSeq_ = 0;
    quint64 undoGroup_ = 0; ///< the number shared by the steps of an action on several prints (OneUndoStep)
    // ---- ST-U049-3: undo of library data (rating, pick, colour label, text labels) ----
    struct LibraryMetaChange {
        std::string id; ///< a print or a scan
        fk::LibraryMeta before, after;
    };
    /// One key press, click or typed label: every entry it changed. Ordered with the prints' and the
    /// scans' steps by `seq` (one history); `workspace` is where it was made ("library" or "edit").
    struct LibraryStep {
        quint64 seq = 0;
        QString workspace;
        std::vector<LibraryMetaChange> changes;
    };
    std::vector<LibraryStep> libraryUndo_, libraryRedo_;
    void pushLibraryStep(std::vector<LibraryMetaChange> changes);
    /// The newest step of `steps` when Undo / Redo may take it now: it was made in the workspace shown, or
    /// it changed the current print or scan; else null.
    const LibraryStep* libraryStepFor(const std::vector<LibraryStep>& steps) const;
    /// Sets the step's entries to their data after it (`forward`) or before it; other library data
    /// (manual order, edit time and count) is left as it is now.
    void applyLibraryStep(const LibraryStep& step, bool forward);
    void afterScanRotation(const std::string& scanId);
    ScanStep stepOf(const fk::ScanRecord& scan, bool withPrints) const;
    /// #176: the step of a detection by command that changed nothing is no step.
    /// True when the current scan has lost its step with it.
    bool dropDetectStep(const std::string& scanId);
    /// The scan's last step changed nothing in it. The steps of its run go when that is so for all its scans.
    bool endStepWithoutChange(const std::string& scanId);
    /// #171: a new photo source whose detection was refused is taken back, without a step.
    void dropSourceStep(const std::string& scanId);
    void pushScanUndo(const fk::ScanRecord& scan, bool withPrints = false);
    void putPrintsBack(fk::ScanRecord& scan, const ScanStep& step);
    void restoreScan(fk::ScanRecord& scan, const ScanStep& step);
    void setGlareMarks(fk::ScanRecord& scan, fk::GlareMarks marks);
    void refreshScanColors(const std::string& onlyScan); ///< F12: untagged scans read again ("" = all)
    std::map<std::string, std::pair<fk::Shape, fk::Shape>> detected_; ///< itemId → detected outer/inner
    std::map<std::string, QImage> compositePreviews_;
    // ---- memory budget (FK-005, RFC-0014 §Memory budget) ----
    /// One byte budget over the caches that can be rebuilt: scan display proxies ("display:<scan>"), decoded
    /// strips of the full-resolution view ("source:<scan>"), composite previews ("composite:<item>"); counted
    /// but kept: thumbnails ("thumb:<scan>"), the canvas's images ("canvas"). On screen = pinned.
    fk::CacheLedger cache_;
    uint64_t defaultBudget_ = 0;
    uint64_t workToken_ = 0; ///< the jobs' reservation in the ledger
    // ---- display profile (FK-011) ----
    quint64 displayGen_ = 1;
    bool displayOverridden_ = false;
    void applyDisplayProfile(const DisplayProfileInfo& p);
    int pressureEvents_ = 0;
    /// Records an entry's current size and drops what no longer fits (least recently used first).
    void noteCache(const std::string& key, uint64_t bytes, bool kept = false);
    void noteScanImages(const std::string& scanId);
    void enforceCache();
    void dropCacheEntry(const std::string& key);
    void forgetScanCaches(const std::string& scanId);
    /// Working memory a job on this scan / print is expected to need (reserved before it starts).
    uint64_t scanWorkBytes(const fk::ScanRecord& s) const;
    uint64_t itemWorkBytes(const fk::ScanRecord& s, const fk::ItemRecord& it, bool graded) const;
    // ---- task safety (RFC-0010 §Task safety, FK-006) ----
    /// Generations: a background result is applied only if what it was computed from is still current.
    struct JobSnapshot {
        quint64 project = 0, scan = 0, item = 0, composite = 0;
        std::string scanId, itemId;
    };
    JobSnapshot snapshotFor(const std::string& scanId, const std::string& itemId) const;
    bool sameProject(const JobSnapshot& s) const { return s.project == projectGen_; }
    bool sameScan(const JobSnapshot& s) const;
    bool sameItem(const JobSnapshot& s) const;
    bool sameComposite(const JobSnapshot& s) const { return sameItem(s) && s.composite == compositeGen_; }
    /// An item's geometry, orientation or relinked file changed: newer generation, cached preview dropped.
    void invalidateItem(const std::string& itemId);
    quint64 projectGen_ = 1, compositeGen_ = 1;
    std::map<std::string, quint64> scanGen_, itemGen_;
    std::map<std::string, quint64> previewGen_; ///< item → item generation its cached composite preview shows
    std::map<std::string, int> previewJob_;     ///< item → in-flight composite preview job (coalescing)
    std::set<std::string> previewPending_;      ///< UX-09: asked again while one was in flight
    std::map<std::string, QVariantMap> relinkChecks_; ///< itemId → last content/geometry check
    /// New-alignment records offered by the last assessments, applied only when the user confirms them.
    std::map<QString, fk::Sidecar> pendingAlignments_;
    /// Profiles offered for interpreting graded files (FK-003), by SHA-256; the chosen one moves into the
    /// project.
    std::map<std::string, std::vector<uint8_t>> knownIcc_;
    QTimer* recoveryTimer_ = nullptr;
    // ---- library (UX-05, RFC-0018) ----
    QString libraryFolder_; ///< empty: a project file (or nothing) is open
    fk::LibraryManifest library_;
    fk::LockOwner lockOwner_;     ///< this app session (one token for its whole life)
    bool lockHeld_ = false;       ///< the open library's lock is ours
    fk::LibraryLock staleLock_;   ///< the abandoned lock the user is being asked about
    QTimer* lockTimer_ = nullptr; ///< heartbeat (kLibraryLockHeartbeatSeconds)
    /// Holds or gives up the library lock's heartbeat: the timer and, on macOS, the App Nap activity.
    bool takeOverEndedLock(const QString& folder, const fk::LibraryLock& seen);
    void setLockHeld(bool held);
    /// Releases our lock and forgets the open library (newProject does it before anything replaces it).
    void closeLibrary();
    /// Opens `folder`; `content` (a recovery snapshot) replaces the saved catalog, unsaved.
    bool openLibraryAt(const QString& folder, std::optional<fk::Project> content = std::nullopt);
    void refreshLibraryLock();
    /// U019: `cache/cover.jpg` from the cover print's thumbnail (rebuildable; only by the instance that
    /// writes).
    void writeLibraryCover();
    // ---- U020 ----
    LibraryGridModel* libraryGrid_ = nullptr;
    QVariantMap libraryView_;
    int previewDecodes_ = 0;
    void rebuildLibraryGrid();
    void loadLibraryView(); ///< the sort kept in library.json, the rest reset
    /// Thumbnails kept in the library's cache (`cache/thumbs`), named by what they show (the scan's content,
    /// the print's Outer and upright): stale ones are never used.
    QString thumbFile(const fk::ScanRecord& s, const fk::ItemRecord* it) const;
    void saveDiskThumbs(const std::string& scanId);
    /// Audit-perf #5: which cached thumbnails the open library has (one folder listing on the io lane);
    /// they are read when shown, on the image loader thread, never all at open on the UI thread.
    void indexDiskThumbs();
    DiskThumbIndex diskThumbs_;
    bool diskThumbsIndexed_ = false;
    bool openingLibrary_ = false;
    std::set<std::string> pendingThumbRequests_;    ///< asked for before the listing ended
    std::map<QString, QStringList> diskThumbFiles_; ///< id → its cached files (older ones are replaced)
    /// Recovery snapshots are keyed by the library id for a library (an imported library keeps the
    /// project's id, so the project and the library would share a key) and by the project id otherwise,
    /// plus a hash of the document's canonical path (audit H3: Save As copies, Finder copies and a library's
    /// Save As keep the id; keyed by id alone they overwrote and deleted each other's snapshots). An
    /// untitled project has no path: its key is the id alone.
    std::string recoveryKey() const;
    QString recoveryDir() const;
    QString recoveryFileFor(const std::string& key) const;
    /// Snapshots of versions before 1.0.0-rc.2 are named by the id alone: renamed once to the new key of
    /// the document they name (kept as they are when that name is taken).
    void migrateRecoverySnapshots();
    /// The snapshot this session last wrote or recovered: removed with the current one when the work is
    /// saved or discarded (the key changes on Save As).
    QString recoveryWritten_;
    /// Held while this app runs and named in its snapshots, so that another running copy does not offer them.
    std::unique_ptr<QLockFile> recoveryLive_;
    QString recoveryLiveName_;
    QString recoveryWriterName(); ///< takes the lock the first time
    bool writerStillRuns(const QString& writer) const;
    /// Audit-perf #10: snapshots are written on the io lane, in order; a discard waits for a write in
    /// flight and stops the ones not yet written.
    struct RecoveryWriter {
        std::mutex m;          ///< one write at a time; a discard waits for the write in flight
        quint64 written = 0;   ///< newest snapshot written
        quint64 discarded = 0; ///< snapshots up to this one are no longer wanted (saved, discarded)
    };
    std::shared_ptr<RecoveryWriter> recoveryWriter_;
    /// Writes snapshot `seq` unless a newer one was written or it was discarded meanwhile (any thread).
    static bool writeRecoveryFile(RecoveryWriter& w, quint64 seq, const QString& dir, const QString& file,
                                  const std::string& text);
    quint64 recoverySeq_ = 0;
    void recoveryWritten(const QString& file);
    /// The snapshot's text: a small header around fk::projectToJson (no second parse).
    static std::string recoveryText(const QString& projectPath, const QString& libraryFolder,
                                    const QString& writer, const std::string& name,
                                    const std::string& projectJson);
    // ---- audit-perf #6: the composite preview's inputs that do not depend on the mask ----
    struct CompositeInputs;
    std::map<std::string, std::shared_ptr<const CompositeInputs>> compositeInputs_; ///< current print only
    static std::string compositeInputKey(const fk::ScanRecord& s, const fk::ItemRecord& it,
                                         const fk::EditVersion& ev, const fk::Result<fk::Sidecar>& record,
                                         const fk::IccStore& icc);
    int compositeInputReuses_ = 0;
    bool fullCompositePreviewForTest_ = false;
    double lastCompositeSeconds_ = 0;
    /// Audit M11: what the library cards read from disk, per folder, until the next librariesChanged.
    struct LibraryCardDisk {
        bool exists = false;
        std::optional<fk::LibraryManifest> manifest;
        QString cover;
        bool inUse = false;
    };
    mutable std::map<QString, LibraryCardDisk> cardDisk_;
    mutable int cardDiskReads_ = 0;
    /// U034 the loupe's one full-resolution patch (display space of its picture) and its request count.
    QImage loupeImage_;
    int loupeGen_ = 0;
    const LibraryCardDisk& libraryCardDisk(const QString& folder) const;
    /// Emits librariesChanged after dropping the cards' disk reads (every emit goes through here).
    void notifyLibrariesChanged();
    /// Takes over a loaded project (open, restore, recover): runtime state, settings, previews.
    /// `lazy` (a library): previews are decoded when needed, thumbnails come from the library's cache.
    void adoptProject(fk::Project p, const QString& path, bool readOnly, bool dirty, bool lazy = false);
    void syncOutputSettings();
    JobRunner* jobs_;
    ScanListModel* scans_;
    ItemListModel* items_;
    QSettings* qs_;
    QVariantMap settings_;
    // ---- P3: what QML reads ----
    QVariantMap currentScanView_, currentItemView_, countsView_;
    mutable int currentItemBuilds_ = 0;
    void refreshCurrentViews();
    void refreshCounts();
};

} // namespace fkapp
