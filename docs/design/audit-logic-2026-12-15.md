# FrameKeeper application-logic audit

Repo: `/home/claude/polaroid-autocrop`, branch `main`. Read-only review: no build and no runs. Every finding comes from
reading the code. Line numbers are those of the tree as reviewed. "Suspected" means the code suggests the
problem, but it needs the stated check on a real machine before anyone calls it confirmed.

Severity: **high** = data loss, crash, hang or wrong output; **medium** = wrong state or misleading UI (or a
feature that cannot work); **low** = minor.

## Counts

| Severity | Count |
| --- | --- |
| High | 5 |
| Medium | 13 |
| Low | 13 |
| **Total** | **31** (4 of them marked suspected) |

---

## High

### H1 — "Detect again" from a scan's context menu replaces its prints without asking
- **Where:** `app/qml/Main.qml:75-78` (`cmd.detectAgain`), called from `app/qml/LeftRail.qml:175` with `row.scanId`.
- **Code:** the confirmation is shown only when `App.currentScan.itemCount > 0`, so the check reads the
  *current* scan's prints and ignores the scan being re-detected.
- **Steps:** import scan A (4 prints, edit boundaries, rate them in a library, relink a graded file). Import scan
  B where nothing is found (0 prints) and select B. Right-click A in the left rail and choose Detect again.
- **Expected:** the "Detect again?" confirmation appears.
- **Actual:** A is re-detected at once. Its items are cleared (`AppController.cpp:1979-1997`), along with their
  undo history, edits, relinks and library metadata (see H2). Undo cannot bring them back.
- **Fix:** look the scan up by id: `const s = App.scanInfo(scanId)` (or use `App.scans` model data) and confirm
  when *that* scan has prints. Better still, make `detectScan` itself refuse to replace prints unless a
  `confirmed` flag is passed.
- **Regression test:** a self-test check named "detect again on a non-current scan with prints asks first". Select
  a scan with 0 prints and call `cmd.detectAgain(otherScanId)` through `QMetaObject::invokeMethod(window_, …)`.
  Assert that `redetectConfirm` is open and the other scan's item ids are unchanged.

### H2 — Re-detection silently discards ratings, picks, labels, manual order, relinks and export history; the "Detect all" dialog says "this scan"
- **Where:** `AppController.cpp:1979-1997` (`s->items.clear()`, new `itemFromDetection` ids),
  `AppController.cpp:2168-2171` (`detectSelectedScans` runs over **all** scans), `Main.qml:449-470`
  (dialog text).
- **Steps:** in a library, rate prints, add colour labels and relink graded files. Then use Detect All with a
  template (LeftRail.qml:259) and confirm.
- **Expected:** at least the user is told that ratings, labels and relinks of every scan are lost. Ideally, prints
  that are still found keep their identity.
- **Actual:** the dialog says "Detected and edited boundaries **of this scan** will be replaced. Exported files
  stay on disk but lose their link…". Every scan is re-detected. Each `ItemRecord` is rebuilt with a new
  `itemId`, so `library` (rating/pick/colour/textLabels/manualOrder/addedAt/editCount), `edits[]` (relinks,
  confirmed transforms), `finalExport` and `composite.strokes` all disappear. The `exportRecords` stay, but they
  point to item ids that no longer exist. Graded files that carry the old ids in their XMP can no longer be
  relinked automatically.
- **Fix:** match new detections to old items (for example, the Outer IoU ≥ 0.8 or the centroid inside the old
  Outer) and keep `itemId`, `library`, `edits`, `finalExport`, `composite` and the label for matched items. For
  unmatched old items, list them in the confirmation. Fix the text for the "all" case. Rename
  `detectSelectedScans` to `detectAllScans` (or really use the selection).
- **Regression test:** a GoogleTest `Project.RedetectionKeepsTheIdentityOfPrintsThatAreStillFound` (if matching
  moves to core, e.g. `fk::mergeDetection(old, new)`), plus a self-test check "re-detect keeps rating and relink
  of a print found again".

