# CONTRACT — Desktop UI ↔ core

Contract version: **1** · RFC-0011 · Applies to `app/` (Qt Quick) and any future front end.

## 1. Boundary
- The UI calls only `fk::` public headers (API-SPEC-core.md). No geometry, colour, or file-format logic in
  QML or app C++ beyond formatting values for display.
- Pixels cross the boundary only as `fk::ImageBuffer`/`Proxy` handed to the canvas item (C++), never through QML properties or JSON.
- The UI owns threads only through `fk::JobQueue`; core calls never run on the UI thread except O(1) getters.

## 2. State model
- `AppController` holds one `fk::Project` (source of truth) and publishes read-only list models.
- Every mutation is a command: `setOuter(itemId, Shape)`, `setInner(…)`, `setUpright`, `setReviewed`,
  `setExcluded`, `reorder`, `detectScan(scanId, params)`, `exportItems(ids, ExportSettings)`, `relinkFiles(paths)`,
  `composite(itemId, settings)`, `undo/redo(itemId)`. Commands are validated by core; failures surface
  `{code, message}` (Errc names, API-SPEC §2) to a non-modal notification, or a modal confirmation when the
  code is `needs_confirmation`/`needs_review`.
- Generations: each async result carries `(itemId, purpose, generation)`; the UI applies it only if generation
  equals the latest requested for that key.
- Libraries (UX-05, RFC-0018, U018): `newLibrary(parent, name)`, `openLibrary(folder)`,
  `importProjectAsLibrary(project, parent, name)` (after `checkProjectImport`), `takeOverLibrary()` (only after
  `libraryLockStale` was answered), `setLibraryMeta(id, {rating, pick, colorLabel, textLabels, manualOrder})`.
  Creating, opening and importing replace the open project and go through the same unsaved-changes question as
  New/Open (FK-001). An open library is the project the app edits (`isLibrary`, `libraryFolder`); saving writes the
  catalog, the history and `library.json`; a library opened read-only (held by another instance, a later schema,
  an unwritable folder) refuses to save and offers Save As.
- Workspaces (U019): setting `workspace` = `library` (home page; default on a fresh start) or `edit`; editing
  single-key shortcuts act only in `edit`. Home page: `libraryCards` (property; reads `library.json` only),
  `refreshHome()`, `renameLibrary(folder, name)`, `forgetLibrary(folder)` (the folder stays).
- Library workspace (U020): `libraryGrid` (list model, display order), `libraryView` (show, sort, descending, filters,
  scanId, folder, mode, counts) and `setLibraryView(key, value)`; `librarySelect(id, extend, toggle)` shares the
  selection with Edit Photos; `libraryApply({rating, pick, colorLabel, textLabels})` acts on the selection;
  `libraryMove(id, where)`; `libraryInfo(id)`; cells call `libraryRequestThumb(scanId)` when created (only cells on
  screen exist); `previewDecodes()` for diagnostics.
- Memory (FK-005, RFC-0014 §Memory budget): every cached image the UI holds (scan proxy, decoded strips of the
  view, composite preview, thumbnails, canvas images) is counted in one byte budget; what is not on screen may
  be dropped at any time and is rebuilt from the files when shown again. Jobs pass their estimated working
  memory when started. `memoryReport()` returns the process and cache figures (diagnostics, self-test).

## 3. Item status (filmstrip badges) — derived, never stored separately
`detection: none|auto|template|manual` · `confidence: high|medium|low` · `reviewed` · `excluded` ·
`exported (latest edit version)` · `relinked` · `sizeAnomaly` · `iccAnomaly` · `composited` · `finalExported`.
Review state (W-12/W-12c, one wording everywhere: Edit panel, filmstrip tip, library info panel `Status`
row, grid cell tip, single view): `Reviewed` (a person's mark) › `Edited · not reviewed` (an outline edited by
hand, `detection: manual`) › `Accepted automatically` (high) › `Check recommended` / `Review required`. A boundary
put back on the detected one — a corner within half the field's last shown digit (0.05 px) is set to the
detected corner exactly — is not edited (W-6c). The library grid's rows carry `status` (`libraryInfo` too).

## 4. Canvas contract
- View transform: `scale` (screen px per scan px, device-independent), `offset`, and the whole-scan view rotation
  (UX-04, quarter turns `quarterTurnMatrix`, applied once before scale and offset). 100 % = one scan pixel per
  physical device pixel. `mapFromScan()`/`mapToScan()` are the only conversion functions; boundaries, hits,
  edits and exports stay in scan coordinates.
- Resolution state: `Preview` when scale × device pixel ratio ≤ 1/proxy.scale × 1.05 (device pixels per scan
  pixel; on a 2× display the proxy is not enough at 100 %), else `Full` once all visible tiles are loaded (`Full…`
  while loading). Badge text exactly `Preview` / `Full` / `Full…`.
- Overlays are drawn from `fk::Shape` values; colours: Outer `#3D8BFF` solid, Inner `#F2C744` solid with inward
  corner ticks (so Outer and Inner differ by shape, not only colour), manual `#FF8A3D` dashed, low confidence
  `#FF4D4D` dash-dot + warning icon, relinked `#38C172` solid + link icon.
- Boundary edits (UX-03): handles drag through `fk::editShape` only (preview = committed value); one complete
  drag = one `commitShape` = one undo step; an unchanged shape adds no step; an interrupted drag (focus lost,
  Esc, tool or selection change) commits nothing. The edited boundary is always shown (`editTarget`).

## 5. Errors shown to users
Messages come from core `Error.message` (English) mapped through the translation table `app/i18n` by `Errc`.
Raw `detail` goes to logs only.

## 6. Versioning
Breaking changes bump the contract version; additions do not. Each change: this file + API-SPEC + RFC in one commit; a QML test pinning the model role names is not built (planned); the self-test reads the roles it uses.
