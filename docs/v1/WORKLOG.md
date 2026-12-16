# v1.0 worklog

Every effective step of the v1.0 work, in time order (UX-12). One entry per step: time (America/Chicago),
requirement IDs, change or decision, files, commit, commands/tests, actual result, failures and blockers.
Entries are written when the step happens, never afterwards; a step that failed stays recorded as failed.
No secrets, no private pixels, no private paths beyond "owner's scan <name>".

Status words: done · failed · blocked · not started · hypothesis (not yet verified) · confirmed.

---

## 2026-10-30

### 14:38 — Stage A start
- Req: all (plan), UX-12
- Input: `FrameKeeper_v1.0 需求文档` (26 items: UX-01…UX-12, FK-001…FK-014), `framekeeper测试.docx` (9 feedback
  groups, 24 images), owner's plan review (conditional approval, 12 required changes).
- Decision: Stage A may start now (version registration, reproduction, failing regression tests, feature freeze,
  RFCs). Implementation touching save semantics, library migration, relink matching and default output behaviour
  waits for the revised plan's approval.
- Branch `v1/stage-a` created from `origin/release/v0.5.0` (65e209a). Reason: it carries the CI fix for the
  retired macos-14 images (without it no macOS job can run). PR #2 itself (0.5.0) is still unmerged; whether
  0.5.0 is published is decided separately (review, D1).
- Result: done.

### 14:40–14:44 — Reproduction of reported problems (Linux, offscreen app, owner's real scans)
- Req: UX-07, UX-02, UX-01, UX-04 (evidence for Stage A)
- Change: `FrameKeeper --self-test <dir> --scan <tif> --scenario relink|count|upright` (app/src/SelfTest.cpp,
  main.cpp): drives the real controllers through the reported flows and records observations (not assertions)
  in `scenario-<name>.json`. Test tooling only; no product behaviour changed.
- Build: local, branch v1/stage-a (uncommitted at the time), version 0.5.0.
- Results (status in brackets):
  - Fig 14 relink [confirmed]: on owner's scan polaroid_92 (1200 DPI, 8-bit, Adobe RGB): exported P01 then
    - R1 unchanged export (XMP + sidecar): matched by XMP, ok.
    - R2 same pixels re-written without XMP, renamed `graded_in_editor.tif`, no sidecar: "No matching print (no
      FrameKeeper metadata, sidecar or file name)." — the message of Fig 14; the dialog offers no way to pick the
      target print (checkbox disabled).
    - R3 export name in another folder, no XMP: matched by file name, ok.
    - R4 name with editor suffix `_1`, no XMP: no match.
    - R5 JPEG with the export name, no XMP: matched by file name, ok.
    - R6 project never saved, app restarted, scan imported again, unchanged export (XMP and sidecar beside it):
      matched by file name but "The export sidecar (.fk.json) is missing; geometry unknown." — the IDs in XMP and
      sidecar belong to the lost session, so neither is used.
    - Source: `findMatch` (core/src/project.cpp ~739) resolves only by item UUID (XMP/sidecar) or by the exact
      `<scan>_Pnn_EDIT_vNNN` name; `relinkFiles` (app/src/AppController.cpp ~1590) has no target-first path.
  - Fig 14 empty file name in the dialog row [not reproduced on Linux]: the name is shown (snapshot R2-dialog).
    Hypothesis: Windows-specific; needs the owner's installed build and file. Stays open.
  - Fig 5 white edge in "image only" export [confirmed]: polaroid_92 (the lake photo of Fig 5), pixel-crop and
    straighten exports both keep frame white: top ≈ 9–10 px, right ≈ 6–8 px, left ≈ 4–5 px, bottom ≈ 6–10 px
    (1200 DPI ⇒ 0.1–0.2 mm), measured on mean RGB profiles over the central 60 % of each side. Straightening does
    not remove it, so the inner quad itself lies outside the image window (not only the axis-aligned crop). The
    cream reagent band at the bottom lies inside the image window (open question: part of the picture).
  - Fig 1 stale count warning [confirmed]: detect with default 4 → warning `count_mismatch: found 1, expected 4`;
    setting the count to 1 keeps the warning (warnings are computed only at detection; the scan keeps
    expectedCount from import time).
  - Fig 6 rotate "does nothing" [confirmed]: `rotateUpright` changes the export orientation only (rail shows 90°);
    canvas pixels unchanged.
  - Fig 4 outer on the shadow band [confirmed on a comparable scan]: owner's img20260702_0005 (800 DPI 4-up,
    white frames on white lid): the outer line lies ≈ 25–28 px (≈ 0.8–0.9 mm) outside the paper surface, on the
    bright edge band. The Fig 4 scan itself (img20260702.tif, 679 MB) is not available here [blocked].

### 14:45 — Owner's unit-based authorisation
- Decision (owner): complete all 26 items autonomously, unit by unit: branch → PR → CI + PR test packages →
  merge when conditions are met → unique tag → GitHub pre-release → update unit list and worklog → next unit.
  Ask only for requirement conflicts, removal/downgrade, incompatible data changes, destructive operations, new
  permissions/costs, unconfirmed major product decisions. No bypassing of repository protection or approvals.
- Plan: v0.5.0 (PR #2) is the frozen baseline; units start at v0.6.0-alpha.1.

### 14:46 — v0.5.0 baseline notes (PR #2)
- Req: D1 (review), FK-014
- Change: docs/release-notes/v0.5.0.md lists the issues found in the owner's testing (EN + ZH). Commit 492de9e on
  `release/v0.5.0`, pushed. PR #2 checks on 492de9e: all success (CI core/app ×3 platforms, release packaging ×2).
- Result: done.

### 14:50 — Merge PR #2 → v0.5.0 frozen baseline
- Merged PR #2 via the GitHub API (owner's unit authorisation): merge commit `ce93e057a0e60485075d41bbac912b59919f48db`.
- Release workflow dispatched on main (run 41119771659, old release.yml: creates a draft, published afterwards as a
  pre-release). Result: pending at the time of writing.

### 14:50–15:05 — U001 implementation (branch `unit/U001-foundation`, based on 492de9e, to be rebased on ce93e05)
- Req: UX-12, FK-013, FK-014 (+ evidence for all)
- Build provenance: VERSION accepts SemVer pre-release (`0.6.0-alpha.1`); CMake splits numeric/pre-release, embeds
  `FK_GIT_SHA` (git rev-parse, `-dirty` when local changes) and `FK_BUILD_ID` (CI run.attempt or "local") into
  `fk/product_info.hpp`; `fk::buildCommit()/buildId()/buildInfoLine()`; About dialog (selectable text), `--version`,
  self-test reports, Info.plist (FKVersion/FKCommit/FKBuild), Windows VERSIONINFO comment. CMake re-runs when VERSION
  changes. Files: cmake/ProductInfo.cmake, CMakeLists.txt, core/include/fk/{product_info.hpp.in,version.hpp},
  core/src/version.cpp, app/CMakeLists.txt, app/packaging/{macos/Info.plist.in,windows/app.rc.in},
  app/src/{AppController,main,SelfTest}.*, app/qml/AboutDialog.qml, zh_CN (+2 strings).
- Release pipeline: release.yml builds PR test packages from the PR head SHA, passes FK_GIT_SHA/FK_BUILD_ID, writes
  BUILDINFO.txt into DMG/app/stage (tools/release/buildinfo.sh), checks the packaged app's self-test report against
  VERSION and the source SHA (tools/release/check-report.py), uploads per-platform SHA256SUMS; publish job (manual
  run with publish) creates tag v<VERSION> + release (pre-release when VERSION has a suffix), refuses existing
  tags/releases, appends commit/build/compare link/SHA-256 to the notes, downloads the published files and verifies
  checksums and the tag commit. The tag-push trigger was removed (single release path).
  - Mistake on the way: a first scripted edit matched the indented `publish:` input instead of the job and
    truncated release.yml; restored from git and re-applied with an exact anchor (verified: 269 lines, jobs
    macos/windows/publish).
- Known-issue tests: tests/core/test_known_issues.cpp (FK-004, FK-007, FK-008), registered one ctest each with
  WILL_FAIL, label `known-issue`. Verified each fails for the stated reason (`bin/test_known_issues`: FK004 XMP still
  contains dc:creator; FK007 replaced file accepted; FK008 error text has no ".bak"). App self-test `known()` checks
  (status reproduced / NOT_REPRODUCED → run fails): UX-01 stale warning; UX-07 renamed/no XMP, `_1` suffix, new
  session; FK-010 16→8-bit claims bit-identical; FK-002 180° graded file composited unrotated (content check
  suggested 180°, final ≠ unrotated print, "row 75 differs"); scenario `miniswhite`: FK-011 preview mean 15.8 vs
  full 239.2 on an fkfixture MinIsWhite 16-bit scan. Local run (Linux, synthetic scan): self-test passed, all 7
  app known issues "reproduced". CI app job runs the miniswhite scenario too.
- Observation (source, to handle in U004): the window drop handler imports any dropped TIFF whose name lacks
  `_edit_v` as a new scan, so a renamed graded TIFF dropped on the window becomes a scan instead of a relink.
- Docs: docs/v1/{PLAN,UNITS,TRACEABILITY,BASELINE,FEATURE-FREEZE,PROCESS-CHECKLIST,FORMAT-MATRIX,REAL-SCAN-GT,
  USER-GUIDE.zh-CN}.md; docs/release-notes/v0.6.0-alpha.1.md. docs/reference-audit.md row ids renamed FK-nnn → SL-nnn
  (374 occurrences) so they cannot be confused with the requirement tickets FK-001…FK-014.
- Checks: check-docs, check-repo, check-licenses, check-no-network, check-i18n (480 strings), check-format: ok.

### 15:08 — U001 PR
- PR #3 opened (`unit/U001-foundation`, head 7a97934 after rebase on ce93e05). Checks running.

### 15:10 — v0.5.0 baseline release
- Release run 41119771659 (old workflow) succeeded: macOS universal DMG 64 418 114 B, Windows portable ZIP
  59 085 479 B, Setup.exe 48 012 621 B, SHA256SUMS. It created a **draft** v0.5.0 (target ce93e05).
- Publishing it from this session failed: `PATCH /releases/429444571` → HTTP 403 "Creating, editing, or deleting
  releases is not permitted for this session type." [blocked → owner]. Not worked around; the owner was asked to
  publish the draft as a pre-release. From U001 on, the release workflow (Actions token) creates published
  pre-releases itself, which is the pipeline the owner authorised.

### 15:00–15:18 — U002 task safety (branch `unit/U002-task-safety`, on top of U001)
- Req: FK-006 (part 1); related UX-07, UX-09, FK-005
- Change: Jobs: states queued/running/succeeded/failed/cancelled/outdated, `JobContext::fail`, `done` returns
  `JobDone{applied|outdated|failed, message}`, late progress never reopens a finished job, test delay hook,
  `finalState(id)`. AppController: `JobSnapshot` generations (project/scan/item/composite), `invalidateItem` replaces
  the scattered preview erasures and is also called by upright rotation and scan removal; all nine completion
  handlers check freshness (table in RFC-0010 §Task safety); composite previews coalesce per print; mask settings bump
  the composite generation. LeftRail job list shows every state and failure messages. tools/check-i18n.py now joins
  adjacent C++ string literals (it missed a split `tr()` string). 6 new zh strings.
- Tests: self-test TS1–TS4 (Linux local): all pass; existing self-test checks and the 7 known issues unchanged.
  Mutation run with both freshness checks disabled (`false &&`): TS1 FAIL "job succeeded, preview stored 1", TS2
  FAIL "job succeeded, corner x 260.589 (edited to 263.589)" — the old behaviour silently replaced the user's edit.
  Code restored (no MUTATION markers left; verified by grep).
- Docs: RFC-0010 §Task safety, release notes v0.6.0-alpha.2, USER-GUIDE §8, UNITS, TRACEABILITY.

### 15:20–15:45 — U001 merge/release, U002 PR, U003
- PR #3 (U001) checks all green incl. packaging and the packaged-app version/commit check (release run 41120596615,
  artifacts windows 105.9 MB, macos 60.0 MB). Merged → `3c009f881254fd3494861e63f2a1a636640245fe`.
- Release run 41122756426 (publish, main 3c009f8): Windows packaging ok; macOS failed at `hdiutil: create failed -
  Resource busy` (known intermittent runner problem) [failed]. Re-ran the failed jobs on the same commit (no new
  tag elsewhere). Added an hdiutil retry to tools/release/package-macos.sh on the U002 branch (484555e), trap T19.
- U002 rebased on main, PR #4 opened.
- U003 (branch `unit/U003-export-records`): export records in the project. Decision: no schema bump — a top-level
  `exportRecords` key in fk.project/1 is preserved verbatim by every earlier version (unknown top-level keys), so the
  change is backward and forward compatible and needs no migration copy (UNITS U003 updated, RFC-0009 §Export
  records). Core: sidecar JSON helpers shared by files and records, `findExportRecord`, `exportRecordFor`,
  `importSidecarRecords` (on open). App: export writes the record (sidecar file only with the new `writeSidecar`
  setting, default off), composite preview and final export read the record, relink message for a missing record,
  Settings checkbox, export dialog text; 6 zh strings.
- Tests: core `ExportRecords.*` ×4 pass; full core suite 144/144 (incl. 3 known-issue WILL_FAIL); app self-test 33
  checks pass incl. 4 new U003 checks; 7 known issues still reproduced (UX-07 "new session" message changed to the
  missing-record text — still reproduced, unsaved project).