### H3 — Recovery snapshots are keyed by project id only: copies of a project overwrite and delete each other's crash recovery
- **Where:** `AppController.cpp:771-773` (`recoveryFileFor(projectId)`), `934-936` (`recoveryKey`), `775-788`
  (`writeRecovery`), `790-793` (`discardCurrentRecovery`), `884-919` (`saveProjectAs` keeps
  `project_.projectId`). A library's "Save As project" also keeps the catalog's id, which equals the id of
  the original `.fkproj` it was imported from (library.cpp:823-824).
- **Steps:** open `A.fkproj` and Save As `B.fkproj` (same `projectId`). Edit B and kill the app. Restart and open
  A. The notice "Unsaved changes of this project … can be recovered" appears; it is really B's work. Edit A
  without recovering.
- **Expected:** B's snapshot survives until the user recovers or discards it.
- **Actual:** 3 s later, `writeRecovery` overwrites `recovery/<id>.fkrecovery` with A's state. Saving A deletes the
  file (`discardCurrentRecovery`). B's unsaved work is gone. The same happens with two instances that have A and
  B open: they overwrite one another's snapshot.
- **Fix:** key snapshots by `projectId + sha256(canonical project path)` (or by library id + folder for
  libraries). In `recoverySnapshots()`/`openProject`, compare the snapshot's `projectPath` with the opened path
  before you announce it. Optionally give Save As copies a fresh `projectId`: this is not required, and exports
  carry the id for relinking, so path-keying is the safer fix.
- **Regression test:** a self-test check "a Save As copy has its own recovery snapshot": create A, Save As B, make B
  dirty, `writeRecovery()`, open A, make it dirty, `writeRecovery()`. Assert that two `.fkrecovery` files exist
  and B's file still names B's path.

### H4 — "Remove from project" is a one-click hover button with no confirmation and no undo, and it works in read-only mode
- **Where:** `AppController.cpp:1815-1837` (`removeScan`, no `readOnly_` check, no undo entry),
  `LeftRail.qml:160-166` (hover × button), `LeftRail.qml:179`, `CanvasArea.qml:189`.
- **Steps:** hover a scan in the left rail and click the small × by mistake (24 px, next to the row).
- **Expected:** a confirmation that names the prints, edits and relinks that will be dropped, or an undo.
- **Actual:** the scan and all its prints, boundaries, relinks, ratings and labels leave the project at once.
  The only way back is to discard every unsaved change and reopen. If the user saves, the loss is permanent. In a
  read-only library, the project is still mutated and marked dirty.
- **Fix:** guard with `readOnly_`. Ask first when the scan has prints, edits or library metadata. Push the
  removed `ScanRecord` onto an undo stack (a project-level undo), or at least keep it for "Undo Remove".
- **Regression test:** a self-test check "removing a scan with prints asks first and is refused read-only":
  call `removeScan` with `readOnly_` set and assert that the scan count is unchanged and `dirty` is false.

### H5 — Synthetic-frame final output ignores the confirmed colour profile of the graded file and reduces depth silently
- **Where:** `AppController.cpp:4366-4433`, especially `4399` (`wo.icc = ei.icc;`) and `4402-4424` (manual
  `convertDepth`).
- **Steps:** relink a graded file that has no embedded ICC. When asked, choose "Profile of the export: Adobe RGB"
  (stored as `relinkTransform.iccSource/iccSha256`, project `iccProfiles`). Set Final mode = synthetic frame and
  export.
- **Expected:** the same interpretation as the real-frame path (`fk::gradedProfile(...)`, line 4325-4331): the
  output is tagged with (or converted from) the confirmed profile.
- **Actual:** `ei.icc` is empty, so the framed file is written **untagged**. Viewers read it as sRGB, so
  Adobe-RGB data shows desaturated or wrong. This breaks the AGENTS.md rule "ICC never silently assigned or
  dropped". Separately, with `finalBits = 8` or `finalFormat = jpg` and a 16-bit graded file, the buffer is
  converted to 8 bits with no consent check (`allowDepth` is never consulted on this path), which breaks
  "16-bit never silently becomes 8-bit".
