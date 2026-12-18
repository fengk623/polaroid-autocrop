# PROGRESS

Read this first after any interruption. Newest entry on top.

## Current state
- 2026-12-18: U071 on `unit/U071-raw-openmp` (#124, efficiency step; stability came first with U070). LibRaw is built with OpenMP where the compiler has a runtime (GCC, MSVC; `cmake/deps/libraw/CMakeLists.txt`, option `FK_LIBRAW_OPENMP`); macOS stays on one thread. Three Fuji X-T4 RAF (26 MP): open 12.1 / 12.0 / 11.8 s → 4.1 / 4.1 / 3.8 s on the 4-vCPU cloud VM, `fkcli detect` 16.2 → 8.1 s, peak RSS 478 → 549 MB; developed pixels bit-identical before/after and at 1, 2, 4 threads; detection JSON the same (PERFORMANCE-BUDGET.md §3.7). New `CameraRaw.SamePixelsOnOneThreadAndOnMany`. Damaged RAF copies (6 cut, 9 with random bytes) end as before (refused with a message or opened), no crash. Windows package: `vcomp140.dll` copied by `tools/release/package-windows.sh` and required by `tools/release/check-package.py`. Core tests 355/355; `io` label 106/106 under ASan + UBSan. Local build trap: the superbuild does not re-run LibRaw's patch step when only `cmake/deps/libraw/CMakeLists.txt` changes; delete `build/deps/libraw-prefix/src/libraw-stamp/libraw-patch_disconnected` (and `-configure`, `-build`, `-install`, `-done`) or rebuild the dependencies. Windows and macOS: by CI only.
- 2026-12-18: `tools/qa/` (backend thread): the sweep scripts of test rounds 4–5 (`single-print-crops.py`, `scaled-copies.py`, `detect-report.py`; `TEST-PLAN.md` §3). Checked at 026872f on the cloud Linux VM: the generator reproduces the files of the rounds byte for byte; `detect-report.py` gives the reported numbers (single-print crops right 304 of 360 at faf64ec, 292 at 026872f, 26 worse / 14 better; 40 corpus files unchanged). Not wired into CI.
- 2026-12-18: U070 on `unit/U070-malformed-images` (stability first, Scott 14:45 UTC: functionality = stability > efficiency > size). New `ImageMalformed.*` (4 tests, `tests/core/test_image_malformed.cpp`): PNG 8/16-bit, JPEG, WebP lossless/lossy/extended, Linear DNG and a mosaic DNG through LibRaw (as `.dng` and `.nef`), each cut at ~60 offsets, 120 copies with random byte damage (seed 70; `FK_MALFORMED_TRIALS` for more) and absurd header sizes. Found #123: a 3.4 kB JPEG with a damaged size field (60000 × 60000) took 16.5 s and 10.3 GB RSS to refuse, a 758 kB one (20000 × 20000) 1.6 s and 1.15 GB; a 16 kB PNG header reserved 21.6 GB. Fix: the TIFF guard of ST-U046-2 (pixels ≤ 4096 × file size + 64 MB) is shared by PNG and Huffman JPEG, and JPEG decoding stops at the first missing-data warning; both JPEGs now 0.0 s and 12 MB. Red → green: `AbsurdDimensionsAreRefusedBeforeAllocating` peak 21600000000 and 10800000000 B, 15.1 s → < 256 MB, 12 ms. `-DFK_SANITIZE=ON` (ASan + UBSan) and CI job `sanitizers`: core tests 353/353 under the sanitizers (5 min 40 s on the 4-vCPU cloud VM, `-j2`), 20000 damaged copies of each of the 10 samples clean (241 s). Core tests 353/353, `-DFK_WERROR=ON` clean (not with the sanitizers: GCC 13 reports false `maybe-uninitialized` in `<regex>`). Not changed: lossless WebP has no smallest size, its 16384 × 16384 ceiling bounds the buffer (~1 GB); a Linear DNG cut inside its last tag value (white level) still opens with all pixels. Round 6 retest of 7f183db: 273 corpus scans unchanged, real Polaroid crops 68/68, regression #122 filed (single print with a 2 % margin cut into two Instax Mini, crops 316 → 297 of 360).
- 2026-12-18: #105 fix on `unit/U068-split-perf`: `splitByHull` ranks cuts of equal score in a chosen order (most parallel to the blob first, then the other part nearest to a card, then search order; `std::stable_sort`), so the result no longer depends on the standard library. Chosen from 6 orders by fixture ground truth, Linux, before → after: 148 scans of touching prints (515 prints): count right in 135 → 135, bad prints 73 → 71, prints with outer slack > 8 px 49 → 47, prints cut 27 → 28; 120 corpus scans (seeds 5/11/29): unchanged (107 count right, 48 bad). 273-file comparison with 5bbbe17: 2 results change (untagged copy of the #104 scan: 4 → 3 of 4 prints, now the same as its tagged TIFF; one `--touching` scan: other boxes, still 3). ctest `detect_split_tie_order` red (bad prints 1, slack 14.9 px) → green (0, 6.87 px); `detect_split_blob_time` asserts 3 prints again. Core tests 346/346, also under ASan + UBSan; `-DFK_WERROR=ON` clean. Windows and macOS: by CI only.
- 2026-12-18: #105 found by the CI of U068: the #104 scan gives 5 prints on Windows, 3 on Linux and macOS (truth 4). `splitByHull` ranks cuts with `std::sort` on the score alone and many scores are equal, so the standard library decides which cuts are refined. `detect_split_blob_time` accepts 3–5 prints until #105 is fixed (time check unchanged: Linux 2.89 s, macOS 3.12 s, Windows 4.67 s on CI). Next: choose a tie-break by fixture ground truth.
- 2026-12-18: U068 #104 (backend thread) on `unit/U068-split-perf` (on U067 5bbbe17): the split search for prints that touch into one blob no longer rebuilds two hulls of all boundary points per refined cut. One 200 dpi A4 scan: stage A 35.4 s → 3.0 s; 273 scans (3 corpora tagged + untagged, 30 touching): detection JSON byte-identical, summed time 312.7 s → 147.2 s (`PERFORMANCE-BUDGET.md` §3.6). ctest `detect_split_blob_time` red (36.2 s, budget 10 s) → green; core tests 345/345; `-DFK_WERROR=ON` Release build clean. Not run here: the Qt app and its self-test (no Qt in the cloud container), macOS, Windows.
- 2026-12-18: #95 (Windows test) untrusted DPI tags: resolution measured from the prints by a stage-A scale probe (≈ +0.2 s per guess, ≈ 3 s worst case on a small scan); corpus eval unchanged (bad prints 13, missed scans 3 before and after). #96 (decoys): candidates with low_contrast + inner_prior_fallback and no frame_not_visible are dropped; synthetic phone-photo decoy test red→green; corpus eval unchanged (seed 11: bad 13 / missed 3 / recall 0.846; seed 29: bad 12 / missed 3 / recall 1.0). #99 (backend test, regression of #95): print_fills_scan no longer scores in the probe nor stops it; the issue's seed-5 corpus as untagged PNG: 12 → 1 scans differ from the tagged TIFF (the 1 is scan 23, whose tagged TIFF is already wrong: 2 of 4 touching prints); new fkfixture --dpi-tag and ctest detect_untagged_a4 red→green. #100 cut-off JPEG refused (libjpeg damage warnings kept), #101 EXIF orientation (checked against Pillow exif_transpose, all 8) + EXIF dpi, #102 neutral message for non-images. #103: SOS-parameter and progression warnings no longer count as damage. #99 follow-up: a guess backed only by inner_prior_fallback prints is checked against the full pass at the A4 estimate; seed 5 (300/400/600) and seed 11 (200/300/800) corpora, 80 scans, tagged vs --dpi-tag 0: same print count in 79, dpi within 1.3 %; the 80th (seed 11 scan 20) finds 4 of 4 untagged vs 3 tagged. #107: polaroid_22/23 and scaled copies of 93/94 → polaroid_600 (were instax_square / instax_mini parts); all 29 real samples right; untagged corpora seed 5/11 and seed-11 eval identical to faf64ec. #97 (patterned frames, friend's product shots): 491/494 → polaroid_round, 492/496 → polaroid_600, outline within ~0.4 mm of the card edge; all 29 real samples right; seed-11 eval unchanged except scan 38 (one more low-visibility print found). Real samples (testdata/real-2026-12, 29 files): 19/19 of Scott's single prints → 1 typed print (was: 13 of them fell back to the 72 dpi tag after #99); 6/6 decoys → no print (was 1–5 fake prints each); friend's patterned 491/492 → none (#97 open), 494/496 → 1. New ctest detect_real_samples (5 files in tests/data/real, ≤1 MB each). Decoys downscaled to 1000–2000 px can still give one typed fake (32820036, 32840025): open. #104 (37 s stage A on one scan) goes to the backend thread. #96 real decoys and #97/#98 need the real samples.
- 2026-12-18: U067 F01 JPEG/PNG scans on `unit/U067-formats` (on U066): `openScan` sniffs content, PNG/JPEG decoded whole behind the TiffSource interface; app, CLI tools, Import Scans/drop/Import Folder use it; names in Chinese, Japanese, English, emoji tested (`OpenScan.PngAndJpegScansWithUnicodeNames`, self-test "F01 U067 …"). Owner chose common formats + linear DNG: WebP (libwebp 1.6.0), HEIC (OS decoders), Linear DNG (SubIFD, levels, camera profile); no-print scans show a warning triangle on the scan-list thumbnail instead of a toast.
- 2026-12-18: U066 F12 working color space on `unit/U066-colorspace` (on U065): Settings ▸ Working color space
  (Follow the scan / sRGB / Display P3 / Adobe RGB / ProPhoto RGB) converts every export once at write; Settings ▸
  No profile: read as (default sRGB) with a per-scan choice in the right rail; export plan warnings (smaller space,
  8-bit ProPhoto). Core: Profile::displayP3, standardProfile, ColorPolicy::sourceIcc, ScanRecord::colorReadAs.
  Local core ctest green (Linux); app gate = CI. Next: more scan formats (owner's choice pending), patterned-border
  prints.
- 2026-12-18: U065 F18 UI languages on `unit/U065-language` (from `unit/U030-polish`): Settings ▸ Language offers
  System / 简体中文 / 繁體中文 / English / 日本語 (after restart); first-draft zh_TW and ja tables (1012 entries each,
  to be reworded by the user-friendly pass); per-language CJK UI fonts; check-i18n covers all tables and
  placeholders; CI text scenario adds zh_TW and ja. Next: F12 working colour space (owner's decision pending),
  JPEG scans and patterned-border prints (owner's friend's samples).
- Correction 2026-12-18: v1.0.0-rc.1 was never published — `main` has VERSION 1.0.0-rc.1, but the release workflow's
  publish run was not made, so there is no tag or GitHub release. The latest published release is v0.6.0-alpha.1.
- 2026-12-16: F17 pro polish integrated on `unit/U030-polish` (draft PR #42 → main) as 1.0.0-rc.2: units U030–U048,
  PRs #36–#61. Local: core 310/310, self-test 520/520, text scenario in zh_CN 1×/2× and en 1.5×. Next: CI on #42, the
  owner merges #42, the release workflow makes the test packages, then the owner's acceptance on his machines.
  The large-scan
  scenario (U044) ran at integration: 6/6, numbers in PERFORMANCE-BUDGET.md §3.5.
- v1.0 work runs unit by unit (docs/v1/PLAN.md, docs/v1/UNITS.md); the per-step log is docs/v1/WORKLOG.md.
- 2026-12-08: all 26 items built and verified automatically. The owner asked for all PRs in one version before the
  real-machine acceptance: #34 U020 and #35 (U021 part 2, the 0.8.0-alpha.5 quit fix, 1.0.0-rc.1) merge into `main`,
  which is published as the pre-release v1.0.0-rc.1. Next: the owner's acceptance (HV-01…HV-10), fixes as rc.2 if
  needed, then 1.0.0 with signing and notarisation.
- Baseline: v0.5.0 = merge of PR #2 (`ce93e05`).
- Last full test run: 2026-10-30, Linux local (core 135 + 3 known-issue WILL_FAIL, app self-test with 7 known issues
  reproduced); CI three platforms green on PR #2.
- Blockers: owner's 679 MB scan not transferable; owner's installed package version unconfirmed (docs/v1/BASELINE.md).

## Log
### 2026-10-30 — v1.0 Stage A / U001
- Requirements (26 items) received, plan reviewed (12 changes) and re-issued as docs/v1/PLAN.md; unit-based
  authorisation. Reproductions on real scans, known-issue tests, build provenance, release pipeline for
  pre-releases. Details in docs/v1/WORKLOG.md.
### 2026-10-30 — version 0.5.0
- First public build renumbered 0.1.0 → 0.5.0 at the owner's request (VERSION, release notes, CHANGELOG, PRD §7).
  The unpublished 0.1.0 draft release is superseded.
### 2026-10-28 — CI green, real-scan app run
- Real 6213 × 7482 scan opened at 10 % and was cut off: the canvas fitted before the proxy existed. Fixed;
  self-test now checks that the whole scan is visible at fit.
- Windows canvas converts to the primary monitor's ICC profile; `--live` self-test for HV-02/03 captures;
  self-test keeps its settings in its own folder.
- CI: separate deps caches for core/app (T17), Windows CMake prefix paths via `cygpath -m`.
### 2026-10-28 — Phase 3 (app) and Phase 6 (release pipeline)
- Qt Quick app (`app/`): AppController singleton, JobRunner lanes, ScanCanvas (proxy pyramid + full-resolution
  detail, contract overlays, handle editing, composite compare), rails/filmstrip/menus (macOS native menu bar,
  in-window menu elsewhere), dialogs for export / relink / final / templates / settings, zh_CN translation
  (478 strings, `tools/check-i18n.py` in CI), self-test covering import → detect → export → relink → final
  (bit-exact round trip) → synthetic frame → project round trip.
- TIFF error messages now keep numbers in `detail` so the message itself is translatable.
- CI `app` job (Linux/macOS/Windows, Qt 6.8.3, self-test); `release.yml` builds a universal DMG and a Windows
  installer (Inno Setup) + portable ZIP, smoke-tests them, publishes with SHA256SUMS and release notes.
- Docs: README (en/zh), docs/INSTALL.md, docs/release-notes/v0.1.0.md, RFC-0010/0011 implementation notes.
### 2026-10-28 — real scans (HV-01, partly)
- Owner's 5 test scans (kept outside the repo): fixed single-print scans (whole scan = print), effective-DPI estimate (803→826), wider inner search with real-edge preference, scan-edge penalty softened to "check recommended". 136/136 tests pass; synthetic eval unchanged.
- CI: macOS/Windows build failures on phase-2-core; raw job logs are not reachable from the dev sandbox, so CI now emits build/test errors as annotations (`tools/ci-annotate.py`).
### 2026-10-28 — Phase 2 (core)
- fkcore: TIFF source (strips/tiles/scanlines, LRU strip cache, sequential decode for single compressed strips — trap T10), sinks (TIFF/BigTIFF/Linear DNG/PNG/JPEG, temp→rename, never overwrite), colour (lcms2, NOOPTIMIZE for 16-bit — T11), metadata/XMP/privacy, geometry, OutputStage, export, composite, synthetic frame, relink signatures, projects/sidecars/templates.
- Detection: hysteresis mask, card test with tight size tolerance (T12), hull splitting of touching/offset prints, faint-frame search, conservative expansion for invisible frames, stage B with shadow-proof profiles (T13) and locked sides for touching neighbours, gradient-based inner edges.
- Eval (24-scan corpus): cuts 0, visible missed 0, slack median 1.18 px / P95 1.77 / max 8.0, inner median 0.08 px, type/orientation 100 %, low-confidence recall 100 %. 10 black-on-black prints missed with count warning (documented limit).
- Perf (2 vCPU VM): 1600 DPI A4 16-bit 1.68 GB — detect 18 s, peak RSS 322 MB; buffered upright export peak RSS 558 MB.
- Tests found and fixed: sidecar stem regex had unbalanced parentheses; robust line fit failed with gross outliers (LMedS init); 2 touching minis accepted as one Instax Wide.
### 2026-10-28 — Phase 0 + Phase 1
- Cloned PhotoFrame (02807a0) and SpektraLab (fd891c6) outside the repo; audit notes → `docs/reference-audit.md`, `docs/ui-reference.md`.
- Dev sandbox facts: apt/pip/npm blocked; GitHub git + release downloads work → dependency superbuild from pinned tags; host Qt 6.8.3 built from GitHub sources (minimal modules) for local UI tests.
- Wrote PRD overview + F01–F15, ADR-0001…0014, RFC-0001…0016, API-SPEC-core, CONTRACT-ui-core, TEST-PLAN, PERFORMANCE-BUDGET, RELEASE-CHECKLIST, SECURITY-PRIVACY, THIRD-PARTY-LICENSES, docs/*.
- Next: CMake skeleton + CI skeleton (Linux/macOS/Windows build an empty core), then Phase 2.