### 15:45–16:20 — releases, PR #4/#5, process change, U004
- v0.6.0-alpha.1: release run 41122756426 re-run succeeded; tag `v0.6.0-alpha.1` → `3c009f8`, pre-release with DMG,
  Setup.exe, portable zip, SHA256SUMS, BUILDINFO ×2; publish job verified the SHA-256 sums. v0.5.0 draft was published
  as a pre-release by the owner (tag → `ce93e05`).
- PR #4 (U002) all checks green incl. test packages on head `484555e`. Merging it through the API was refused by this
  session's permission check (PR #2/#3 had worked); not retried by other means (authorisation forbids bypassing access
  limits) — asked the owner, who merged it → `7413e55`.
- Release run 41128749850 (v0.6.0-alpha.2) dispatched, then **cancelled before publishing** after the owner's change
  at 16:13: *no release per Unit; keep the other steps; package and release once all tasks are done.* No tag or
  release was created for alpha.2. PLAN §4, UNITS, TRACEABILITY and the unit notes updated accordingly; VERSION keeps
  increasing per Unit for traceable PR test packages.
- U003 rebased onto `7413e55` (→ `cd2b1a3`), pushed, PR #5 opened; checks green so far (docs, core ×3, app ×3).
- U004 (branch `unit/U004-relink-evidence`), UX-07 main part — relink v2 (RFC-0006 §Relink v2, rewritten to match):
  - Core (`core/src/relink_assess.cpp`): `describeGradedFile`; `assessRelink` scores per print × export version
    (hash +10, IDs ±3 (+1 version), name ±1 (+0.5 version), content +2…+4 / −2 below 0.50), marks conflicts, decides
    unique / ambiguous / none (unique needs hash, IDs/name + content, or target + content; no uncontradicted
    competitor); target restricts to that print and adds a new-alignment option when none of its exports matches;
    `alignmentGeometry` (exact size → closer aspect → picture), `signatureOfExport` (box-filtered sampling of the
    preview through the export geometry incl. upright), `alignmentRecord` (`origin: "manual_alignment"`, next version,
    no export date). Sidecar JSON writes `origin` only for manual alignments. Editor suffix `_n` stripped.
  - Design refinements, recorded in RFC/UNITS: aspect tolerance for a new alignment 0.5 % (the compositing scale
    tolerance) instead of the draft's ±2 % — anything wider could only be placed by stretching; shape chosen by exact
    size, then aspect, then picture (a first version always used the straightened shape and scored 74–75 % against a
    pixel-crop export of a tilted print [failed] — found by the self-test, fixed).
  - App: `relinkFiles(urls, target, update)`, `relinkTargets`, `dropFiles` (graded TIFFs by our IDs/export name go
    to relink, other TIFFs import), `applyRelink` (new alignment adds the record + edit version; skipped if the print
    changed since the check); dialog with candidates, evidence ✓/✗, "Assign to …" re-check; Return tab "Relink to
    this print…"; relink commands enabled whenever prints exist. 31 zh strings.
  - Tests: core `RelinkV2.*` ×12 pass; full core suite 157/157. App self-test (Linux, fkfixture scan): all pass; the 3
    UX-07 known issues became regular checks (9 checks) incl. "new session: unchanged export through a new alignment
    is bit-exact"; remaining known issues UX-01, FK-010, FK-002 (+FK-011 scenario) still reproduced. Relink scenario:
    R1 unique (hash), R2 ambiguous with 1 candidate, R3/R4 unique (name + picture), R6/R6b none (choose the print).

### 16:15–16:35 — PR #5 merged, PR #6, U004 fix, U005
- Owner merged PR #5 (U003). PR #6 (U004) opened against main (stacked on U003); all checks green on `76428d0`.
- Owner asked whether a PR can be merged once all checks pass: yes — docs/repo, core ×3, app ×3 and both test
  packages green ("Publish release" is skipped on PRs by design).