- **Fix:** compute `prof = fk::gradedProfile(ei, w.ev.relinkTransform, *sc, scanIcc, iccStore)` and embed
  `prof->icc()` (or run the frame render through `OutputStage`, which handles consent and colour). Require
  `allowDepth`/a confirmation before reducing to 8 bits, and add it to `prepareFinal`'s actions.
- **Regression test:** a self-test check "synthetic final of a graded file without ICC carries the profile chosen
  at relink" (read back the output's ICC SHA). Add a core test if the frame writer moves into core:
  `Composite.SyntheticFrameKeepsTheGradedProfile`.

---

## Medium

### M1 — Real-frame final output uses the "graded file has lower depth" consent as the "write 8-bit output" consent
- **Where:** `AppController.cpp:133-151` (`relinkAdjust`: `adjust.allowDepthReduction = t.lowerDepth`),
  `4333`, `core/src/composite.cpp:330` (`op.allowDepthReduction = req.adjust.allowDepthReduction`),
  `core/src/output_stage.cpp:34`. `prepareFinal` (4210) skips relinks whose transform is set, so the dialog
  never offers the checkbox.
- **Steps (a):** 16-bit scan with a 16-bit graded file relinked by this version. Set Final format = JPEG (or
  final bits = 8) and Export Final.
- **Actual (a):** every print fails with "This export would reduce 16-bit data to 8-bit". The UI has no way to
  consent, so a JPEG/8-bit final can never be produced.
- **Steps (b):** relink an 8-bit graded file (the user accepts "lower bit depth" at relink) and set final bits = 8.
- **Actual (b):** the 16-bit scanned frame is written as 8 bits without the output-depth confirmation.
- **Fix:** keep two flags. `CompositeRequest.allowGradedLowerDepth` is the relink consent; a new
  `allowOutputDepthReduction` comes from the final dialog. `prepareFinal` asks `planComposite`-like code
  whether the output reduces depth and adds `reduce_output_depth` to `actions`.
- **Regression test:** GoogleTest `Composite.OutputDepthReductionNeedsItsOwnConsent` (a 16-bit scan with a 16-bit
  graded file and `write.bits=8`: `needs_confirmation` unless the output flag is set, whatever the graded flag
  says). Self-test: "final JPEG of 16-bit material asks and then succeeds".

### M2 — `writeFileAtomic` can replace a good project with a truncated one on network shares; its error detail is wrong
- **Where:** `core/src/project.cpp:63-88`.
- **Code:** the `fclose` result is ignored (line 70). `detail::syncFile(tmp)` reopens the file and its fsync
  result is ignored (76). The file is renamed over the target anyway. In the failure branch,
  `std::filesystem::remove(tmp, ec)` reuses `ec`, so the reported detail is the *success* message of `remove`
  (82-85).
- **Steps (suspected):** save a library or project on an SMB/NFS share whose write fails at close or flush (quota,
  disconnect). On those file systems a deferred write error often shows up only at `close()`.
- **Expected:** the save fails and the old file stays.
- **Actual:** the truncated temp is renamed over `catalog.fkproj`. The `.bak` holds the previous save, so the
  last save's changes are lost and the next open reports "damaged". If the rename itself fails, the toast reads
  "Cannot replace the file (The operation completed successfully.)".
- **Fix:** check `fclose` and propagate fsync errors (`syncFile` returns a Status). Optionally re-read the size of
  the temp before the rename. Use a second `std::error_code` for the cleanup.
- **Regression test:** GoogleTest `Project.AtomicWriteReportsTheRenameError`: make the target a directory, so the
  rename fails, and assert that the detail is not empty and is not the success text. The close or fsync failure
  can be tested with an injected sink hook (`FK_TEST_FAIL_CLOSE`).
- **To confirm:** write to a full SMB share.

### M3 — "Never overwrite" is a check-then-rename race in every sink
- **Where:** `core/src/tiff_sink.cpp:42-57` (`SinkBase::commit`: `exists()` then `rename()`),
  `core/src/image_file.cpp:571-575`, `core/src/export.cpp:51-64` (`nextFreeVersionPath` is also check-only).
  `std::filesystem::rename` replaces existing files on POSIX and on MSVC (`MOVEFILE_REPLACE_EXISTING`).
- **Steps:** two FrameKeeper instances, for example a library open read-only in the second, export the same print
  (or scans with the same file stem) into one export folder at the same time. Both pick `…_v003.tif`. The second
  rename overwrites the first file, whose SHA is already recorded in the first instance's project.
- **Fix:** commit with a no-replace primitive: `link(temp, final)` + `unlink(temp)` (POSIX; EEXIST → next version),
  `renameat2(RENAME_NOREPLACE)` on Linux, `renamex_np(RENAME_EXCL)` on macOS, `MoveFileExW` *without*
  `MOVEFILE_REPLACE_EXISTING` on Windows. On EEXIST, `exportRegion` retries the next free version.
- **Regression test:** GoogleTest `Export.CommitNeverReplacesAFileCreatedMeanwhile`: create the final path after
  `createSink()` and before `finish()`, then assert `Errc::exists` and that the planted file's bytes are unchanged.

### M4 — Windows paths over 260 characters fail in core (no long-path manifest, no `\\?\` prefix)
- **Where:** `core/src/image_file.cpp:32-39` (`_wfopen(p.wstring())`), `core/src/tiff_util.cpp:33`
  (`TIFFOpenW`), `app/packaging/windows/app.rc.in` (no `longPathAware` manifest). Temp names add 17 characters
  (`.fk-tmp-XXXXXXXX`).
- **Steps:** on Windows, keep scans in a deeply nested folder (OneDrive/Desktop/… with long Chinese names) whose
  export paths exceed `MAX_PATH`. Qt's dialog accepts the file because Qt handles long paths itself.
- **Actual:** detection shows "Cannot open file", and exports fail with "Cannot write file" even when the final
  name is under 260 characters, because the temp name is longer.
- **Fix:** embed an application manifest with `<longPathAware>true</longPathAware>` (Windows 10 1607+, needs the
  system policy) **and** prefix absolute paths with `\\?\` (or `\\?\UNC\`) in `openFile`/`openTiff`/`createSink`.
- **Regression test:** GoogleTest `TiffIO.WindowsLongPathsReadAndWrite` (`#ifdef _WIN32`): build a 300-character
  path under a TempDir and round-trip a TIFF.

### M5 — macOS: double-clicking a `.fkproj` in Finder does not open it
- **Where:** `app/src/main.cpp:171-179` handles only `argv`. `app/packaging/macos/Info.plist.in:23-29`
  declares the document type. No handler for `QEvent::FileOpen` exists in `app/src`.
- **Steps:** install the DMG and double-click a project in Finder, both with the app closed and with it open.
- **Expected:** the project opens, after the unsaved-changes prompt if needed.
- **Actual:** the app starts or comes to the front, but nothing opens. Finder delivers the file as an Apple Event
  (`QFileOpenEvent`), not as an argument.
- **Fix:** install an event filter on `QGuiApplication` that turns `QEvent::FileOpen` into
  `Q_EMIT controller.openRequested(path)`, which already goes through `win.replaceProject`. Also accept a
  `.fklibrary` folder.
- **Regression test:** a self-test check "a QFileOpenEvent asks to open the project": post a
  `QFileOpenEvent(path)` to qApp and assert that `replaceConfirm` opens or `projectPath` changes.

### M6 — Read-only mode is enforced in only some mutators
- **Where (no `readOnly_` check):** `setScanCount` 2157, `removeScan` 1815, `relocateMissing` 1839,
  `resetToDetected` 2460, `rotateUpright` 2507, `setReviewed` 2614, `setExcluded` 2622,
  `toggleExcludedSelection` 2629, `undo` 2313 / `redo` 2342 (they work on stacks recorded before a lock was taken
  over), `endMaskEdit` 2568, `applyRelink` 4110, the export/final `done` handlers (3569-3573, 4448-4466 write
  edits into the project), and `setSetting` 442-445 (a project-level key marks a read-only project dirty).