- U004 real-scan run (owner's scans, Linux, offscreen): all relink v2 checks pass on polaroid_92 (1200 dpi) and
  img20260702_0005 (800 dpi 4-up). Found: on polaroid_92 the new alignment chose the straightened shape for an
  unchanged pixel-crop export because both shapes had the same size [failed: composite resampled, "row 259
  differs"]. Fix `76428d0` on the U004 branch: the pixel crop wins a size tie → re-run bit-exact [passed].
- The same runs flagged two known-issue checks as "no longer reproduces" although their precondition was not met
  (8-bit scans for the 16-bit FK-010 issue; no count warning for UX-01). Not a fix — the checks now record
  "not applicable" (U005).
- U005 (branch `unit/U005-relink-transform`), FK-002: `checkEdited` limits turns by size, the picture decides only
  when unambiguous (pass + lead ≥ 0.15), otherwise `choose_rotation`; ticking confirms turn/scale/lower depth, stored
  as `edits[].relinked.transform`; preview and output use it as stored (root cause of FK-002:
  `sizeMatches ? 0 : suggestedRotate` ignored a 180° turn of a same-size file). Relink dialog "Orientation" combo;
  rail shows the stored turn; final dialog asks only for relinks of earlier versions. Dialog combo selection now
  follows the model (U004 snapshot showed "Choose the print…" on a unique row) [U004 bug, fixed here].
- Tests: core `RelinkTransform.*` ×3, full core suite 160/160. Self-test (fixture): all pass; FK-002 known issue →
  5 checks (turn found + confirmation required, stored, final bit-exact with the full print, kept after
  save/reopen, still bit-exact). Real scans: polaroid_92 47 PASS / UX-01 known / FK-010 n/a; img20260702_0005 all
  pass, UX-01 and FK-010 n/a. Relink scenario R7 (turned 180°) snapshot checked.

### 16:35–16:50 — PR #6/#7 merged, U006
- Owner merged PR #6 (U004) and PR #7 (U005).
- U006 (branch `unit/U006-missing-icc`), FK-003. Root cause: `req.editedIcc = ei.icc` — a graded file without a
  profile was composited as if in the scan's colour space; an unreadable profile failed only at output. Core:
  `checkEdited` sets `iccInvalid`; `iccChoicesFor` (export profile only by SHA-256 among scan/built-ins/stored,
  then scan, sRGB, Adobe RGB, deduplicated); `gradedProfile` (confirmed → stored bytes; usable embedded; untagged
  export → none; earlier-version relink → identified export profile; else error); project top-level `iccProfiles`
  (base64, SHA-256 verified on load); `base64Encode/Decode` in util. App: relink rows carry the choices (export
  profile pre-selected only for a missing, identified profile), `loadIccProfile` for .icc/.icm files,
  `applyRelink` refuses an unconfirmed profile and stores the choice + bytes; composite preview and final output
  use `gradedProfile`. Dialog "No colour profile; read the colours as" + "Profile file…". tools/check-i18n.py now
  joins adjacent literals in core `makeError` messages too (a split message was reported half).
- Tests: core `GradedProfile.*` ×3 — Adobe RGB scan → sRGB export → profile dropped: confirmed interpretation mean
  error 0.0000 vs 0.0096 when assumed to be the scan's space (first draft of the test used saturated colours that
  sRGB clips: 0.024 [failed] — test changed to in-gamut colours, which is what the claim is about); frame unchanged.
  Core suite 163/163. Self-test (fixture, sRGB scan, export converted to Adobe RGB, profile dropped): 4 FK-003 checks
  pass, final vs full print mean difference 0.00000; all other checks pass.

### 16:50–17:10 — PR #8 merged, U007
- Owner merged PR #8 (U006).
- U007 (branch `unit/U007-source-identity`), FK-007. Root cause: `resolveScanPaths` trusted any file at the recorded
  path; output jobs never checked the scan; a relinked graded file was read without comparing its hash. Core:
  `fingerprintFile(path, full, cancel)`, `FileStamp`/`fileStamp`, `verifyFileIdentity` (size → first/last MiB →
  whole file), `verifyScans`, runtime `ScanRecord::changed/changeReason` (size compared on load without reading),
  `relocateScans` also for changed scans, `recheckGraded` (size, picture at the confirmed turn, embedded profile —
  recorded from now on, `gradedIccRecorded`). App: detection job hashes the whole file at import and verifies an
  already detected scan first; preview job verifies (and adds the whole-file hash to older projects); `ScanGuard` in
  the image-area, full-print and final jobs verifies before reading and compares stamps after (output removed when
  the file changed meanwhile); graded file hashed + stamped in final and preview, re-graded files used with the new
  hash recorded and a notice, others refused with the reason; "changed" state in the scan list, canvas, Relocate.
- Known issue `KnownIssue.FK007_ReplacedScanAtSamePathIsNotTrusted` moved into `SourceIdentity.*` (WILL_FAIL list
  updated). First version of the self-test refusal checks would also have passed if the export had failed for another
  reason (a tampered LZW file may not decode) — the checks now also require the user-visible reason [tightened].
- Tests: core `SourceIdentity.*` ×5 pass; core suite 167/167. Self-test (fixture, on a copy of the scan): all pass incl.
  6 FK-007 checks; the original scan file is never modified.

### 17:10–17:25 — PR #9 green, U008
- PR #9 (U007): all checks green incl. both test packages; waiting for the owner's merge.
- U008 (branch `unit/U008-data-protection`), FK-001 + FK-008; RFC-0017 (save semantics; manual save stays).
  Root causes: only the window's close asked about unsaved changes (New/Open/drop replaced the project directly);
  `saveProjectAs` changed the project path before saving, so a failed Save As left a wrong path; a damaged project
  only reported "damaged"; every save copied the previous file to `.bak`, so saving over a damaged file would
  replace a good backup with it.
  - Core: `usableBackup`, `setAsideDamaged`, loadProject error detail names the backup, save rotates the backup only
    when the previous file reads, `settings.output`.
  - App: `replaceInfo`, `adoptProject`, `restoreBackup`, recovery snapshots (`recovery/<projectId>.fkrecovery`,
    written ~3 s after a change while unsaved, removed after save or "Don't save", listed at start and in File ▸
    Recover Unsaved Work…), Save As restores path/name/read-only on failure, dropped projects go to QML via
    `openRequested`, `JobRunner::activeCount`.
  - QML: one question (Save / Don't save / Cancel; Continue / Cancel with running tasks) for New, Open, recent,
    drop, restore, recover and Quit; damaged-project and recovery dialogs.
- Tests: core `DataProtection.*` ×5 (incl. the former `KnownIssue.FK008`, WILL_FAIL list now only FK-004); core
  suite 171 pass. Self-test (fixture): 11 FK-001/FK-008 checks pass, all others pass. Read-only/disk-full simulated by
  an unwritable path (the container runs as root, so permission-based read-only cannot be simulated reliably).

### 17:25–17:40 — PR #10 green, U009
- PR #10 (U008): all checks green incl. test packages; waiting for the owner's merge (after #9).
- U009 (branch `unit/U009-privacy`), FK-004. Root cause: `buildXmp` copied `dc:creator` from the source XMP for every
  preset; `applyPrivacy` cleared only the TIFF Artist/HostComputer. Fix: the filtered `MetadataSet` carries its
  preset and `buildXmp` copies the creator only when identity is kept; `writtenMetadata(filtered, TagChannel)` states
  per channel what an output carries (DNG Make/Model are FrameKeeper's own — found by the read-back test, which first
  expected the scanner make in DNG [failed]; the list now says what DNG really writes). Export tab lists the written
  fields for the current scan/preset/format and what is never written. Scan metadata cached in the preview/detection
  jobs.
- Known issue `KnownIssue.FK004_*` moved into `Privacy.*`; no core known issues remain, `test_known_issues` removed
  (CMake comment says how to add one again).
- Tests: core `Privacy.*` incl. byte-level read-back of TIFF/PNG/JPEG/DNG × 3 presets; mutation (always copy the
  creator) → 3 failures, restored (no MUTATION markers). Core suite 173/173. Self-test: 2 FK-004 checks on a copy of
  the scan carrying identity (preview lists identity only when kept; TIFF/PNG/JPEG exports carry none).

### 17:40–17:55 — PR #11 green, U010
- PR #11 (U009) all checks green. PRs #9, #10, #11 wait for the owner's merge, in order.
- U010 (branch `unit/U010-export-plan`), UX-02 export part + FK-010. Root cause FK-010: the app computed
  "bit-identical" as `crop && format != jpg`, ignoring the output depth, and set `allowDepthReduction = true` for every
  export. Core: `planExport(ImageInfo, request)` (no file access) with `reducesDepth`, `interpolation`, notes;
  `exportRegion` uses it and refuses an unconsented reduction; round image areas in `OutputStage` (PNG/TIFF alpha
  with a one-pixel ramp, JPEG white, DNG unchanged + note). App: `outputPlan` worded for the UI (Export tab line,
  export dialog first-print line, "not identical" reasons), explicit 8-bit consent checkbox, `exportImageAreas` /
  `exportFullPrints(ids, allowDepthReduction)`, default geometry "straighten" (D4), Segmented order/tooltips.
- Tests: core `ExportPlan.*` ×3 — matrix of 96 combinations (first run read DNG back with the image reader, which
  does not decode Linear DNG [failed] — now libtiff tags), consent, round area per format; core suite 176 pass.
  Self-test (fixture): default straightening labelled (2.81°, Lanczos-3); FK-010 known issue → 2 checks; all pass.

### 17:55–19:30 — PR #12 green, U011
- PR #12 (U010): all checks green incl. test packages. PRs #9–#12 wait for the owner's merge, in order.
- Correction: the headers of the six entries before this one (now 16:15…17:55) had been estimated instead of read
  from the clock and ran to 21:00, past the actual time; corrected from the commit times (`git log`) and the PRs'
  `merged_at`. Contents unchanged.
- U011 (branch `unit/U011-auto-count`), UX-01. Root cause: the expected count was compared only during detection
  (`detect.cpp`), and the left-rail number edited the global default, never the scan, so a corrected count left the
  stored warning; with no automatic mode every single-print scan was compared with the default 4.
- Core: `DetectParams.expectedCount = 0` = automatic; `ScanRecord.autoCount` + kept manual `expectedCount`,
  `ProjectSettings.autoCount` (default on; scans of older projects stay manual); `updateCountWarning` re-derives
  `count_mismatch` without detecting. Hints kept when automatic: `no_prints_found`, `too_many_candidates`, new
  `possible_missed: N`. Design measured on the corpus (`fkcli eval`, 24 scans, 3 with missed low-visibility prints):
  leftover mask components of 25–60 % of the smallest image area catch 1 of 3; a 1 mm grid of faint differences
  first compared with the detection's background model, which also fits the faint prints (synthetic test: ΔE
  1.1–1.4 < 1.5, not found [failed]) → background fitted to the 5 mm border band only: 3 of 3 flagged; the first
  version without a shape test flagged an uneven background on a complete scan (fill 0.57) → fill ≥ 0.7: 0 false.
  Owner's 4 real scans (`fkcli detect`, automatic): no `possible_missed`. `eval --enforce` gains both gates.
- App: left-rail "Count prints automatically" + number (greyed, "Prints found", while automatic), Settings default,
  `setScanCount`, notifications and warning texts (zh_CN). Settings read back from INI keep the default's type.
  New project now clears the canvas (seen in a self-test snapshot: the previous project's scan stayed visible).
- Self-test: UX-01 known issue → 17 checks with mouse clicks on the switch and −/+. First attempt sent QMouseEvent to
  the window: the CheckBox was pressed but never toggled [failed]; then a modal "project damaged" dialog left open by
  the data-protection phase took the input [failed] → clicks injected the way Qt Test does (`qt_handleMouseEvent`,
  exported by Qt GUI), all dialogs closed first. Owner's polaroid_92 (first run): 2 FK-008 checks failed — the U008
  check counted every recovery snapshot, and on a slow scan the 3 s timer had also saved earlier phases' projects
  (test flaw, app correct) → the checks follow this project's snapshot only; the blank scan derived from a
  single-print scan was card-sized and correctly detected as one print → blank scans are A4.
- Owner's img20260702_0005 (untagged 800 dpi 4-up, first run with the U006 checks on this scan): 2 FK-003 checks
  failed — exporting with "convert to Adobe RGB" is (correctly) refused for an untagged scan, so the check had no
  export to relink. Precondition missing, behaviour correct → the self-test records such checks as `skipped` with
  the reason (never as passed; `check-report.py` lists them); FK-003 stays covered on tagged scans (fixture,
  polaroid_92).
- Tests: core suite 184/184 (`CountSetting.*` ×4, `Detection.*` +4); mutations — no-op `updateCountWarning` → 2
  failures; count compared when automatic + no `possible_missed` → 3 failures; restored (no MUTATION markers).
  Self-test: fixture 92 pass; owner's polaroid_92 90 pass; img20260702_0005 86 pass + 4 skipped (FK-003, untagged).
  Scenario `count`: C1 automatic, no warning (3 prints); C2 manual 4 → "found 3, expected 4"; C3 manual 3 → none.

### 19:30–20:40 — PR #13 green, all five PRs merged, U012
- PR #13 (U011): all checks green. The owner merged PRs #9–#13 at 19:59–20:00 (merge commits b936a6a … 05291c4).
- U012 (branch `unit/U012-gt-accuracy`, from U011), UX-02 detection part. Order kept as REAL-SCAN-GT requires:
  1. Tools first: `fkcli realeval` (fk.realgt/1; scans found by SHA-256; per side and per stratum) and
     `tools/gt/draft-gt.py` (pixels only, independent of the detector). First GT rule (half level between plateaus)
     put polaroid_92's bottom inner edge on the image/reagent-band boundary (29 px off, seen in a zoomed crop)
     [failed] → first significant gradient peak walking from the known material; outer plateau moved to 2.5–3.5 mm
     inside the seed after the 4-up bottom seeds (1.7 mm outside) started inside the shadow band [failed].
     Drafts for the owner's 4 scans (7 prints) stay outside the repository (REAL-SCAN-GT §4).
  2. Gates G1–G6 frozen in REAL-SCAN-GT §3 before any detection change; baseline (U011 code): G1 = 1 cut (img001,
     regression set → registered and moved to tuning), G3 0.97/1.90 mm, G6 0.37 mm.
  3. Fixes. Export: "straightened" rotated by the frame's angle and took a bounding box — on tightly cropped scans
     the frame is the scan border (angle 0) and the window is sheared ≈ 0.3° → quad windows now mapped exactly
     (projective, `squareToQuad`); G6 → 0.05 mm, all 184 existing tests unchanged. Outer: paper-side-first rule;
     iterations measured on GT + generated corpora (each recorded): plain inside-out at half contrast left corner
     lines on the lid [failed]; corner lines ending in the neighbour's shadow → paper-consistency filter; 0.3
     threshold over all colour shifts would cut a rolled dark paper edge on dark backings (img001: 2–3 px)
     [failed] → only darkening on lighter backings; onset-width tests rejected real band edges [failed, removed];
     quarter-way crossing on lighter backings cut a blurred synthetic step by 0.74 px [failed] → only on ramps
     wider than max(6 px, 0.2 mm); the paper's texture noise discarded edges of a low-contrast synthetic print
     (9.7 px cut) [failed] → contrast judged against the backing noise as before. img001: clamping corners turned
     a side that leaves the scan and cut 3–5 px → such a side becomes the scan border.
- Result (realeval --enforce, all gates): G1 0, G2 0/0, G3 0.25/0.55 mm, G4 0.05, G5 0, G6 0.05/0 mm. Generated
  corpora: 12 scans and 24 scans, 0 cuts, slack median 1.15 px. Owner's regression scan polaroid_93: outer not
  measurable (all sides on the scan border), inner/export 0.035 mm.
- Tests: core 189/189 (+ `Detection.WhitePrintOnWhiteLidExcludesTheShadowBand`, `DarkPrintOnLighterBackingIsNotCut`,
  `SinglePrintLeavingTheScanIsContained`, `Geometry.StraightenedImageAreaFillsTheOutputExactly`, ctest
  `realeval_fixture`). Mutations (darkening rule off; corner clamping back; rotation straightening back;
  quarter-way on steps) → each caught by its test; restored (no MUTATION markers).
- Self-test (app rebuilt from this branch): fixture 92 pass; owner's polaroid_92 90 pass; img20260702_0005 86 pass +
  4 skipped (FK-003 conversion checks need a tagged scan). `draft-gt.py --overlays DIR` writes review sheets (edge
  crops with the draft line) for the owner's GT review; they show scan content and stay local.
- Found, not fixed (registered in UNITS U012): generated scan seed 1 (216×150 mm, 300 dpi) gets a false
  `dpi_rescaled` 306 and an Instax Mini inner 47 px off on one side (low confidence; identical on the baseline).
- Blocked: no white-backing regression sample (img20260702, 679 MB), no round/dark/1600 dpi real samples; GT drafts
  need the owner's review before they count as evidence.

### 20:40–21:40 — PR #14 opened and green, U013
- U012 committed (13616be) and PR #14 opened via the REST API; an extra docs-only commit (b1fa3b8) brings the
  RFC-0002 export-geometry table in line with the exact straightening. All checks green (Publish release skipped).
- U013 (branch `unit/U013-shift-shapes`, stacked on U012), UX-03. PRD F04 A5–A9, RFC-0002 §Editing, RFC-0011
  §Boundary editing input, CONTRACT-ui-core §4, API-SPEC §4 written with the code.
  - Core: `fk::editShape` (one geometry for preview, commit and nudges), `ellipseHandle`, `isCircle`;
    `transformShape` keeps circles round — measured first: translation + rotation made rx ≠ ry in the last bits
    for 1820 of 2000 sampled maps. The first version of the transform test used maps that happen to be exact and
    passed with the rule removed [weak test] → 50 translation + rotation maps, now fails without the rule.
  - App: `ShiftTap` watches the application's events for the main window. A window-only filter would miss
    Shift+→: the shortcut consumes the key press before the window sees it, so `ShortcutOverride`/`Shortcut` also
    disarm. Arming is refused while a mouse button is held (otherwise Shift pressed during a drag and released
    after it counts as a tap). `ScanCanvas`: `editTarget` badge, `switchBoundary`, Shift mid-drag, focus-out /
    ungrab / Esc cancel, `handleActive` property for the arrow shortcuts, radius handles on the rotated axes.
    Main.qml did not import the app module (`ShiftTap is not a type`) → fixed at the first run.
  - Found by reading the old code, now covered: Shift+←/→ stepped scans although a handle was selected (the plain
    ←/→ guard called a non-reactive function); nudging a circle's radius changed only rx or ry.
- Tests: core 197/197 (+8 `Edit.*`). Self-test `runShapeEditing`: 33 checks with real key and mouse events
  (fixture: all pass at the first complete run). Mutations, each guard removed → the self-test fails at the
  targeted check: mouse disarm (Shift+click), shortcut disarm (Shift+→ next scan), focus-out cancel (focus lost
  mid-drag), typing guard, dialog/popup guard, Shift+→ handle guard (nudge moved 0 px = the old bug), constraint
  off (rectangle checks), mouse-held arming (Shift pressed during a drag). Restored; no markers left.
- Self-test results (app from this branch): fixture 126 pass; owner's polaroid_92 124 pass; img20260702_0005 120 pass + 4 skipped (FK-003 conversion checks need a tagged scan); the 33 UX-03 checks pass on all three.
- Not verified: real window feel, macOS native menu (skipped offscreen), Shift with an input method active.

### 21:40–22:30 — PR #15 opened and green, PR #14 merged, U014
- U013 committed (8fb15dc), PR #15 opened; all checks green, including the packaged self-test on Windows and macOS
  (the macOS menu check is skipped there). The owner merged PR #14 at 21:21.
- U014 (branch `unit/U014-scan-rotation`, stacked on U013), UX-04. Design choice: the turn is a **view** of the scan
  (`ScanRecord::rotation`); every boundary stays in scan-file coordinates, so detection, edits, exports, export
  records and relink need no conversion and nothing is rotated twice. Rejected: turning the geometry and reading
  the scan turned (every reader and every stored shape would change; old export records would need migrating).
  - Exports: `exportTurns` = the print's own upright when uprights are applied (a view turn does not change which
    way is up for a print — adding it would turn correctly detected prints twice), else the view rotation.
  - Canvas: scan → display mapping applied once (`quarterTurnMatrix`), images drawn under the painter transform,
    overlays/hits/nudges through the same mapping; labels at the on-screen top-left corner.
  - Undo: print steps and scan steps share one order (`seq`) so one Ctrl+Z restores the whole scan and undo/redo
    interleave correctly.
  - Self-test scan: one print of the test scan four times, turned 0/90/180/270° (detection found 4 prints with 4
    different uprights). Each print is clicked at the screen position computed independently of the canvas. The
    first run failed one check: the generated bed was square, so a turned thumbnail had the same size [test flaw]
    → non-square bed and a pixel comparison with the thumbnail turned 90°.
- Tests: ctest 201/201 (+ `ScanRotation.*` ×3, `Geometry.QuarterTurnsAreExactPermutations`); self-test
  `runScanRotation` 14 checks + 5 snapshots (scan, 100 % with the full-resolution patch, composite with split,
  image area — all turned).
- Mutations (each → the self-test fails at the targeted check): scan thumbnail not turned; canvas ignoring the turn
  (clicks select the wrong prints); uprights doubled ("never doubled"); turn ignored with uprights off (pixel 0,0);
  undo ignoring the scan's steps; turn not saved. The first form of the "ignored when off" mutation did not compile
  (unused parameter) and was rerun as `scan.rotation * 0`. Restored; no markers left.
- Self-test results: fixture 145 pass; polaroid_92 143 pass; img20260702_0005 139 pass + 4 skipped (FK-003 needs a
  tagged scan); 14 UX-04 checks pass on all three. polaroid_92 failed "four orientations" at first (4 prints, one
  upright): the print fills that scan, so the "backing" copied from the scan border was its own white frame and the
  bed was white-on-white [test flaw] → a dark lid for scans filled by their print (≥ 60 % of the area).

### 22:30–00:15 — PR #16 opened and green, PR #15 and #16 merged, U015
- U014 committed (a535c93), PR #16 opened; all checks green. The owner merged PR #15 at 22:20 and PR #16 at 22:41.
- U015 (branch `unit/U015-mask-defaults`, stacked on U014), UX-08.
  - Measured before choosing: new `fkcli maskeval` composites each detected image area back exactly as the final
    output, with synthetic grades, and measures frame contamination, ungraded rim and the seam at 50 %. First
    version classified frame vs picture by colour: white picture content near the edge counted as "frame" and
    inflated every number [weak metric] → the real-scan GT window edge decides (colour only without GT). ΔE00 moved
    into the core and checked against the published CIEDE2000 test pairs.
  - Result on the owner's 4 scans / 7 prints (826 and 1200 dpi): worst-case seam at 50 % hard edge 6.61, feather
    0.03 mm (the suggested trial value) 4.71, 0.05 mm 3.64 (every print better than hard: 26–56 %), 0.08 mm 3.86;
    rim at 0.05 mm ≤ 0.33 px; preserve edge best at 0.02 mm (3.96). Chosen: feather 0.05 mm natural default,
    preserve 0.02 mm preset, px fallbacks 2.4 / 0.9. Remaining seam = true frame pixels inside the detected image
    area (detection error); a mask cannot move the edge outward. Unchanged files: seam 0.
  - Model: per-print `composite.mask` (mode, width, unit); prints of older projects keep the project setting;
    `resolveMask` shared by preview and final; explicit batch; strong-edge hint from the preview (`edgeChange`).
  - Self-test first run: the "strong grade" (gains only) gave ΔE00 2 on a dark print [test flaw: gains do not change
    near-black] → a red offset; normal 1.49, strong 16.47. A snapshot showed the mask controls widened the right
    rail (caption and buttons on one row) → caption on its own line, buttons in a Flow. (The rail's other rows also
    overflow at 300 px — FK-009, U024.)
- Tests: ctest 206/206 (+ `NaturalBlend.*` ×3, `MaskChoice.*`, `DeltaE2000.*`); self-test `runMaskDefaults`.
- Mutations (each caught): mm widths treated as px (core test + self-test; the first self-test run predated the
  independent px expectation and passed [weak check] → expectation computed without `resolveMask`, rerun caught
  it); preview using the project setting instead of the print's mask; no default for new prints; hint never shown;
  batch applied to every print; mask not saved. Restored; no markers left.
- Self-test results: fixture 157 pass; polaroid_92 153 pass + 2 UX-08 skipped (one print: no batch, no second
  print for the strong grade — the strong-grade check was first silently left out on single-print scans, now
  recorded as skipped); img20260702_0005 151 pass + 4 FK-003 skips. UX-08: 11 / 9 / 11 pass.
- Not verified: 100 % / 200 % visual review by the owner (review sheets from `maskeval --crops` stay local); no 1600
  dpi or round real samples; GT is a draft.

### 00:15–01:25 — PR #17 opened and green, U016
- U015 committed (35beda9), PR #17 opened; all checks green, including the packaged self-test on Windows and macOS.
  Not merged yet at the time of writing; U016 is stacked on it.
- U016 (branch `unit/U016-scrub-fields`, stacked on U015), UX-09.
  - Scope: `NumField.scrubbable`, used only by the mask width (feather / inset). UX-09 asks for a consistency review
    before the behaviour spreads to other value controls, so the other fields keep their current behaviour.
  - Field: a press does nothing until the pointer moves 4 logical px (a click is never a drag, no text selection);
    then 2 logical px per step, Shift ×10, Alt ×0.1, clamped to the range; the value shows live and is reported at
    most every 100 ms. Release commits; Esc (or losing the grab / focus) cancels and restores. Double-click (or Enter
    with the focus) opens keyboard input with a validator: Enter or focus loss commits, Esc cancels.
  - Undo: `beginMaskEdit` records the mask at the start, `setItemMaskWidthLive` changes it without an undo step,
    `endMaskEdit(commit)` pushes one step holding the start state, or restores it on cancel.
  - Preview jobs: the first self-test of a 0.6 s drag showed up to 4 composite previews running at once [backlog] →
    one preview per print in flight; a new request cancels it and is remembered; when the cancelled job stops the
    preview is recomputed from the current state. The re-request was first queued as an event and raced with the
    test's wait for idle → started directly from the job's completion callback.
  - HiDPI: the run with `QT_SCALE_FACTOR=2` showed the badge "Preview" at 100 %: the canvas compared the logical
    zoom with the proxy scale, so on a 2× display the full-resolution patch was never requested at 100 % [bug, older
    than this unit] → zoom × device pixel ratio in the detail request, the badge and the level choice.
- Tests: ctest unchanged (core untouched); self-test `runScrubFields` 11 checks with real mouse and key events
  (drag right/left, a 3 px move, both range ends, Esc during a drag, double-click + letters refused, Enter, Esc
  while typing, focus loss, arrow keys, preview jobs during a drag) + snapshot `U016-scrub`. The UX-08 typing check
  now double-clicks the field first.
- Mutations (each → the self-test fails at the targeted check): no drag threshold ("a 3 px move is not a drag");
  every move committed as its own step (first caught only by the Esc check [weak check] → "one undo step" now also
  asserts nothing else is left to undo on a fresh print; rerun caught at that check); Esc not restoring; field not
  read-only outside keyboard input (UX-08 typing check); preview backlog ("never more than 2 at once"); no validator
  ("letters are refused", "Esc cancels keyboard input"). Restored; no markers left.
- Self-test results: fixture 169 pass (also 169 with `QT_SCALE_FACTOR=2`); polaroid_92 165 pass + 2 UX-08 skips
  (one print); img20260702_0005 163 pass + 4 FK-003 skips (untagged scan). UX-09: 11 / 11 pass on all four runs.
- Not verified: a real trackpad (offscreen, a trackpad drag produces the same events as a mouse), macOS tap-to-drag,
  a real window on a 2× display.

### 01:25–05:35 — PR #18 opened and green, U017
- U016 committed (88a28a7), PR #18 opened (stacked on #17); all checks green, including the packaged self-test on
  Windows and macOS. PR #17 not merged yet.
- U017 (branch `unit/U017-memory-budget`, stacked on U016), FK-005.
  - Found before changing anything: proxies were limited to 4 only when re-opened (detection kept every scan's
    proxy, ≈ 14–40 MB each); every scan viewed at 100 % kept its own decoded-strip cache (up to 96 MB each) for the
    rest of the session; composite previews (up to 2400 px, ≈ 20 MB) were never dropped; jobs reserved nothing.
    RFC-0014 named a `ByteBudgetLru` that was never implemented; ARCHITECTURE §4 and the platform table described
    memory pressure that did not exist.
  - Design: one `fk::CacheLedger` (core, no Qt) over all caches, because the values live with different owners
    (QImages in the controller, decoded strips inside `TiffSource`); the owner frees what the ledger drops. Pinned
    = on screen; kept = thumbnails and canvas images (counted, never dropped). Budget RAM/16, 256 MB … 2 GB.
    Rejected: a separate LRU per cache (no shared budget); blocking jobs until memory is free (lanes already bound
    concurrency, and a wait in the UI thread could deadlock with shutdown).
  - Reservations: per lane, the largest estimates of queued and running jobs (as many as the lane runs at once),
    reserved from the moment a job is queued, released after `done`. 100 queued detections reserve one.
  - Dropping must never change a result: a relink check whose target proxy was dropped reads the same proxy again
    in its job (before, it silently skipped the picture check when the proxy was missing — possible with the old
    4-proxy limit too). Composite mode asks for the preview when a print without one is shown (before, switching
    prints in composite mode showed no preview until something changed).
  - Memory pressure: macOS dispatch source, Windows memory resource notification (polled), Linux MemAvailable.
- Tests: ctest 213/213 (+ `CacheLedger.*` ×6, `Memory.SystemMemoryReported`); self-test `runMemoryBudget` 9 checks on
  six generated four-print scans (each scan: the test scan's first print turned 0/90/180/270°, own noise).
  - First self-test run: 2 of 9 failed [test flaw]: the test budget (3 proxies) was smaller than any job's
    reservation (detection ≈ 240 MB), so every job emptied the cache and nothing could show the difference
    between "room made for a job" and "everything dropped" → the budget is now measured: the jobs' reservation
    observed while they run + what is pinned + 2.5 proxies; the export check sets the budget to exactly what is
    cached, so any reservation must take room. The composite check first passed with a budget the canvas's own
    decoded strips already filled [weak check] → it now shows all four previews kept within the budget, then the
    oldest given back when the budget shrinks.
  - Owner's scans: polaroid_92 and img20260702_0005 failed "switching … at most 3 proxies" [test flaw]: their 8-bit
    beds reserve less to read a proxy than detection reserves for a scan of unknown size (counted as 1600 dpi A4
    16-bit), so the measured reservation (the larger, detection's) left room for 5 proxies → the budget is now
    based on the reservation of reading a proxy again, measured on its own.
  - The first relink check passed with the reread disabled [weak check]: the graded copy matched its export record,
    so the proxy never mattered → the check now uses a picture of a print that was never exported (only a new
    alignment can take it, and its picture comparison needs the proxy); with the reread disabled the second
    assessment turns "ambiguous" (content score 0.999 → 0).
- Mutations (each → the self-test fails at the targeted check; M6 first survived, see above): M1 ledger never
  drops; M2 nothing pinned (the scan on screen given back); M3 no estimate for full-print exports; M4 reservation
  never released; M5 pressure keeps the current scan's decoded strips; M6 relink check without the reread;
  M7 previews not counted; M8 composite mode does not ask for a missing preview; M9 decoded strips not counted.
  Restored; build clean.
- Self-test results: fixture 178 pass; polaroid_92 174 pass + 2 skips (one print); img20260702_0005 172 pass + 4
  FK-003 skips. FK-005: 9/9 on all three (the generated beds are made from each scan's first print).
- Batch measurements (`--scenario memory`, PERFORMANCE-BUDGET §3.1; corpus: 100 fkfixture scans, 300 dpi 8-bit):
  steady cache 124 / 126 / 126 MB at 10 / 50 / 100 scans (budget 502 MB); with the budget off 2493 MB at 100.
  - First runs showed RSS rising with the batch although the cache stayed put. Investigated before claiming
    anything: (1) glibc keeps freed pages — `malloc_trim` at the end returned 450–780 MB; (2) memory still rising
    per scan switch with nothing cached: the self-test runs before `app.exec()`, so deferred deletes (QML delegates
    scrolled away) never ran [harness artifact, ≈ 1.3 MB per switch; flat once DeferredDelete is sent, a QML garbage
    collection alone did not help] → the scenario sends them like the event loop (T22). A product change tried on
    the way (collecting QML garbage after switching) did not help and was removed.
  - Result: memory the app holds after the allocator returns its free pages 228 / 238 / 290 MB at 10 / 50 / 100
    scans; what grows is the thumbnails (0.8 MB per scan, kept by design until the library's disk cache). Steady RSS
    on glibc follows the run's peak (1078 MB at 50, 875 MB at 100), not the number of scans.
  - CI (first run, runner budgets): macOS phys_footprint 95 → 94 MB from 5 to 20 scans (budget 448 MB; evicting);
    Windows and Linux runners have 16 GB, so 20 scans fit their 1 GB budget (cache 681 MB kept) → the CI batch is
    now sized for an 8 GB device on every runner (`FK_ASSUME_RAM_GB=8`).
  - fkfixture hung on scan 41 of `--corpus 100 --seed 17` (a touching pair that cannot fit loops forever, T20) →
    the corpus was completed in chunks with seeds 18–20.

### 05:35–06:50 — PR #19 green, PR #20 (U018 RFC, draft), U025
- U017: three commits on PR #19, all checks green; a fourth (docs) adds the CI memory batch at the 8 GB budget: steady
  cache 253 → 136 MB from 5 to 20 scans on every OS; private bytes macOS 99 → 89, Windows 375 → 258 MB.
- U018: the plan requires the library format and any change of save semantics to be reviewed first (PLAN §2 #3,
  #4) → RFC-0018 and PRD F16 as a draft PR #20 with four questions for the owner (format, saving, old projects,
  default location). No code until answered.
- U025 (FK-011), done first because it does not depend on the library (version 0.7.0-alpha.8 by completion order).
  - MinIsWhite: confirmed in the source — `DisplayConverter::convertRow` inverted rows that `readRows` had already
    inverted. Fix: no inversion in the display; the known-issue observation becomes a check (8- and 16-bit in CI).
  - Display profile: was read once from the primary monitor. Now per window screen (Windows:
    `QWindowsScreen::handle()` → `CreateDCW` for that monitor → `GetICMProfileW`), on screen change, screens
    added/removed, and a 5 s poll (no notification exists for an ICC changed in the settings). On a change: the
    proxy on screen converted at once and read again (exact), 100 % patch and composite preview made again,
    thumbnails converted old → new, other proxies dropped; results converted for the previous profile are
    discarded (each job records the profile it converted to). Rejected: keeping proxies in sRGB and converting at
    paint time (clips wide-gamut monitors to sRGB, contrary to ADR-0003).
  - Self-test `runDisplayProfile` (8 checks + a snapshot) simulates the move with an override (Adobe RGB as the wide-gamut
    monitor). Expected images are computed independently with the same proxy pipeline, so the comparisons are
    exact. In-flight results are tested by letting the job convert while the UI thread sleeps, then changing the
    profile before its result is delivered.
  - Test flaws found on the way: thumbnail expectation compared at a different size (rounding of the 320 px
    long side); the first "100 % patch" check zoomed after the change, so a canvas keeping the old patch passed
    [weak check, mutation D7 survived] → zoom before the change, require the old patch gone at once and a new one
    made for the new profile (canvas exposes `detailProfile`).
- Tests: scenario `miniswhite` 8-bit 15.8 / 15.9, 16-bit 15.8 / 15.8 (Full / Preview); self-test 8 FK-011 checks.
- Mutations (each → the targeted check fails): D1 MinIsWhite inverted again (both scenarios); D2 proxy on screen
  not read again; D3 stale proxy used; D4 stale patch delivered; D5 stale composite preview used; D6 thumbnails not
  converted; D7 canvas keeps the old patch (first survived, see above; rerun caught). Restored.
- Self-test results: fixture 187 pass (all sections). On the owner's scans the in-flight composite check failed
  ("succeeded · shown") [test flaw]: the fixed 5 s pause was shorter than a preview of polaroid_92 /
  img20260702_0005, so the job converted after the change, correctly for the new profile → the three in-flight
  checks now wait until the job's work has ended without running the UI thread (`JobRunner::workEnded`, test hook).
  Display section rerun: 8/8 on the fixture, polaroid_92 and img20260702_0005; the full runs before this test-only
  change passed every other check (polaroid_92 182 + 2 skips, img20260702_0005 180 + 4 skips).
- Not verified: real second monitor, hot-plug, changing the ICC in Windows settings, macOS window colour tag,
  colorimeter (HV-04).

### 06:50–07:10 — PR #21 opened (U025), U023
- U025 committed (03dc75c), PR #21 opened (stacked on #19).
- U023 (UX-11), independent of the library; version 0.7.0-alpha.9 by completion order.
  - The icon is generated by `tools/make-icons.py` (our own artwork). Removed the sun only — the requirement asks not
    to rename or rebrand — so the print, frame, corner brackets and colours stay.
  - Found while looking at the sizes: every ICO size was scaled down from the 1024 px image (the brackets blurred
    at 16–24 px), and Pillow's ICNS writer left out the 1× 16/32/64 px entries. Each size is now rendered on its
    own with strokes kept at least ~1 target pixel wide; the ICNS is written directly with all 1× and 2× entries.
  - Check first, then the change: `tools/check-icons.py` (standard library only: its own PNG decoder, ICO and ICNS
    parsers) run on the previous icons reports 11 problems (7682 sun-coloured pixels in the 1024 px icon, sun at
    every large size, missing ICNS entries); on the new icons it passes. Added to the CI docs job.
  - Small sizes compared enlarged (×8) against the old ones; the comparison sheets stay local.
- Not verified: the taskbar / Start menu / Dock icon after installing over an older version (system icon caches).

### 07:10–07:30 — PR #22 opened (U023), U026
- U023 committed (041dda3), PR #22 opened (stacked on #21).
- U026 (FK-012), independent of the library; version 0.7.0-alpha.10 by completion order.
  - Found: PRD F05 A5 cites `test_dng` ("decodes with LibRaw … within 1 LSB") — no such test exists; nothing
    outside our own code ever decoded our DNG [false evidence in a requirement doc] → corrected to the new check.
  - Independent decode: `tools/dng-interop.py` generates a 16-bit fixture, exports both image areas as DNG and as
    16-bit TIFF with `fkcli`, decodes the DNG with LibRaw (rawpy: linear gamma, no auto-brightness, camera white
    balance, sRGB output, no flip) and compares it with the sRGB-linearised TIFF per channel (gain within 5 %,
    correlation ≥ 0.995, error after the gain ≤ 1 %). Installing rawpy here was not allowed, so the check runs only
    in CI (Core linux, venv); results are CI notices and get copied into the release notes.
  - CI round 1: the TIFF of a round print has alpha (887×887×4 vs 3) → compare opaque pixels, add seed 8 (two
    Polaroid 600). Round 2: LibRaw's sRGB output off by gains 1.02–1.15, one channel correlation 0.90 [test
    design]: LibRaw rescales to the data maximum (`adjust_maximum_thr`) and treats the DNG matrix as D65 (ignores
    CalibrationIlluminant1 = D50). Round 3/4: gate camera-space data (unit WB, no maximum adjustment) and the
    matrix LibRaw derives from our ColorMatrix1 (`rgb_xyz_matrix` is empty for DNG in rawpy): data gain
    1.0000–1.0001, MAE 4e-6 (≈ 0.3 LSB), matrix error 2.5e-6 → gate tightened to 1 LSB. LibRaw's rendering is
    reported only (red row 0.88 / 0.10 / 0.02).
  - Mistake: `py_compile` left `tools/__pycache__/*.pyc` and `git add -A` committed it (54f5bda); removed from the
    index in 69befc7, ignored, `check-repo.py` now fails on interpreter caches (red before, green after), trap T23.
  - Relink of a DNG: TiffSource refused PhotometricInterpretation 34892 with a generic "unsupported" error; dropping
    a DNG on the window therefore showed a technical message. Test first (`TiffRead.LinearDngIsRefusedWithGuidance`
    red), then a specific message pointing to a 16-bit TIFF; the self-test checks relink and drag and drop, and that
    no scan is imported. Keeping DNG relink unsupported for v1.0 is a proposal for the owner.
- Not verified: opening our DNG in Lightroom / Photoshop / Capture One.


### 07:30–08:30 — PR #23 opened and green (U026), U022
- U026: PR #23 (stacked on #22). CI green after four rounds (see U026 above). Self-test with the U026 build: fixture
  188 pass; polaroid_92 184 pass + 2 skips (UX-08, one print); img20260702_0005 181 pass + 5 skips (untagged scan:
  the four profile-choice checks and the FK-012 DNG check, which needs a profile to export a DNG).
- U022 (UX-10), independent of the library; version 0.7.0-alpha.11 by completion order. Reference: the owner's
  Lightroom screenshot (thin strips with a small triangle on the window edges).
  - Layout: an upper row (left strip · left rail · centre column · right rail · right strip) above a full-width
    filmstrip and the bottom strip. `EdgeStrip.qml`: 8 px, chevron pointing where a click moves the panel, tooltip
    Hide/Show with the shortcut, keyboard focus (Space/Enter), hit area 6 px over an empty neighbouring inset; no
    reach where a scroll bar is next to the strip (right strip with the right rail open: the rail's scroll bar; bottom
    strip with the filmstrip folded: the rails' scroll bars end above it). ◧/◨ left the top bar; View menu and
    shortcuts unchanged; Reset Layout now also shows every panel.
  - Self-test `runLayout` first run: 2 failures, both test flaws — (1) the grip drag moved relative to the grip, which
    moves while the rail widens, so 4 × −10 px compounded to the 420 px maximum [test flaw] → fixed scene positions;
    (2) the window-size check found the top bar wider than its column at 1100×700 (zoom + ends at x 1027, column at
    791: compare, overlays and zoom run under the right rail) [existing defect, reproduced] → recorded as a
    known-issue (UX-06), to be fixed when U021 reorganises the top bar; the regular check keeps the top bar at 1440
    and 1920. The detail text printed the tip after unfolding (looked unchanged) [report flaw] → prints the folded
    tip.
  - `scenarioUpright` compared fixed pixel rectangles (260,60 …) for the canvas and the filmstrip; with the new
    layout they come from the items.
  - Results (U022 build): fixture 205 pass (1×), 205 (`QT_SCALE_FACTOR=2`); Chinese interface first 201 + 4 failures
    — older checks only matched English text ("straightened", "8 bits", "replaced by a different picture", "changed
    since it was imported") [tests written for English only] → accept the Chinese text too → 205 pass. polaroid_92
    200 pass + 3 skips (UX-08 ×2, UX-10 click on another print: one print); img20260702_0005 198 pass + 5 skips (as
    U026). One known issue each (UX-06 top bar).
  - Seen in the Chinese run, not fixed here: the depth-reduction message ends with an untranslated developer note
    "(set allowDepthReduction after the user confirms)" → U024 (text and layout checks).
  - CI round 2 (U022, Windows app job): with the check lines in the log — the U022 size check had also required the
    top bar to fit at 1440×900 and 1920×1080; on the Windows runner's fonts it does not fit at 1440 (868 px column)
    [platform-dependent part of the UX-06 issue] → the top bar is observed at each size in U022 and stays a known
    issue at 1100; U021 turns all of it into checks. `ci-annotate.py` keeps up to 1500 characters per line (the
    first attempt cut the detail at 400).

### 08:30–09:30 — PR #24 opened (U022), U021 part 1
- U022: PR #24 (stacked on #23). CI round 1: Windows app self-test failed with no detail — the annotation only found
  "self-test FAILED": check lines start with "FAIL " (not matched) and, on Windows, a GUI program's `qInfo()` goes to
  the debugger rather than the piped stderr [CI reporting gap] → `ci-annotate.py` matches "FAIL " lines and the
  self-test step sets `QT_FORCE_STDERR_LOGGING=1` (see round 2 above; PR #24 then green on all platforms).
- U021 split (the library RFC still waits for the owner): part 1 = edit-workspace top bar and workflow steps (no
  library needed), part 2 = the Library / Edit workspaces after U018–U020. Version 0.7.0-alpha.12 for part 1.
  - Owner's screenshot (fig. 13): the view switch moves to between the eye and the zoom value.
  - Top bar: clusters in Rows; the bar computes what fits and gives up, in this order, the file buttons (File menu
    and left rail keep them), the segmented view switch for a menu button with the same views, and − / + (zoom
    field menu and shortcuts keep them); eye → view → zoom never changes. Measured needs (Linux fonts): 746 / 621 /
    476 / 412 px (English), 703 / 578 / 476 / 412 (Chinese). The rails narrow in proportion (not below their
    minimums, stored widths kept) so the canvas keeps 520 px — first 480, raised for margin over the 476 px of the
    compact bar. The last step (− / + dropped) cannot happen at the minimum window on Linux; the test reaches it at
    1000×700, below the minimum, which the offscreen platform allows (skipped where a platform keeps the minimum).
  - Workflow steps in the right rail (import, detect / review, export image area, relink, composite / final): done
    = filled with a check, next = ring, connectors; summary line; a click goes to the step.
  - Self-test `runToolbar` (7 checks incl. setup and the below-minimum step; 20 size × rail combinations); the U022
    known issue is now a regular check in `runLayout`.
  - Mutations (each caught): E1 view switch back left of the eye (order + matrix); E2 file buttons never hidden
    (overflow); E3 rails not narrowed (overflow at widest rails); E4 relink step never done (trail); E5 step 3
    opens the Boundaries tab (click check); E6 compact switch not following the keys; E7 − / + never dropped
    (below-minimum check). Working tree compared with the pre-mutation snapshot afterwards: identical.
  - Seen in the offscreen snapshots: icons (Qt Quick Shapes) of rail content scrolled out of view are drawn over
    the filmstrip — text is clipped, the Shape icons are not (software scene graph). Real windows use the GPU
    renderer; to be checked with FK-009 / U024 before calling it a test artefact.
  - Results (U021 build): fixture 214 pass (1×, 2× and Chinese each); polaroid_92 209 + 3 skips; img20260702_0005
    207 + 5 skips. `runToolbar` 7/7 everywhere.

### 09:30–10:40 — PR #25 opened (U021 part 1), U024
- U021 part 1: PR #25 (stacked on #24). CI: Linux and macOS green; Windows failed "a click on a workflow step leads
  to it" without detail → detail added: step 3 clicked (tab 1), step 5 `click()` returned false; position of step 5
  and the window size added to find out why (pending).
- U024 (FK-009), after U021 part 1 so that it covers the new top bar, strips and steps; version 0.7.0-alpha.13.
  - Self-test `runTextLayout` (and `--scenario text`): every visible text — glyphs (QTextLayout with the item's font
    and Qt's fallbacks; glyph 0 = box), wider than its own box, outside the window, cut at the side by its panel,
    labels / section titles / segment and button texts shortened; key controls covered by later opaque paint.
    Matrix: dark/light × 1100×700 / 1440×900 / 1920×1080 × rails shown/folded × the three right-rail tabs, plus
    Settings, About and Export dialogs (≈ 2400 texts per run).
  - First run (English 1×): 130 "outside the window" + 20 "covered" [check flaw: texts and buttons scrolled out of
    the left rail's list] → only what the clipping parents leave visible is checked; key controls are only the top
    bar's buttons, strips, view switch, zoom and steps. Then 52 "cut at the side" + 46 "outside the window", all in
    the Return tab [real defect]: two buttons in one row (≈ 358 px) made the tab wider than the 300 px rail, so its
    right side (texts, combo, the second button, "Synthetic frame") was cut — also visible in the Chinese snapshot
    → the buttons wrap (Flow), the frame choice sits under its label. Then 1 "label cut": Settings' "Mask for new
    prints" (110 of 112 px) [real defect] → field labels widen instead of eliding.
  - The 8-bit refusal showed "(set allowDepthReduction after the user confirms)" [real defect, seen in U022's
    Chinese run] → details of confirmation errors go to the log; check added to the FK-010 section.
  - Results after the fixes: English 1× and 1.5×, Chinese 1× and 2×: 4/4 FK-009 checks.
  - Mutations: T2 buttons back in one row, T3 labels elided again, T4 top bar overflowing, T5 developer note back
    in the message — all caught. T1 (missing glyph) survived twice [mutation flaws]: U+E8E8 is covered by the
    Unifont CSUR font on this machine, and U+10FFFD in the top-bar status was never shown (the status shows the
    last job summary) → T1c, U+10FFFD in the right rail's title: caught. A small Qt program confirmed that an
    uncovered character comes back as glyph 0.
  - CI: `--scenario text` in Chinese 1× / 2× and English 1.5× on all three platforms after the self-test.
  - PR #26 CI round 1: macOS green (Chinese and 2× included). Linux: "位" and other Chinese characters without a
    glyph (DejaVu Sans) — the Linux runner has no CJK font [CI environment] → install `fonts-noto-cjk` for the
    app job. Windows: left-rail note "1 scans · 3 prints" 270 px wide (100–370, rail ends at 262), right-rail
    content past the window, UX-01 clicks missing their controls, and PR #25's step 5 at 1434–1454 — while the
    glyph check passed. Reproduced exactly on Linux with an empty fontconfig: Qt's offscreen platform on Windows
    reads fonts with FreeType from `QT_QPA_FONTDIR` or Qt's own lib/fonts (absent from a Qt install), finds none and
    uses the box engine — every character a box as wide as the font size, with the character code as glyph, so
    "glyph 0" never shows it. This is the root cause of FK-009's historical "boxes in Windows offscreen snapshots"
    → the self-test's offscreen start on Windows sets `QT_QPA_FONTDIR` to the system font folder (also applied to
    PR #25, whose Windows failure had the same cause), and the glyph check treats a run without font tables as
    boxes (`QRawFont::familyName()` crashes on the box engine — first attempt segfaulted).
  - My first fix for the cut Settings label ("field labels widen to fit") was wrong for wide fonts: a label's
    minimum width then pushes the whole rail column past the rail (seen in the same Windows run) → long labels wrap
    within the label column instead. New diagnostic: when a rail's content is wider than the rail, the widest
    controls past its edge are named (the CI annotations were too short to find them otherwise).
  - With DejaVu Sans (the CI Linux font, much wider than Inter) all four FK-009 checks pass; without any font the
    glyph check fails with 2274 boxes.
  - Mistake: I rebuilt `build/app` while the U024 runner script was between scans, so the owner-scan runs would
    have mixed two builds [process error] → stopped it (by PID) and reran everything on the final build. Trap T25.
  - PR #26 CI round 2 (after the font folder fix): Windows fonts load (Arial), English passes; Chinese draws boxes
    — the offscreen platform's FreeType font database has no fallback for characters missing from the default
    font [CI environment; a real window falls back to Microsoft YaHei] → the Windows offscreen self-test sets the
    UI font families Segoe UI, Microsoft YaHei UI, Microsoft YaHei, SimSun (Windows' own order). PR #25 green on
    all platforms with the font folder fix.


### 10:40–11:00 — PR #26 opened (U024), U021 fixed on Windows, U027 (committed locally)
- U021 (PR #25): the Windows failure had the same cause as U024's — no fonts in the offscreen platform — so the
  `QT_QPA_FONTDIR` fix went into U021 as its own commit (e809c5d, formatted in 7a60392) and U024 was rebased onto
  it (force-with-lease on the PR branch, which only this session pushes to).
- U027 (FK-013), independent of the library; version 0.7.0-alpha.14. Worked in a separate worktree while the U024
  runs used the build directory.
  - `tools/check-claims.py`: first run 89 claims without code [real defects in the specifications] — see UNITS.
    Every one corrected to the real test, or marked "not built (planned)" on its line. ARCHITECTURE's status line
    still said the Qt app was not built. API-SPEC: 7 signatures differed from the headers; the C ABI, disk cache,
    job queue and capability profiles were described as if they existed; ADR-0007 and mobile-portability named a
    `core-mobile-lite` CI job that never existed.
  - Checker of the checker: 7 invented references added to a PRD (test, suite, program, file, self-test section,
    scenario, CI job) — all 7 reported; first version missed `Suite.*` with an unknown suite and CI job names [gap]
    → added.
  - `tests/core/test_api_contract.cpp`: compile-time signature and enum checks; compiled against the headers
    (standalone compile from the build's compile command) before the build directory was free.
  - `tools/test_report.py`: passed / failed / skipped / not started / blocked; a sample JUnit file with one of each
    gives the right counts and exit 1. Self-test: `SelfTest::summary()` printed before "self-test passed/FAILED"
    and stored in `report.json`.

### 11:00–11:50 — PR #26 CI round 3; owner merged PRs #17–#19; U028 preparation
- Owner merged PR #17 (U015), #18 (U016) and #19 (U017) into `main` (15:39 UTC). PRs #21 and #22 now target `main`
  directly and are mergeable without conflicts; the unit list and traceability are updated.
- PR #26 CI round 3 (Chinese font families for the Windows offscreen self-test): Linux (with `fonts-noto-cjk`) and
  macOS green; Windows: Chinese text still without glyphs ("帮助(H)" in Segoe UI, 1168 texts), English passes.
  Root cause, read in Qt 6.8.3's source (`qfreetypefontdatabase.cpp`): the FreeType font database of the offscreen
  platform loads only `*.ttf`, `*.pfa`, `*.pfb` and `*.otf` from the font folder, and Windows' Chinese UI fonts are
  collections (`msyh.ttc`, `simsun.ttc`), so the fallback families named in round 3 did not exist there
  [CI environment, not a product defect: a real window uses DirectWrite and its own fallback] → the Windows
  offscreen self-test adds `msyh.ttc`, `msyhbd.ttc` and `simsun.ttc` from the font folder as application fonts
  (Qt reads every face of a collection) and prints which ones it added, or that none was found.
- Full self-test of the U024 build (Linux, before this change; Linux does not run the Windows-only code): fixture
  English 1×, 2× and Chinese: 222 passed, 0 skipped, 0 failed each; the owner's scans still running.
- PR #26 CI round 4 (font collections): Windows Chinese down from 1168 texts without glyphs to 4 — one sentence,
  "从不写入：GPS 位置… ⚠ = 可识别个人或计算机。", whose "⚠" is in none of Segoe UI, Microsoft YaHei and SimSun
  [CI environment: a real window falls back to Segoe UI Symbol] → Segoe UI Symbol added to the offscreen fallback
  families. Linux and macOS green.
- U024 full self-test results (build before the rail fix below): fixture English 1×, 2×, Chinese: 222 passed each;
  owner's scan img20260702_0005: 214 passed, 5 skipped (one print on the scan; untagged scan), 0 failed; owner's
  scan polaroid_92: 215 passed, 3 skipped, **1 failed** — "no panel content wider than its rail": at 1100×700 the
  right rail's content was 307 px in a 300 px rail [real defect, only with this scan's data]. The report only named
  the stretched children, not the cause → the report now names the innermost item reaching past the rail and its
  widest part with the texts in it. Re-run with the old QML once: "rightRail asks 307 px, widest part 279 px: Film
  type 'Polaroid 600 / i-Type / SX-70' 165 px, Confidence 'Check recommended  80 %' 159 px" — value texts in field
  rows kept their own width, and these two long values widened the Boundaries tab → value texts fill the row and
  wrap. After the fix `--scenario text` passes on polaroid_92 and the fixture.

### 11:50–12:25 — U027 rebased onto U024, built and tested
- U027 rebased onto U024's last commit (33411d1); one conflict, in this worklog (both appended) → both kept in time
  order. `app/src/main.cpp` merged cleanly (U024's font code and U027's results line).
- First build and run of U027's tests (its own build directory, `build/u027`): `ApiContract.StableNames` failed —
  I had written MinIsWhite's stable name as `min_is_white`, the code and every file written so far use
  `miniswhite` [my test error, not a code defect] → expectation corrected. `tools/run-tests.sh`: passed=216
  failed=0 skipped=0 not_started=0 blocked=0 (Linux, all labels including `eval`).
- Gap in `tools/check-claims.py` found while working on U028: references written as `test_program.Name` were checked
  only for the program; PRDs F06, F07, F11, F12 and F13 named 14 tests that never existed (`test_project.RoundTrip`,
  `test_color.KnownValues`, `test_metadata.Orientation`, …) [real defect in the specifications] → the check now
  requires a suite or test of that name in that program; the 14 references point to the real tests or say "not
  tested yet, planned" (ProPhoto/scanner-profile conversions, a composite with a graded file in another colour
  space, the orientation tag after an upright export, the project size, earlier releases' files — U028).
- U024 after its last commit (33411d1): PR #26 CI green on all platforms (Linux, macOS, Windows; Chinese 1×/2× and
  English 1.5× text scenarios included) — the Windows Chinese texts have glyphs after the font collections and
  Segoe UI Symbol. Full self-test on that build (Linux): fixture English 222 passed, Chinese 222 passed; owner's
  scan polaroid_92 216 passed, 3 skipped (one print on the scan), 0 failed (the rail failure is gone).
- U027 app built (main checkout detached at the U027 commit) and its self-test run on the fixture: "self-test
  results: 222 passed, 0 failed, 0 skipped, 0 known issues (0 no longer reproduce), 0 not applicable", the same
  summary in `report.json`.

### 12:25–13:10 — PR #27 opened and green (U027); U028 (FK-014): packages as the user gets them, upgrade/rollback/uninstall, licence texts
- U028 (FK-014), after U027; version 0.7.0-alpha.15 (planned as 0.9.0-beta.3). Branch `unit/U028-release`. The
  library (U018–U020) is not built, so "the user's library" is read as the user data that exists: settings,
  templates, recovery files, projects; the library's storage joins the same checks once it exists.
- Findings before any change:
  - `THIRD-PARTY-LICENSES.md` said the full licence texts were installed into the packages (`licenses/`); the
    packaging scripts copied only `LICENSE` and that file [real defect: no licence texts of libtiff, LittleCMS,
    libpng, libjpeg-turbo, zlib, nlohmann/json, no LGPL text for Qt, no notices of the components inside Qt].
  - `RELEASE-CHECKLIST.md` described a draft release the owner publishes; the workflow publishes a pre-release
    itself [stale document].
  - The user guide promised that a new project format "asks to migrate to a new copy" (since U003) — no such code
    exists [false claim].
  - The release workflow ran only for pull requests into `main`, so the stacked unit PRs #23–#27 had no test
    packages [process gap against PLAN §2] → it now also runs for pull requests into `unit/**`.
  - Projects: unknown keys were kept only at the top level, so a project saved by a later version and opened and
    saved here would lose the later version's fields inside scans and prints (as 0.6.0-alpha.1 does to ours).
- Licences: `licenses/` with the six libraries' licence files copied unchanged from their sources at the pinned
  tags (checked with `git describe` in the local dependency build), Qt's LGPL-3.0 and GPL-3.0 texts, and
  `licenses/Qt-third-party.md` generated by `tools/release/qt-attributions.py` from Qt 6.8.3's
  `qt_attribution.json` files (qtbase, qtdeclarative; Linux-only parts, tests and Qt SQL left out): 46 components,
  each with its copyright lines and licence text. `licenses/README.md` indexes them, links the Qt 6.8.3 source and
  explains replacing the Qt libraries (LGPL). I did not add a written source offer: that would be a promise on the
  owner's behalf. `tools/check-licenses.py` checks that every listed text exists and that the versions named match
  `cmake/deps` and the workflows' Qt; mutations (a text removed, Qt version wrong) caught.
- Package checks: `tools/release/check-package.py` (Windows folder, macOS app, DMG volume): the app, Qt and the VC++
  runtime, `LICENSE`, `THIRD-PARTY-LICENSES.md` and every licence text identical to the repository's, BUILDINFO
  version and commit, Info.plist versions, nothing that must not ship (debug symbols, import libraries, test
  programs, scans, projects, settings, reports). Tried locally on synthetic folders: clean = 0 problems; a .pdb, a
  missing text, a changed LICENSE, wrong version and commit = 5 problems reported.
- `tools/release/test-windows-install.sh` (clean runner, Git Bash): fresh install → every packaged file installed
  unchanged → package check → `.fkproj` association and Start menu shortcut → the installed app's self-test →
  uninstall (registration, association, shortcut gone); then for every published release (v0.6.0-alpha.1, v0.5.0):
  install it (download verified against its SHA256SUMS), seed the user's data, upgrade, compare with this package,
  and for the newest one rollback (files = that release's ZIP), upgrade again, self-test, uninstall; user data
  byte-identical after every step. The installer replaces Qt's plugin and QML folders whole on upgrade
  (`[InstallDelete]`), so no plugin of another version is left where Qt loads plugins.
- `tools/release/test-macos-dmg.sh`: mount read-only, check, `codesign --verify --deep --strict`, Gatekeeper status
  printed (not notarised), copy to an Applications folder, self-test arm64 and x86_64 (Rosetta), upgrade from the
  newest published release by replacing the app, rollback (`--version` of the old app), upgrade again, delete the
  app; user data checked after each step.
- Projects (core): unknown keys kept at every level (settings, scans, prints, export records and their nested
  objects; not inside list entries) and written back; retired per-print placeholders of 0.5/0.6 dropped;
  `app.version` read as `Project::savedBy`; `fk::compareVersions` (SemVer 2.0); the app says when a later version
  last saved the project (self-test check FK-014). Fixtures: `tools/compat/make-fixtures.sh` built the cores of
  v0.5.0 and v0.6.0-alpha.1 from their tags and wrote a project, an export record and a template with each; the
  rollback pair is this version's project opened and saved by 0.6.0-alpha.1. Measured: 0.6.0-alpha.1 keeps scans,
  prints, boundaries, uprights, review states, edits and relinks, export records and ICC profiles, and drops
  `settings.autoCount`, `settings.output`, `detection.autoCount`, `view.rotation`, `composite.mask`,
  `relinked.transform` (diff of the two files). Script error on the first run: the "current" generator still set
  the retired placeholders and reused a variable name [my error] → fixed.
- Tests: `Compat.*` 6/6 after one test flaw (the reloaded project's relative path and the label edited in the same
  test were compared with the fixture's) → fixed; `Version.ComparesBySemVerPrecedence`. Mutations 5/5 caught (no
  merge of unknown keys; retired keys kept; `savedBy` not read; pre-release numbers compared as text; nested
  objects not recursed).
- `tools/check-claims.py` gap found while correcting PRD F11: for `test_program.Name` it checked only the program,
  and PRDs F06/F07/F11/F12/F13 named 14 tests that never existed (`test_project.RoundTrip`, …) → fixed in U027
  (before its PR) together with the 14 references; tests not built are marked planned (ProPhoto conversion, a
  foreign-space composite, the orientation tag, project size).
- PR #27 (U027, stacked on #26) opened; CI green on all platforms.
- U028 results (Linux): `tools/run-tests.sh build/u028`: passed=223 failed=0 skipped=0 not_started=0 blocked=0.
  Self-test (fixture) English and Chinese: "self-test results: 223 passed, 0 failed, 0 skipped, 0 known issues (0
  no longer reproduce), 0 not applicable" each; the FK-014 check shows the notice in the language of the run.
  The package checks and the install/upgrade/rollback/uninstall scripts need Windows and macOS runners: they run in
  PR #28's release workflow (next entry).
- PR #28 (U028, stacked on #27) CI round 1: core and app jobs green on all platforms; the release workflow ran on a
  unit-branch PR for the first time. macOS universal: green — DMG checks, signature, copied app's self-test,
  upgrade from v0.6.0-alpha.1, rollback, upgrade again and data checks passed. Windows x64: the unpacked ZIP passed
  (package check 0 problems, self-test 223 passed); the installer test's only FAIL lines were "rollback → v0.6.0-alpha.1:
  release v0.6.0-alpha.1 starts and reports 0.6.0-alpha.1" — no report from the earlier release [my script error]:
  `PATH=<system folders> timeout 1200 FrameKeeper.exe …` makes bash look `timeout` up in that restricted PATH,
  where Windows' own `timeout.exe` (a pause command) is found, so the app never started (reproduced on Linux:
  `PATH=/nonexistent timeout 1 true` → command not found) → the script uses the full path of Git Bash's
  `timeout`, prints the earlier release's output when it writes no report, and first runs that release from its
  own ZIP as a baseline. Both scripts now end with a notice annotation counting passed / failed / skipped checks,
  so a green run's result can be read back.

### 13:10–13:35 — U029 (UX-12): user guide completed, 26-item summary, full regression
- U029 after U028; version 0.7.0-alpha.16, not 1.0.0-rc.1 as first planned: the library (UX-05) waits for the
  owner, and a release that lacks a planned feature is not a release candidate. Branch `unit/U029-guide`.
- Full regression of `docs/v1/FEATURE-FREEZE.md`: mapping each of the 81 entries to the existing checks showed 28
  entries with no automated check at all [gap] → self-test section `runFreezeRegression` (also
  `--scenario freeze`), 22 checks named "FREEZE <ID> …", through the user's entry points (real key events for the
  shortcuts; the controller's commands behind menu items and rail buttons). First run: 21 passed, 1 failed —
  Ctrl+A selected 6 prints where my check expected 3: "Select All Prints" selects the whole project's prints
  [my check's error] → expected the project's prints. Snap: a corner pulled 11.3 px inside snapped back to 0.04 px
  from the detected edge; templates: the same 3 prints, source "template"; relocation: missing → found in the
  chosen folder with its 3 prints.
- `tests/freeze-regression.json` maps every entry to self-test checks, core tests, CI steps or a manual reason (3
  entries: A07 window close, A12 reveal in the file manager, E12 needs a low-confidence print);
  `tools/freeze-regression.py` checks the mapping in the docs job and the results after the app self-test on every
  platform (macOS menu-bar shortcuts are skipped by design and counted apart). Three mapped names were built at run
  time ("UX-10 the %1 folds …") and could not be found in the source → mapped to literal names instead.
- `tools/check-guide.py` (docs job): the guide's shortcut table lacked Ctrl+W, Ctrl+Q and wrote "Ctrl+Alt+1 / 2 /
  3 / 0" → completed, plus arrow-key nudges, number fields and edge strips; mutation (Ctrl+Shift+H removed from the
  guide) caught. FEATURE-FREEZE A02 claimed projects open "as a migration copy (U003)" — never built [false
  claim] → corrected. New `docs/v1/COMPLETION.md` (26 items: 23 done with automated verification, 2 partly, 1
  blocked) and `docs/v1/REGRESSION.md`; guide §13 lists what is not built or not verified.
- Results (Linux, fixture): self-test 245 passed, 0 failed, 0 skipped; freeze regression 75 passed, 3 by CI steps,
  3 manual, 0 failed.
- PR #29 CI round 1: core and app jobs green on all platforms; the release workflow's packaged self-tests failed on
  macOS (arm64 and x86_64) and Windows with one check each: "FREEZE C07 reset to detected restores the detected
  boundary" — the corner was 0.049 px from the detected one after the reset. Cause: the step before (H05) focused
  a corner coordinate field and left it; the number field committed its displayed text, rounded to 0.1 px, which
  moved the corner and marked the boundary edited — a real defect, also reachable by a user who only clicks into
  the field and away (on Linux the same rounding was 0.001 px, inside the check's tolerance) [real defect]. New
  check "FREEZE C04 a corner field focused and left without typing changes nothing": red first (260.6013 →
  260.6000, source auto → manual), then the number field commits only when its text changed: green, and C07 0.000
  px. 23 FREEZE checks.
- PR #29 CI round 2 (number field fix): green on all platforms; packaged tests: Windows installer 29 passed, 0
  failed, 0 skipped; macOS DMG 17 passed, 0 failed, 0 skipped.
- Final regression on the owner's scans (same build): polaroid_92 first failed "FREEZE C13" — one print on the
  scan, so ←/→ cannot step within it [my check's precondition] → split into "← / → step through the prints"
  (skipped with the reason on single-print scans) and "Shift+← / → step through the scans"; the 8-bit scan does not
  run the FK-010 16→8-bit checks, so the regression for scans other than the CI fixture runs with `--partial`
  (checks a scan does not apply to are listed as not run, not failed; CI keeps the strict mode on the fixture).
- img20260702_0005 (white frames on a white lid, 826 dpi): "FREEZE C06" failed — a corner pulled 8 px inside the
  detected corner (11.31 px away) snapped back to 5.38 px from it (check: < 4 px). The check takes the detected
  Outer as the paper edge; on white-on-white scans the detected Outer lies 2–18 px outside the paper by design
  (REAL-SCAN-GT §U012; here the first print's detected corner is ≈ 18 px left of the measured one), so the pulled
  corner is still outside the paper [premise of my check, not a regression: snapping is unchanged]. I tried a
  second design (reference = where snapping the detected Outer lands) — it failed on polaroid_92 instead (snapping
  the detected Outer moved it 9.5 px; from 8 px inside, 9.92 px) — snapping depends on where it starts on real
  scans, so neither reference is the truth without ground truth → the first design is kept, with its premise
  written next to it; the result is recorded in REGRESSION.md and as a known limitation in the guide (§4).
- Final results: fixture English and Chinese 247 passed, 0 failed, 0 skipped each, regression 75 passed / 3 CI / 3
  manual / 0 failed; polaroid_92 240 passed, 0 failed, 4 skipped, 1 not applicable, regression 0 failed;
  img20260702_0005 238 passed, 1 failed (C06, above), 5 skipped, 1 not applicable.

## 2026-11-12

### 21:50–22:30 — owner merged PRs #20–#29; PR #30; owner decisions
- The owner merged PRs #20–#29. #20–#22 targeted `main`; #23–#29 were stacked, each targeting the unit branch below
  it, so each was merged into that branch and their work did not reach `main` (checked with
  `git merge-base --is-ancestor`: U026, U022, U021, U024, U027, U028, U029 not in `main`) [my process: stacked PRs
  need retargeting after each merge]. PR #30 (`unit/U029-land`) merges `main` into the top of the stack (no
  conflicts, no content change; docs checks pass) and brings all of it to `main`. From now on every PR targets
  `main` directly.
- Owner decisions: RFC-0018 Q1–Q4 as proposed (U018 starts); the project licence is GPL-3.0 — taken literally as
  GPL-3.0-only, said so to the owner; graded Linear DNGs stay not read back and the message names a 16-bit TIFF,
  JPEG or PNG; signing and notarisation at the final release.
- This change: `TiffRead.LinearDngIsRefusedWithGuidance` now requires JPEG and PNG in the message, TIFF first —
  red on the old text (2 failures), green after (test_tiff_io 47 passed); the self-test check asks the same in
  English and Chinese. Licence: `LICENSE` is the FSF GPL-3.0 text (SHA-256 3972dc97…); README (both), About,
  Windows file properties, `licenses/README.md` (where the source of each version is), THIRD-PARTY-LICENSES, PRD,
  ADR-0011, acceptance matrix, mobile notes, reference audit, user guide.

### 22:30–23:40 — U018 (UX-05): library storage
- Scope from RFC-0018 (accepted) and PRD F16 A2/A4/A5/A6 (+A7 for the history and restore): core
  `fk/library.hpp`, app integration (menus, dialogs, lock, restore, recovery), self-test. Home page (U019) and the
  review workspace (U020) not in this unit.
- Core first: 21 `Library.*` tests written with the code, all green on the first build; the full core suite 242.
- App: New / Open / Import go through `win.replaceProject` (FK-001); `openProject` routes a library folder or a file
  inside one to the library (its catalog never opens as a loose project); a dropped library folder opens it.
  Recovery snapshots are keyed by the library id — an imported library keeps the project id (so its exports
  relink), and a key by project id would have mixed the project's and the library's unsaved work.
- Self-test `runLibrary` (10 checks) green on the first run in English and Chinese. While writing the "damaged
  catalog" check: the RFC's fixed restore order (`.bak`, then the newest history entry) restores the *older* state
  whenever the newest history entry is the last save (`.bak` is the save before it) [design error in my RFC] →
  candidates ordered by their own save time, `.bak` first on ties; new test
  `Library.TheMostRecentlySavedCopyIsOfferedFirst`; RFC §4 updated.
- The "New library" dialog snapshot showed "This folder does not exist" — the sandbox account has no Documents
  folder; a fresh real account can be the same → the default location is created when missing (only the system
  Documents folder).
- Disk: 2 GB free warning → removed my own old self-test outputs and benchmark corpora from the previous session's
  scratchpad and the build folders of merged units (u027, u028): 18 GB free.
- Results: core 243 passed; self-test (fixture, English) 257 passed, 0 failed, 0 skipped; `--scenario library`
  English and Chinese 10 passed each; text and layout Chinese 1× and 2× 7 passed each (0 problems, the new dialog
  included); docs checks, i18n (706 strings), format pass.

### 23:40–00:20 — U019 (UX-05): the Library workspace and its home page
- PR #32 (U018) opened; #30 and #31 green on all platforms.
- The home page needs a place: the two-workspace switch (UX-06 part 2) is built here — at the top of the left rail
  where "Project" was (the requirement's place), G / D, a fresh start opens the Library; editing single-key
  shortcuts and the Shift tap only act in Edit Photos; notices show in the Library workspace too.
- Cards read `library.json` only: the counts are recorded at each save (`counts`), `openedAt` is written when this
  instance takes the lock, the cover is the cover print's thumbnail written into `cache/` at save. Rename changes the
  name, not the folder (paths elsewhere stay valid), refused while another instance holds the lock.
- Core: 2 new `Library.*` tests (24), contract signatures. Self-test: 7 "U019 …" checks with real clicks (New Library
  button, Create, double-click on a card) and real keys (G, D, 3); the home page joins the FK-009 text checks.
  First run all green; the snapshot showed the card's "⋯" button nearly invisible on the cover → moved to the card's
  lower right corner.
- Results (Linux): `--scenario library` 19 passed; full self-test (fixture, English) 267 passed, 0 failed, 0
  skipped; docs, i18n (736), guide (53 shortcuts), format checks pass.

### 00:20–00:35 — PR #32 (U018) CI round 1: one Windows failure
- PR #32 CI: Windows app and release jobs failed one check, "U018 unsaved work of a library is recovered into the
  same library" (snapshot not found). Cause: the library's project path was built from `std::filesystem`
  (`…\Imported.fklibrary\catalog.fkproj` on Windows) while every other path in the app is Qt's form with `/`; the
  recovery list compared the two [my error, Windows only]. Fix: the path is `QDir(folder).filePath(...)`; the check
  compares cleaned paths. The failing check is the regression test (red on Windows CI, green after; Linux green
  before and after).

## 2026-11-13

### 00:35–01:40 — U020 (UX-05): inside a library
- Owner (22:22): package Windows and macOS downloads after all development and testing → U020, U021 part 2, then
  test packages from the last PR's CI.
- Core `fk/library_view.hpp` with its tests first (`LibraryView.*`, 5, green at once): fourteen sort keys, stable,
  missing values last both ways; filters; manual order renumbering. `LibraryMeta::capturedAt` (EXIF only).
- App: library grid model, view state (sort kept per list in `library.json`, written at once), info panel, rail
  folders and import / export, keys, single view with the print at proxy resolution, lazy previews with thumbnails
  cached in `cache/thumbs` (named by content and boundary), edit time and count on every undoable edit.
- Self-test (10 "U020 …" checks; twelve quarter-size 8-bit copies of the fixture in two folders), first run 27/2:
  - "opens without decoding every scan" — 12 of 12 decoded without the cache. A trace of the cells' requests showed
    one request per scan in turn: prints imported in the same second sorted by their place on the scan (every P01,
    then every P02), so the first 25 cells touched all 12 scans [my sort's tie-break; the virtualisation was right]
    → "added" ties use the catalog order; core test extended; now 9 of 12 decoded cold, 1 with the cache.
  - single view → went to a wrong print: the cell index was a QML binding computed under the previous sort
    [real defect] → indexes are read again after every rebuild of the list (`libraryViewChanged` from the
    rebuild); 29/29.
  - The U019 card check now expects the library's grid (entering no longer switches to Edit Photos) and clicks
    "All Libraries" first.
- The snapshot showed the star buttons empty (a tool button has no text) → stars drawn as text; placeholder colour
  of the search field.
- Full self-test (fixture, English) 277 passed, 0 failed, 0 skipped. The library workspace joined the FK-009 text
  checks (grid, single, scans list, limited to a scan and a folder; dark and light; 1100×700): planned for 1100 px,
  the filter row would have been 30 px too wide with the "shown" count and the scan / folder chips → chips on a row
  of their own, the search field fills what is left, the count only on wide views; English and Chinese 9 passed,
  0 problems. Core suite 250 passed.

### 01:40–02:20 — U021 part 2 (UX-06): the two workspaces divide the work
- PR #34 (U020) opened; #32 and #33 green on all platforms after U018's Windows fix.
- Shared selection and "back to the same print" were done in U020. Here: Edit Photos' rail loses "Open…" (now
  "Libraries…" back to the Library workspace); the Library rail's Manage section gains "Open Project…" and
  "New Project"; a project opened or created from the Library workspace opens in Edit Photos; the freeze list's
  A02/A03 entry points updated; every command remains in the File menu.
- Self-test: three "U021 …" checks. First run 31/1: the state-kept check used "detect again" as its running job,
  and detecting again replaces the edited print by design (new prints, new selection) [my check's design] → an
  export is the running job; 32/32.
- With this all 26 items are built and verified automatically; the next step is the owner's real-machine test
  with the packages of PR #35's release workflow.

### 02:20–02:50 — PR #34 (U020) CI round 1: one Windows packaged-test failure
- PR #34 CI round 1: the Windows release job's packaged self-test failed one check (only the count was in the log:
  the packaged GUI program's lines go to the debugger) → the job log reproduced locally with the release workflow's
  own scan (`fkfixture --seed 5`): its quarter-size copies have two prints each, 24 prints fit on a 1440×900
  screen, so "only on-screen cells exist" could not hold [my check's precondition, not a defect]. The check now
  shrinks the window to 1100×700 for the measurement and allows one decode per scan on screen plus the selected
  one: seed 5 — 6 decoded of 12, 12 cells of 24; seed 3 — 4 of 12, 12 of 36. The Windows smoke step now sets
  `QT_FORCE_STDERR_LOGGING=1`, so a failing check is named in the log.

## 2026-11-17

### 11:23–11:50 — 0.8.0-alpha.5: quitting while thumbnails load hung (PR #34 macOS CI)
- Req: UX-05 (U019/U020 background thumbnails), UX-12
- State: #30–#33 merged on 2026-11-13; #34 and #35 open. #34's "App macos-arm64" job had been cancelled after 90
  minutes: its log shows the MinIsWhite 8-bit self-test "passed" at 06:09:39 and nothing more until the timeout at
  07:32 — the process never exited (the 16-bit run's start-up lines never appeared). #35 (a superset) passed the
  same job in 12 minutes, so the hang is intermittent.
- Cause (confirmed by a test that fails first): `ThumbProvider::requestImage` read thumbnails on the UI thread with
  `Qt::BlockingQueuedConnection`. Since U019/U020, `Image { asynchronous: true }` (home page cover, grid cells,
  single view) calls it on QML's image loader thread; at quit the engine's destructor waits for that thread on the
  UI thread (`QQuickPixmapReader::~QQuickPixmapReader` → `wait()`, Qt 6.8 sources), so a request in flight then
  never returns. Repeating the MinIsWhite scenario 25 times locally did not hang (needs a request in flight at the
  exact moment) → deterministic check instead.
- Red: new self-test check "U020 a thumbnail request from the image loader thread gets the thumbnail, and gives up
  when the app quits" with a no-op `stopServing()`: `--scenario library` 32 passed, 1 failed — "gave up 0 (3005 ms
  after stop)".
- Fix: the request is queued and waited for in 50 ms steps and gives up once `stopServing()` was called; `main`
  calls it from a guard declared after the engine (destroyed before it, on every way out). Files:
  app/src/ImageProvider.{hpp,cpp}, app/src/main.cpp, app/src/SelfTest.cpp; AGENTS.md T27; VERSION 0.8.0-alpha.5;
  CHANGELOG, release notes v0.8.0-alpha.5, USER-GUIDE version lines, COMPLETION, TRACEABILITY, PROGRESS.
- Green: `--scenario library` 33 passed (same picture 279×332; gave up 10 ms after stop); full self-test (seed-3
  fixture, English, Linux offscreen) 282 passed, 0 failed, 0 skipped. check-format, check-docs, check-claims,
  check-i18n (803 strings), check-repo, check-guide, check-icons, check-no-network, check-licenses: all pass.
- Pushed to #35 (its release workflow builds the owner's test packages). Result: done locally; CI pending.

### 11:50–12:25 — PR #35 CI round 1 for 0.8.0-alpha.5; Windows download blocked by Chrome
- CI run 44139934440 and release run 44139934203 (ed275c9): Linux and Windows jobs green at once; the three macOS
  jobs were cancelled after 15 minutes in the queue — annotation "The job was not acquired by Runner of type hosted
  even after multiple attempts" (GitHub macOS arm64 capacity, not the code) → re-ran the failed jobs: all green.
  Release: Windows packaged self-test 282 passed, installer tests 29 passed; macOS packaged self-test 275 passed,
  7 skipped (native menu-bar shortcuts, unreachable offscreen), DMG tests 17 passed.
- PR #34's timed-out macOS app job re-run: success; #34 and #35 both "clean".
- Owner: Chrome refused the Windows artifact ("此文件包含危险内容"; unsigned, new file without reputation) → allow it
  in chrome://downloads or use Edge/Firefox; compare `Get-FileHash` with SHA256SUMS.txt. Code signing (owner: at the
  final release) is the lasting remedy.
- Acceptance guide for the owner written as a Claude doc (checklist A–G with a result column).
- (Written down again on 2026-12-08: the first copy was committed only locally and was lost with that environment.)

## 2026-12-08

### 23:25– — 1.0.0-rc.1: all PRs in one version for the acceptance
- Req: UX-12, FK-014
- State: no repository activity since 2026-11-17; #34 and #35 open, CI green, "clean"; alpha.5 packages valid until
  2027-02-15; the owner's checklist not filled in yet.
- Owner (2026-12-08 23:25): put all PRs into one version, then a complete acceptance guide — the source files and
  devices it needs (one Windows desktop, one Windows laptop, one Mac mini), each step down to the screen and the
  button, a table to fill in, and what comes after the acceptance.
- Done: VERSION 1.0.0-rc.1 (no code change from 0.8.0-alpha.5), CHANGELOG, release notes v1.0.0-rc.1 (changes since
  the last public release v0.6.0-alpha.1), USER-GUIDE version lines, COMPLETION, PROGRESS. Plan: push to #35, CI,
  merge #34 → #35, publish v1.0.0-rc.1 from `main` (release workflow, publish), then the acceptance guide.

## 2026-12-15

### 18:38– — F17 pro polish, wave 1 (owner away; delegated)
- Owner brief: polish in the design language of the reference catalog/raw editors (principles only, IP rule in
  PRD/F17), optimise what is worth it, test and fix every bug, archive first; many agents allowed; local compute and
  GitHub allowed; never touch the owner's other files.
- Archive: branch `archive/1.0.0-rc.1` (7630477); tag pushes are refused by the session's proxy.
- Toolchain in the cloud VM (2 vCPU, 7 GB): deps superbuild; Qt 6.8.3 qtbase/qtshadertools/qtdeclarative from the
  GitHub mirrors (no OpenGL → software Qt Quick), 1 h 35 min. Baseline on main: core 252/252, self-test 282/282
  (software renderer). The owner allowed CI artifact downloads (blob host) so macOS CI screenshots can be read.
- Research and audits (read-only agents): design spec (docs/design/pro-polish-spec.md), logic audit (31 bugs, 5
  high), QML audit (50 findings, 3 bug-high), performance audit (top 8 + correctness risks). PRD/F17-pro-polish.md
  written from them (A1–A25, units U030–U039).
- Wave 1 merged into `unit/U030-polish` (each unit PR green on Linux, macOS, Windows first): #36 U030a tokens v2 +
  literal check; #37 U039b re-detection keeps prints / confirmations / read-only guard; #38 U039c lifecycle and
  output; #40 U039a core file safety, paths, long paths; #39 U039d UI behaviour bugs. Conflicts resolved by hand
  (bug log rows, self-test run order, rotateUpright guard + no-op turn, toasts: U039d's id-keyed version).
- Merged tree, local: core 280/280; self-test 363 passed, 0 failed; all repository checks pass. Draft integration
  PR #42 (unit/U030-polish → main) for CI on the whole.
- Traps added: T28 (QML `on…` properties are handlers), T29 (git stash is shared across worktrees).
- Wave 2 started: U031 workspace switch + activity, U032 panels/fields, U033 ratings/labels/HUD, U034 library bar +
  loupe, U036 dialogs/home/Tab, U038b app performance; running from wave 1: U038a core performance, U038c canvas.
- Mac mini: the owner linked the desktop app on it, but the session's device link still points at the owner's
  Windows PC (busy with research — not touched); it switches at a turn boundary.

## 2026-12-16

### 00:00– — F17 wave 2 integrated; budget cut to at most 3 agents
- 2026-12-15 22:34 the owner asked to reduce the swarm to normal use, at most 3 agents at once. Running agents were
  told to wrap up; each opened its PR and stopped.
- Merged into `unit/U030-polish` (local build and full self-test after each merge; conflicts by hand): #41 U038a core
  performance; #44 U033 ratings/labels/flags/HUD; #45 U031 workspace switch + activity indicator; #46 U032 panels,
  right rail, number fields; #43 U038c canvas speed + surround; #47 U038b app-side performance; #48 U036 dialog
  buttons, home page, Tab keys; #49 U034 library bar, empty states, single view (loupe).
- Bugs found while integrating (BUGLOG ST-INT-1…6), each with a check: the Lanczos fast path still cut columns at
  64 taps (core red on all OSes after U038a + U039a); undefined bound to the prints-per-scan spin box; after U038b
  the edit workspace's filmstrip and scan list, alive behind the library, made a library without its cache decode
  every scan; U034's overlay drew ★ text; order effects in the self-test (a saved open section, scrubbable fields
  read-only until clicked, the text scenario's label-column check without a print); two selected rows in the
  libraries list on the home page.
- Merged tree, local: core 295/295; self-test 470 passed, 0 failed, 0 skipped; text scenario 35/35 in zh_CN 1×,
  zh_CN 2× and en 1.5×; freeze list 75 passed + 3 by CI steps + 3 manual; all repository checks. CI on #42 at
  61c433c: all jobs green on Linux, macOS and Windows, both packages built.
- Visual review of the merged snapshots (edit, library grid, single view, home in both themes, dialogs, 1100 px):
  one bug (ST-INT-6); the stray chevrons in the 1100 px snapshots are software-renderer residue, not items (T30).
- Wave 3 (2 agents): U034b library grid cell (spec §4.6), U038d thumbnails off the UI thread (U038b's open item).

### 01:35–03:30 — F17 waves 3–4 (owner allowed 7, then 10 agents for a limited time)
- Merged: #51 U034b library cell; #50 U038d thumbnails off the UI thread; #52 U043 guide + rc.2 notes; #53 U040
  edit-workflow bugs (3 medium); #54 U041 library-workflow bugs (2 medium); #55 U042 Chinese / 2× / light / keyboard
  (4 bugs + 回导 wording); #56 U038e composite re-blend (≈ 0.21 s from 1.2–1.4 s); #57 U035b filmstrip under the
  single view; #58 U044 large-scan scenario (not yet run); #59 U048 rc.1 compatibility (no incompatibility); #60
  U047 review (1 low); #61 U046 malformed TIFF (1 medium fixed, 1 medium open).
- Integration fixes: ST-INT-7 (library Tab hid the workspace switch and activity indicator); the loupe zoom checks'
  pointer moved off the clamp zone once the filmstrip made the view shorter; FK-005's preview step given room for
  four previews (ST-INT-8); the light-theme cell gap back to white (a dark gap failed the ring's 3:1 contrast);
  braces for -Wdangling-else in the new TIFF test.
- Disk: 98 % full at 02:19; deleted only merged units' build/scratch dirs and my own old self-test outputs (36 GB).
- Complete stack, local: core 310/310; self-test 520 passed, 0 failed, 0 skipped. VERSION 1.0.0-rc.2, CHANGELOG,
  release notes filled in.