- **Steps:** open a library that another instance holds (read-only). Press X (exclude), mark reviewed, turn
  upright, relink a file, or change the export format.
- **Expected:** refused, or not offered.
- **Actual:** the in-memory project changes and `dirty` becomes true. The title shows "•". Quitting asks "Save the
  project before quitting?" and Save then fails with the read-only warning. The user can only Don't save, and the
  changes they believed applied are lost.
- **Fix:** one `bool AppController::canEdit()` guard at the top of every mutator, also inside `touch()` as a
  debug assert. Disable the controls in QML (`enabled: !App.readOnly`). Exports may still run but should not
  write into a read-only project; tell the user they were not recorded.
- **Regression test:** a self-test check "read-only: no edit marks the project dirty". Open a library whose lock
  another `LockOwner` holds, call each mutator, and assert `!dirty()` and an unchanged `projectToJson`.

### M7 — Per-project maps survive opening another project; reopening the same project brings back stale undo
- **Where:** `AppController.cpp:583-613` (`newProject`) clears `undo_` but not `scanUndo_` (hpp:423),
  `edgeChange_` (424), `masksUsed_` (427), `maskEditStart_` (429), `pendingAlignments_` (475) or `knownIcc_`.
- **Steps:** open P. Rotate scan S twice (rotation 0 → 1 → 2, unsaved). Open P again from Recent and choose Don't
  save. The saved rotation is 0. Press Undo.
- **Expected:** nothing to undo (`canUndo` false).
- **Actual:** `canUndo` is true and Undo sets S's rotation to 1 (the old stack's value). This is a change the
  user never made in this session, and it marks the project dirty. Stale `edgeChange_` also shows a "strong edge
  change" warning on the reopened print before any preview is computed.
- **Fix:** clear all of them in `newProject()`. Better, group per-project runtime state in one struct and reset
  it as a whole.
- **Regression test:** a self-test check "reopening a project starts with empty history": rotate, reopen, and
  assert `!canUndo()`.

### M8 — A missing or momentarily unreadable lock file is reported as "taken over" and the library turns read-only
- **Where:** `core/src/library.cpp:725-730` (`refreshLibraryLock`: any `!l.ours` → `conflict`), `674-692`
  (an absent or unparsable file gives `ours=false`), `AppController.cpp:1061-1074`.
- **Steps:** keep a library on a NAS or a synced folder. The share drops for a moment, antivirus holds the lock
  file during the 60 s heartbeat, or a sync tool removes or renames `library.lock`.
- **Expected:** a transient failure is retried. A lock that is *gone* is re-created exclusively. Read-only mode
  follows only when another token is in the file.
- **Actual:** the app says "Another FrameKeeper took over this library; it is read-only here now" and stops
  writing for the rest of the session (the timer stops). The only way back is to reopen, which loses unsaved work
  unless the user uses Save As.
- **Fix:** return distinct results: `not_ours` (a readable lock with another token) → conflict; `absent` → try
  `createExclusive` again; `unreadable` → keep the lock, warn, retry at the next beat.
- **Regression test:** GoogleTest `Library.ARemovedLockIsRecreatedByItsHolderNotReportedAsTakenOver` and
  `Library.AnUnreadableLockDoesNotEndOurOwnership`.

### M9 — Mixed path forms on Windows: duplicate imports, an empty folder filter, duplicate folder entries
- **Where:** `AppController.cpp:1764-1767` (duplicate check by string against Qt's `C:/…` form),
  `core/src/project.cpp:835` (`pathToUtf8(weakly_canonical(cand))` gives `C:\…`), `project.cpp:909` (relocated
  path, `C:/x\name`), `core/src/library.cpp:828-829` (migration `sources` in native form),
  `core/src/library_view.cpp:117-119` (folder filter by string), `AppController.cpp:1393-1410, 1420-1423`.
- **Steps (Windows):** (1) move a project together with its scans to another drive or folder. On open, scans
  resolve through `relPath` and get `C:\…` paths. Import the same scans again: they are added twice and detected
  again. (2) Import a project into a library. The Library folder list shows the scan folder twice (a backslash
  entry with 0 scans and a slash entry), and clicking the slash entry shows an empty grid, because the core
  compares `C:\x\scans` with `C:/x/scans`. (3) Suspected: MSVC's `weakly_canonical` on a mapped drive can return
  `\\server\share\…`, so the form changes after every relink by relPath.
- **Fix:** normalise every stored path in one place: core stores `generic_u8string()` with the drive letter
  upper-cased, or compares with `fs::path::compare` / `fs::equivalent`. Duplicate detection should also use
  `fs::equivalent` or the fingerprint.
- **Regression test:** GoogleTest `Project.ResolvedPathsUseOneFormOnEverySystem` (after `resolveScanPaths`,
  `s.path == generic form`) and `LibraryView.FolderFilterIgnoresSeparatorForm` (a scan at `C:\x\a.tif` with
  filter `C:/x` → listed; Windows only, or simulate with `\` in a path on Windows CI).

### M10 — Project settings carry over to the next project (export folder, formats, output parameters)
- **Where:** `AppController.cpp:583-594` (`newProject` reads `settings_`, which holds the previous project's
  values), `663-685` (`adoptProject` overwrites `exportFolder` only when the new project has one, line 672).
- **Steps:** open A, whose project stores `exportFolder = D:/A exports` and PNG. Open B, which stores no export
  folder.
- **Expected:** B exports to the user's default folder or to B's own.
- **Actual:** B exports into A's folder as PNG. After a restart, B exports elsewhere (the stored default). New
  projects also inherit A's `expectedCount`/`autoCount`/`safetyMargin`.
- **Fix:** at the start of `adoptProject`/`newProject`, reload the project-level keys from `qs_` (the user's
  defaults), then apply the project's values.
- **Regression test:** a self-test check "a project without an export folder does not use the previous
  project's".

### M11 — Synchronous file system work on the UI thread can freeze the app (suspected hang on network shares)
- **Where:** `libraryCards()` (`AppController.cpp:1237-1272`, run for each of 5 bindings at every
  `librariesChanged`: `HomePage.qml:51`, `LibraryRail.qml:57,59,88`) does `isDir`, reads the manifest and lock,
  and calls `processAlive` for up to 8 recent libraries. `relocateMissing` (1839-1854 → `project.cpp:883-917`)
  walks the chosen folder recursively once per missing scan and hashes candidates. `dropFiles` (4053-4076) reads
  the XMP of every dropped TIFF.
- **Steps:** have a recent library on a NAS that is offline. Open the home page or save: each card read waits for
  the SMB timeout, ×5×8. Relocate with a large folder (a whole drive) chosen: the UI freezes with no cancel.
- **Fix:** cache the card data and refresh it in an io job. Run relocation as a cancellable job with one
  directory walk (an index by size) for all missing scans. Read the XMP of dropped files in a job.
- **Regression test:** a self-test check "the home page does not read library files per binding" (count the
  `readLibraryManifest` calls per `librariesChanged` ≤ number of libraries). Self-test "relocate runs as a job"
  (`jobs.busy` during relocation).
- **To confirm:** unplug the NAS with the app on the home page.

### M12 — Exports skip prints silently, and results for prints replaced meanwhile vanish
- **Where:** `AppController.cpp:3468-3473` and `3597-3602` (`if (… s->missing) continue;` with no outcome),
  `3563-3574` (an `item(o.itemId)` that is gone → neither counted nor reported).
- **Steps:** select 6 prints, 2 of them on a missing scan, and export. Or re-detect a scan while its export job
  runs.
- **Expected:** "4 exported, 2 not exported: scan missing" (or the files are named as unrecorded).
- **Actual:** `exportFinished(folder, 4, 0)`, with no word about the 2. For replaced prints the files are written
  but neither recorded nor mentioned (`ok`/`failed` both unchanged).
- **Fix:** push an outcome with an error for skipped work. In `done`, report "written but not recorded (the print
  was replaced)" with the path.
- **Regression test:** a self-test check "export reports prints on missing scans".

### M13 — Windows system error texts are probably shown garbled in the Chinese UI (suspected)
- **Where:** `ec.message()` in error details: `project.cpp:85`, `tiff_sink.cpp:52`, `library.cpp:228, 455, 472,
  849`, `project.cpp:785`. They are shown with `QString::fromStdString` (UTF-8) in `errText`,
  `AppController.cpp:102-112`.
- **Code:** MSVC's `std::system_category().message()` uses `FormatMessageA`, which returns the ANSI code page
  (GBK on Chinese Windows).
- **Actual:** a save or export error such as "拒绝访问。" displays as mojibake.
- **Fix:** on Windows build the detail from `FormatMessageW(ec.value())` converted to UTF-8 (a core helper,
  `fk::systemErrorText(ec)`).
- **Regression test:** GoogleTest `Util.SystemErrorTextIsUtf8` (Windows: `systemErrorText(ERROR_ACCESS_DENIED)`
  must be valid UTF-8).
- **To confirm:** run on a zh-CN Windows: Save As into `C:\Windows\` and read the toast.

---

## Low

- **L1 — A preview load that finishes during detection reports the scan "ready" while it is still detecting.**
  `startDetect` sets "detecting" (1880) while a `loadPreview` is queued in the same lane. Its `done` sets
  `state = "ready"` (2130). The rail says ready, and an edit then makes the detection result outdated
  (1961-1970). Fix: `loadPreview`'s done keeps "detecting" when a detection is in flight (track the job id per
  scan). Test: self-test "state stays detecting until detection ends".
- **L2 — Turning a print upright does not refresh its thumbnails.** `rotateUpright` (2507-2514) does not call
  `refreshItemThumbs`, unlike `commitShape` (2415). The filmstrip, library cell and disk thumbnail (whose key
  includes the upright) keep the old orientation until the scan is read again. It also accepts `delta % 4 == 0`
  (an empty undo step). Test: self-test "upright turn changes the filmstrip thumbnail" (compare
  `thumbnail("item/<id>")` sizes).
- **L3 — Every Job object leaks.** `Jobs.cpp:57-72`: `job->ctx.progress` captures the `shared_ptr<Job>` that owns
  it, a reference cycle. Each request (one per pan or zoom for `requestDetail`) leaks a Job. Fix: capture a
  `weak_ptr` or a raw pointer guarded by the `finished` flag. Test: self-test memory scenario: `Job` count via a
  static counter after 1000 detail requests.
- **L4 — Command-line and file-association opens leave the Library workspace showing.** `main.cpp:172-179` calls
  `openProject` without setting `workspace = "edit"` (which `doReplace` does), so a double-clicked project opens
  behind the home page. `.fkproj` is matched case-sensitively (`X.FKPROJ` → "only TIFF scans"), and a
  `.fklibrary` argument is treated as a scan. Test: self-test "openProject from the command line shows Edit".
- **L5 — A history entry can be opened, edited and saved as a loose project, and rotation later deletes it.**
  `AppController.cpp:619-623` treats only `catalog.fkproj`/`library.json` as library files. Opening
  `X.fklibrary/backups/catalog-….fkproj` opens and saves it in place, and `rotateBackups` (library.cpp:244-246)
  deletes it once 10 newer entries exist. Fix: open files under `backups/` read-only, or offer "Restore this
  copy". Test: self-test "a history entry opens read-only".
- **L6 — Untranslated or English-only text in the Chinese UI.** "Operation cancelled"
  (`core/include/fk/common.hpp:111`) is missing from `app/i18n/zh_CN.json` and appears as "P03: Operation
  cancelled" after a cancelled export. Core details such as "no readable copy to restore", "a copy can be
  restored: …" and "writing the lock failed" are appended in English by `errText`. Test: extend the existing
  translation check to scan `makeError` literals, including `cancelledError()`.
- **L7 — Restoring a project's `.bak` ignores its schema.** `restoreBackup` (745, 755) loads `.bak` without a
  mode and adopts it read-write, even when the `.bak` was written by a newer major schema. Test: self-test
  "restoring a newer-schema backup opens read-only".
- **L8 — Backup names with a `-n` suffix sort before the plain name.** `library.cpp:209-211` sorts by file name
  descending, and `"…215803-2.fkproj" < "…215803.fkproj"` ('-' < '.'). Only reachable when the clock goes
  backwards (the interval check otherwise prevents two entries in one second), but then the newer entry is the
  first to be deleted. A clock set back also stops all history until it passes the last stamp (line 233,
  negative difference). Test: GoogleTest `Library.BackupsWithTheSameStampSortNewestFirst`.
- **L9 — "Don't save" deletes the recovery snapshot before the replacement has succeeded.**
  `Main.qml:534-537`: when the open or restore then fails (a damaged file, a held library), the old project stays
  open and dirty with no snapshot until the next edit. Fix: discard after `doReplace` returns true. Test:
  self-test "a failed open after Don't save keeps the snapshot".
- **L10 — A rebuilt manifest gets a new library id at every open until saved.** `library.cpp:511-518`. Recovery
  snapshots of the earlier session (keyed by the old random id) are no longer announced for that library. Fix:
  derive the id deterministically (from the catalog's projectId + folder) or write the rebuilt manifest at once
  when writable. Test: GoogleTest `Library.ARebuiltManifestKeepsItsIdAcrossOpens`.
- **L11 — Template names are used as paths unchecked.** `saveTemplate`/`deleteTemplate`/`detectScan`
  (4495-4524, 2146-2147) join the user's name directly: `a/b` fails with "Cannot write file", and `../x` writes or
  deletes outside the templates folder. Fix: pass the name through `libraryFolderName`-like sanitising. Test:
  self-test "template names with separators are saved inside the templates folder".
- **L12 — A macOS absolute path is root-relative on Windows.** `project.cpp:816`: `/Users/<name>/Pictures/a.tif`
  from a Mac project is checked on Windows as `C:\Users\<name>\Pictures\a.tif` (the current drive) before
  `relPath`. With synced folders this can pick a different file of the same name, which the fingerprint check
  then flags as "changed" instead of resolving the correct relative copy. Fix: on Windows skip absolute paths
  without a root name. Test: GoogleTest `Project.APosixAbsolutePathIsNotResolvedAgainstTheCurrentDrive` (Windows).
- **L13 — Suspected: App Nap can delay the 60 s heartbeat past the 3 min stale limit.** `lockTimer_`
  (AppController.cpp:276-278): a hidden macOS app has its timers coalesced. Another computer can then see the
  lock as stale and offer a takeover while this instance is alive (it becomes read-only at its next beat; unsaved
  work needs Save As). To confirm: hide the app for 10 min with a library open and inspect `heartbeatAt`. Fix:
  `NSProcessInfo beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep` while a library is held,
  or `QTimer::setTimerType(Qt::PreciseTimer)`.

---

## Checked and found sound (no finding)
- Job generations: detect, preview, composite and snap results check `projectGen_`/scan/item generations and the
  display profile before they apply. Export done handlers drop results from a replaced project.
- Lock takeover: a renewed or replaced lock is not taken over (`takeOverLibraryLock` compares token and
  heartbeat). Saving refreshes the lock first, so two instances cannot both save after a simultaneous takeover.
- Migration copy writes to a sibling temp folder, verifies the read-back and renames. The source is never written.
- Image-provider shutdown (T27) and quit order (thumb provider → engine → controller) are correct. The canvas's
  raw `this` capture in `requestDetail` is safe only because the canvas lives as long as the window.
- Relink rotation conventions match: `rotateSignature` and `rotateBox` both turn clockwise, and `t.rotate` is
  undone when compositing.
- All `tr()`/`qsTr()` literals in `app/src` and `app/qml` have zh_CN entries. All core `makeError` messages except
  "Operation cancelled" do.
- `relPath` with `\` from older Windows versions resolves on macOS/Linux, and Windows reads `/`.
