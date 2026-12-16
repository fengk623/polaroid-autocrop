# FrameKeeper performance audit (read-only, 2026-12-15)

Scope: `core/`, `app/src/`, `app/qml/` on `main`. Nothing was built or run (the machine was compiling Qt). Every
number below is an **estimate** from reading the code, plus the rates measured in `PERFORMANCE-BUDGET.md` §3. It is
not a measurement, and per AGENTS §3.8 none of it may be written into PERFORMANCE-BUDGET.md until it has been measured.
Each item says how to measure it.

## 0. Reference inputs and rates used for the estimates

| | (A) 1200 DPI 4-up | (B) A4 1600 DPI |
| --- | --- | --- |
| Pixels | 10 000 × 7 000 = 70 Mpx | 13 606 × 18 709 = 254.6 Mpx |
| 16-bit RGB raw | 420 MB | 1.53 GB |
| File (LZW, 16-bit scans barely compress; the 1200 DPI A4 reference file was larger than raw) | ≈ 420–470 MB | ≈ 1.5–1.7 GB |
| Proxy scale `s` (`buildProxy`, long side 3000) | 4 → 2500 × 1750 = 4.4 Mpx | 7 → 1944 × 2673 = 5.2 Mpx |
| Proxy float RGB / Lab copy / display RGB32 | 52 / 52 / 17.5 MB | 62 / 62 / 21 MB |

Rates (assumed, consistent with §3 of the budget):
- **libtiff LZW 16-bit decode ≈ 170–190 MB/s per core.** Derived from §3: detection on 1200 DPI A4 (859 MB raw, decoded
  twice: proxy and stage B) took 10.3 s; on 1600 DPI A4 tiled (1.53 GB × 2) it took 18 s. So one full decode of
  (A) ≈ 2.2 s and of (B) ≈ 8–9 s.
- **SHA-256 (`core/src/sha256.cpp`, portable scalar C++) ≈ 250–400 MB/s.** With SHA-NI (x86: AMD Zen and later,
  Intel Ice Lake / Alder Lake and later) or ARMv8 SHA2 (every Apple Silicon Mac), it is ≈ 1.5–2.5 GB/s. One full-file
  hash of (A) therefore takes ≈ 1.4 s now and 0.2–0.3 s with hardware SHA; for (B) it is ≈ 5 s now and 0.7–1 s.
- **LittleCMS:** an unoptimised pipeline (`cmsFLAGS_NOOPTIMIZE`) runs at ≈ 60–120 ns/px; an optimised 16→8-bit
  transform at ≈ 10–25 ns/px.
- **Lanczos-3 (`pixel_ops.cpp`):** ≈ 0.4–0.6 µs per output px per thread at kscale = 1. About half of that is the 24
  `sin()` calls per pixel.

---

## 1. Ranked optimisations

Ranking = user-visible benefit ÷ risk. A "≈" figure is an estimate; "now" means the current code.

### #1 Make full-file SHA-256 fast and keep it off the critical path
**Where**
- `core/src/sha256.cpp:28-63` (scalar `Sha256::block`), `:126-148` (`sha256File`, 1 MiB fread loop).
- Import: `app/src/AppController.cpp:1913`, where `fingerprintFile(path, full=true)` runs serially *before*
  `buildProxy` (`:1914`).
- Every scan open: `AppController.cpp:2059-2071`, where `verifyFileIdentity` (`core/src/project.cpp:168-188`) hashes
  the whole file whenever `fullSha256` is known, serially, before the proxy is decoded.
- Every composite preview: `AppController.cpp:3041`. `ScanGuard()` is constructed fresh for each request, so its stamp
  cache is always empty and the whole scan is hashed again. `:3056` then hashes the whole graded file.
- Every export: `core/src/output_stage.cpp:270` (pixel hash per row), `:285` `verifyOutput`, which re-decodes the file
  and hashes the pixels again (`:74-81`), and `:292` `sha256File(output)`. That is 3 SHA passes per output.
- Final export: `AppController.cpp:4294`, the graded file's SHA.

**Now (A / B):**
- Import: +1.4 s / +5 s before decoding even starts.
- Each scan open (detect lane): +1.4 s / +5 s.
- Each composite preview: +1.4 s / +5 s for the scan, plus ≈ 0.4 s for a 120 MB graded file.
- Each export of a 20 Mpx 16-bit print (≈ 120 MB): ≈ 1.2 s of SHA.

**Change**
1. Hardware SHA-256 behind runtime CPU detection: x86 `cpuid` leaf 7 EBX bit 29 with
   `__attribute__((target("sha,sse4.1")))` intrinsics (MSVC needs no flag), and ARMv8 `vsha256hq_u32` (Apple Silicon
   always has it). The scalar code stays as the fallback. A small public-domain implementation can be vendored (the
   SHA-Intrinsics style); check `tools/check-licenses.py`.
2. Overlap the hash with the decode. In `startDetect` and `loadPreview`, run `sha256File` on a second thread
   (`std::async` inside the job) while `buildProxy` decodes. In `loadPreview`, nothing is shown until both finish and
   the hash matches. In startDetect, the import fingerprint is kept only if the `FileStamp` taken before and after
   both reads is unchanged.
3. In `OutputStage::finish`, run `sha256File(output)` concurrently with `verifyOutput`.
4. Composite preview: reuse one long-lived `ScanGuard` per scan (stamp-validated), owned by the controller, instead of
   `ScanGuard()` per request. Within a session, this extends the stamp rule that RFC-0009 already accepts inside a
   job.
5. Optional, **policy change** (needs an RFC-0009 amendment): a session-level "verified at stamp X" map, so that
   re-opening a scan whose size and mtime-ns are unchanged skips the full hash. A same-size, same-mtime, mid-file edit
   would go unseen until the next session. Recommend it only together with 1–3.

**Gain**
- Hash cost drops 5–8× (1.4 → 0.2 s for (A), 5 → 0.8 s for (B)).
- With overlap, a scan open costs max(hash, decode) instead of their sum: (A) 3.6 → 2.2 s, (B) ≈ 14 → 9 s. It falls
  further with #4.
- Composite preview: −1.4 s / −5 s per request.
- Export: −0.8 to −1 s per print.

**Risk:** low. The digest must stay identical: test with NIST vectors, random lengths and chunkings against the scalar
path, and run both paths in CI. Overlap requires the FileStamp before/after check, which also fixes correctness risk R6.

**AGENTS §4:** unaffected. Reads only; source files are untouched.

**Measure**
- Add `fkcli bench sha <file> [--impl scalar|hw]` to report MB/s.
- Extend `fkcli perf` with `--stages`: quickHash, fullHash, proxy, stageA, stageB, and per-export read / resample /
  encode / pixelHash / verify / fileHash.
- Run on fkfixture (A) and (B) scans (LZW strips and 256² tiles).
- Self-test check "import hashes the whole scan" must keep passing (freeze A03).

### #2 Show the scan as soon as its proxy exists (progressive first preview)
**Where:** `AppController.cpp:1877-2042` (`startDetect`). The display image is converted at `:1933-1937` *after*
`detectPrints`. It is only put on screen in `done` (`:2001`), and the canvas stays empty in state "detecting" until
then.

**Now:** time to first preview after import = quick hash + full hash + proxy decode + stage A + stage B.
- (A): 1.4 + 2.2 + 0.3 + ≈ 2 ≈ **6 s**.
- (B): 5 + 9 + 0.5 + ≈ 8 ≈ **22 s**.

**Change:** right after `buildProxy` succeeds, convert the display image in the job and post it to the UI thread with
`QMetaObject::invokeMethod(queued)`. The post sets `r.display` / `r.thumb` / `r.proxyScale` guarded by
`sameProject(snap) && findScan`, and emits `scanImageChanged`. The state stays "detecting" (no boxes). `done` then
applies the items as now. The FK-011 display-profile check (`currentDisplayProfile().id`) applies to the early post
too. Use the same `JobSnapshot` so a removed or replaced scan never receives the image.

**Gain:**
- (A): 6 → 3.6 s, or ≈ 2.2 s with #1 and ≈ 0.8 s with #1 + #4.
- (B): 22 → 14 s, ≈ 9 s with #1, and ≈ 3 s with #4 (SATA SSD I/O floor ≈ 3 s for 1.6 GB uncached).

**Risk:** low. The UI must not offer export or edit for a scan that shows a picture but has no items yet (it already
handles "detecting"). Add a self-test that the image arrives before the detection result and that a cancelled
detection keeps the image.

**AGENTS §4:** the display is the same proxy and the same single display conversion.

**Measure:** a new self-test scenario `timings` records the time from `importScans` to the first `scanImageChanged`
and to detection done. Use the fkfixture (A) and (B) scans and write the result to `scenario-timings.json`.

### #3 Scheduling: cancel superseded work, keep the on-screen scan first, no eager preloading
**Where**
- `loadPreview` (`AppController.cpp:2044`) is never cancelled. It is called from `selectScan` (`:2187-2189`), from
  `selectItem` (`:2224`), and from library cells: `LibraryCell.qml:28` → `libraryRequestThumb`
  (`AppController.cpp:1545-1556`) and `libraryRequestPreview` (`:1532-1541`).
- The detect lane has 1 thread (`app/src/Jobs.cpp:35`) and is FIFO: `pool.start` is called without a priority
  (`:75`).
- When a project (not a library) is opened, `adoptProject` queues `loadPreview` for **every** scan
  (`AppController.cpp:699-703`).
- `requestDetail` (`:2923-2998`) is never cancelled when the view moves. The per-scan `sourceMutex` serialises these
  jobs, so they queue up behind each other.

**Now**
- Clicking through 5 not-cached scans of type (A) queues 5 × (hash 1.4 + decode 2.2) s. The 5th appears after
  ≈ 18 s instead of ≈ 3.6 s; for (B) it is ≈ 70 s instead of 14 s.
- Opening a project of 30 (A) scans keeps the detect lane busy for ≈ 2 min. Most of the resulting proxies are evicted
  again: the 512 MB budget on an 8 GB device holds about 20 display images of 17–21 MB plus pyramids. Meanwhile any
  click on a later scan waits for its turn.
- In a library grid whose disk thumbnails are missing (new library, migrated library, cache deleted), scrolling past
  100 cells queues 100 full decodes that no one cancels.
- Full-resolution view: panning queues one detail job per 150 ms debounce. Each job reads and converts the whole
  visible region (see #7), so the newest view waits for all stale ones.

**Change**
1. Keep `previewJob` per scan. When the selection moves away from a scan whose proxy is only wanted for display,
   cancel its queued or running `loadPreview`. Thumbnail-only requests stay, but go to a low-priority queue.
2. `JobRunner::start(..., priority)` → `QThreadPool::start(runnable, priority)`. The on-screen scan gets priority 1;
   preloads and thumbnails get −1.
3. Projects become lazy like libraries: decode only the shown scan plus thumbnails for the visible rows (the filmstrip
   and scan list request them).
4. `requestDetail`: keep the last detail job id per canvas and `jobs_->cancel()` it before starting a new one. The
   loop already polls `ctx.cancel` per output row.

**Gain:** scan-switch latency becomes one job instead of N. Project open no longer saturates CPU and disk for minutes.
The full-resolution view settles after one request.

**Risk:** low. Cancellation already exists and has defined states (RFC-0010 §Task safety); "cancelled" states must not
show as errors (the current `loadPreview` `done` sets "pending", which is fine). Self-test `runTaskSafety` covers the
outcomes; add a case "switch 5 scans quickly → only the last is decoded" (counter `previewDecodes_` already exists).

**AGENTS §4:** n/a.

**Measure:** the self-test `timings` scenario counts `previewDecodes_` and measures latency from `selectScan` to
`scanImageChanged` while 5 selections are made in 1 s, and while an import of 10 scans is running.

### #4 Parallel strip/tile decoding for streaming passes
**Where**
- `core/src/detection/proxy.cpp:32-69`: one thread, 1 TIFF handle, band of `s` rows.
- `core/src/detection/refine.cpp:363-389`: stage B, 64-row full-width bands from the first to the last needed row.
  The left and right sides of every print span its full height, so for a 2×2 layout this is ≈ 90 % of all rows: a
  second full decode.
- `core/src/pixel_ops.cpp:8-23`: `loadRegion`, used by export, composite and composite preview.
- `core/src/output_stage.cpp:76-79`: `verifyOutput`, which re-decodes the output row by row.
- `TiffSource` (`core/src/tiff_source.cpp`) decodes strips and tiles only inside `chunk()` (`:297-327`), one at a
  time.

**Now:** detection = 2 × full decode + stage A: (A) ≈ 4.7 s, (B) ≈ 17–18 s (the measured value is 18.0 s). A
2-core machine uses one core; typical 8–10-core Apple Silicon or Windows laptops use ≈ 1/8 of their CPU.

**Change**
- Add `fk::parallelDecodeRows(path, y0, y1, band, fn)` in core. It opens K extra `TIFF*` handles (thread-safe:
  separate handles; the error string is already `thread_local`, `tiff_util.cpp:12`). Each worker decodes a contiguous
  range of strips or tile-rows, aligned to multiples of `s` rows for the proxy, and calls `fn(rows)`.
- Proxy: each worker writes disjoint proxy rows, so no locking is needed. The sums are exact integers in `double`
  (≤ 49 × 65535 per cell), so the result is **bit-identical** regardless of the split.
- Stage B: each worker fills the samples of its row range; `needs` is already sorted by y.
- Export / composite `loadRegion`: each worker writes disjoint rows of the region buffer.
- Fallbacks: serial for the scanline path (single huge compressed strip, T10: cannot be split), for
  `planarSeparate`, and when the file is uncompressed (I/O-bound; parallel reads hurt on HDD/NAS).
- Use K = min(4, hw − 1) and a per-worker strip cache of 1–2 strips. Streaming needs no 128 MB LRU, which also cuts
  ≈ 100 MB from the detection peak.

**Gain:** decode 3–4× on 4+ cores.
- Detection: (A) ≈ 4.7 → 1.5 s, (B) ≈ 18 → 5–6 s.
- First preview (with #1 + #2): (A) ≈ 0.8 s, (B) ≈ 2.5–3 s.
- Export loadRegion for a 20 Mpx print: ≈ 0.7 → 0.25 s.

**Memory:** + K × (band rows × rowBytes); for the proxy with (B) that is 4 × 7 × 81.6 KB ≈ 2.3 MB. The 128 MB strip
LRU per detection job could drop to ≈ 16 MB.

**Risk:** medium. Thread-safety in libtiff (separate handles are safe; never share one). Error reporting must keep the
first failure. Progress reporting becomes per-worker. T4/T10 restart counting must not change. Determinism tests:
proxy `memcmp` serial vs parallel on strips, tiles, small strips, planar, miniswhite, 8- and 16-bit; detection results
identical on the eval corpus (`fkcli eval corpus`, `realeval`).

**AGENTS §4:** sources stay read-only; depth and colour are untouched.

**Measure:** `fkcli perf <scan> --threads 1|2|4` (detectSeconds, secondsRefine, peak accounted) on (A)/(B), with
fixtures for strips, tiles and uncompressed data. The eval corpus median time (budget row "1.1 s") must not regress.

### #5 Library: lazy thumbnails off the UI thread, and O(1) lookups when rebuilding models
**Where**
- `AppController.cpp:996-997`: `openLibraryAt` runs `loadDiskThumbs` for **every** scan on the UI thread. That is
  synchronous `QImage(file)` JPEG decodes at `:1602-1626`.
- `saveDiskThumbs` (`:1581-1600`) runs on the UI thread after every boundary commit, undo or redo
  (`refreshItemThumbs`, `:2337, 2368, 2415, 2470`). For each changed image it lists the whole `cache/thumbs`
  directory (`QDir::entryList` with a pattern, O(files)) and encodes a JPEG.
- `rebuildLibraryGrid` (`:1412-1470`) runs on every `touch()` (every selection, rating or nudge). For every entry it
  calls `findScan()` and `item()`, which are linear scans (`:532-562`), so the rebuild is **O(N²)**. It then emits
  `dataChanged` for all rows of 3 models (`Models.cpp:54-57, 139-142, 221-224`).

**Now:** a library of 1000 scans with 4000 prints.
- Open: ≈ 5000 JPEG decodes at 0.7–1.5 ms ≈ **3.5–7.5 s UI freeze**.
- Memory: ≈ 0.9 MB per scan held for good ≈ **0.9 GB**. The budget doc already notes linear growth; on an 8 GB
  device this alone exceeds the whole cache budget of 512 MB.
- Every click or nudge: ≈ 10 M string compares plus the model rebuild ≈ 50–80 ms, which makes key-repeat nudges and
  rating keys lag.
- Every boundary commit: 4 directory listings of a 5000-file folder plus 4 JPEG encodes ≈ 20–60 ms on the UI thread.

**Change**
- Put the disk-cache file name (already content-addressed, `thumbFile`) in the `image://fk/...` URL, or give the
  provider a thread-safe id → path map. `ThumbProvider::requestImage` then decodes the JPEG on QML's loader thread
  (`asynchronous: true` is already set in `LibraryCell.qml:49`), without the round-trip to the UI thread.
- Keep only visible and recent thumbnails in memory, under `CacheLedger` (droppable).
- Move `saveDiskThumbs` (encode + write) to the io lane.
- Replace the pattern listing with the known previous file name: store the last key per id.
- Add `unordered_map<string, {scanIdx, itemIdx}>`, rebuilt only on structural change. Emit `dataChanged` only for the
  rows that changed (selection, current, rating), or at least only for the grid's visible range.

**Gain:**
- Library open: O(1) in library size; seconds → ≈ 0.1–0.3 s for the catalog parse plus the first screen of thumbs.
- Memory: bounded at ≈ 50–100 MB.
- Edit and selection latency in big libraries: 50–80 ms → < 5–10 ms.

**Risk:** low–medium. The T27 deadlock rule still applies to any UI-thread wait. Thumbnails must still reflect the
current Outer and upright (the key already encodes them). Grid scrolling must not flash: keep a small in-memory LRU.

**AGENTS §4:** thumbnails are unchanged (same images, same geometry).

**Measure:**
- Self-test scenario `memory` with `FK_BENCH_SCANS=100/500/1000` on an fkfixture corpus library: open time (UI thread
  blocked, measured with a `QElapsedTimer` around `openLibraryAt`), steady thumbnail bytes, and the frame-time
  distribution while the grid scrolls (`QQuickWindow::frameSwapped` intervals).
- Add a gtest for the index maps.

### #6 Composite preview: cache what does not depend on the mask
**Where:** `AppController.cpp:3038-3118`. Each request:
- hashes the scan (#1) and the graded file;
- decodes the graded file (`readImageFile`, `:3057`);
- calls `compositeToBuffer` **twice** (`:3091` and the scan-only render at `:3102`). Each call runs `Renderer::prepare`
  (`core/src/composite.cpp:170-175`): `prepareEdited` converts the whole graded image with a NOOPTIMIZE 16-bit lcms
  transform, then `loadRegion` decodes the print region;
- renders ≈ 4.4 Mpx of Lanczos with kscale ≈ 2.1, i.e. ≈ 13 × 13 taps (`:202-246`), for the scan sample.

The scan-only render does not need the graded image at all, but still prepares it.

**Now:** (A) print 5100 × 4060, preview 2400 × 1910.
- Per request ≈ 1.4 (scan SHA) + 0.4 + 0.5 + 2 × (≈ 1–2 s prepareEdited + ≈ 0.7 s region + 4.4 Mpx × ≈ 1 µs CPU).
- That is ≈ 6–9 s on an 8-core machine and ≈ 12–20 s on a 4-core laptop, for **every** mask-width or mode change
  (UX-09 coalescing only avoids a backlog).

**Change**
- Per print, keep a preview cache keyed by (item generation of the geometry, graded path + FileStamp + sha, display
  profile). It holds:
  - S: the scan resampled to the preview grid, stored *quantised* exactly as `renderRows` stores it;
  - E: the graded image resampled to the same grid, as float. Blending reads `ev` as float, so E must stay float to
    remain byte-identical;
  - the scan-only buffer, which is S itself.
- A mask or stroke change then only recomputes `weight(p)` and blends: 4.4 Mpx × ≈ 30 ns ≈ 0.15 s single-thread, or
  ≈ 40 ms in parallel.
- `edgeChange` uses S.
- Prepare the graded image once, and never for the scan-only render.

**Gain:** first preview −40 to −50 % (one prepare, one region load, one render). Mask tweaks go from 6–20 s to
**< 0.2 s**.

**Memory:** S at 16-bit RGB = 27 MB, E as float = 55 MB per cached print; keep it for the current print only and count
it under `CacheLedger` "composite:".

**Risk:** medium.
- Byte-identity with `compositeToBuffer`: add a gtest that compares cached re-blend and direct render for feather,
  hard and preserve-edge masks, strokes, and rotations 0–3.
- Invalidation on every geometry change: `invalidateItem` already bumps the generations.
- The final export path stays unchanged (full resolution, no cache).

**Also noticed:** the graded image is sampled with `kscale = 1.0` (`composite.cpp:241`) even when the preview is
downscaled ≈ 2×, so the preview aliases fine grain that the final export will not show. This is a preview-fidelity
issue, not a rule break.

**AGENTS §4:** geometry from `core/geometry` (same `outToScan` and `scanToBuf`). One colour conversion holds: the
graded→scan conversion is computed once and cached.

**Measure:** self-test `timings`: composite preview latency, first and after a mask change. Add gtest
`Composite.CachedPreviewMatchesDirect`.

### #7 Display path: optimised display transforms, reduce before converting, tiles for the Full view
**Where**
- `core/src/color.cpp:193` sets `NOOPTIMIZE` whenever `in.bits >= 16 || out.bits >= 16`. The display transforms in
  `app/src/Display.cpp:162-183` are 16-bit → 8-bit (`rowTransform_`) and float → 8-bit (`proxyTransform_`), so they
  are **unoptimised**. This contradicts the comment at `color.cpp:192` ("8-bit (display) stays optimised").
- `AppController.cpp:2965-2985`: `requestDetail` converts **every** source pixel of the visible rectangle
  (`convertRow` on `w` pixels per source row) and only then box-reduces by k. For zoom levels between proxy and
  100 %, k goes up to 3 for (A) and 6 for (B).
- `:2935`: `decodeBudget = min(96 MB, budget / 4)`.

**Now**
- Full view at 1:1 device pixels on a 1800 × 1200 pt canvas at 2× DPR is a 3600 × 2400 scan rect, 8.6 Mpx:
  - lcms unoptimised ≈ 0.5–1 s per request;
  - the strip band for those 2400 rows is 144 MB (A) or 196 MB (B), larger than the 96 MB decode budget, so the LRU
    thrashes and every pan re-decodes ≈ 0.8–1.1 s;
  - with a single-strip compressed scan, every upward pan restarts decoding from row 0: 2–9 s (T4/T10).
- At k = 3 the conversion does 9× the necessary work.
- `convertProxy` (4.4–5.2 Mpx float, unoptimised) takes ≈ 0.3–0.6 s per scan open.

**Change**
- Add a display-only transform flag in `fk::Transform::create`: optimised, with `cmsFLAGS_HIGHRESPRECALC`. It is
  accepted only if a new test shows ≤ 1 output code of error against the NOOPTIMIZE result over a 16-bit ramp and
  random colours, including near black (T11). If the test fails, use a matrix-shaper fast path instead: 64 K-entry
  input LUT + 3 × 3 matrix + 4 K output LUT, with the same test.
- In `requestDetail`, box-reduce the 16-bit source samples first (integer sums, as the proxy does), then convert
  ow × oh pixels.
- Medium term: 512² display tiles in an LRU under the cache budget (4 B/px, so 8.6 Mpx = 34 MB), so a pan fetches only
  the new tiles, as Capture One and Lightroom do.

**Gain:** Full view per request 1.5–2 s → 0.2–0.4 s (pan: new tiles only). Scan open −0.3 to −0.5 s.

**Risk:** medium; the accuracy is gated by the test. Display output only, so archival paths keep NOOPTIMIZE.
Averaging encoded source values instead of display values changes the patch slightly, but matches how the proxy is
already made. This is not an extra conversion: one display conversion, as now.

**AGENTS §4:** export and composite are not touched; preview and canvas geometry are unchanged.

**Measure:**
- New gtest `Color.DisplayTransformOptimisedWithinOneCode`.
- `fkcli bench display <scan>` (Mpx/s with each flag).
- Self-test `timings`: detail latency at 100 % / 200 % and while panning.

### #8 Lanczos-3: fewer transcendental calls, specialised sampling
**Where:** `core/src/pixel_ops.cpp:26-65` (`lanczos3`, `lanczosSample`), called per output pixel from
`core/src/export.cpp:215-234` (straightened / standard size) and `core/src/composite.cpp:202-246, 455-460`. Each call
evaluates 12 kernels (24 `sin`) and does 36 × ch `sampleAt` calls, each with a bits branch and a `memcpy`.
`parallelFor` (`:67-84`) uses hw − 1 workers, so a 2-core machine runs it single-threaded.

**Now:** a straightened instax-wide print at (A) 1200 DPI is 5102 × 4063 = 20.7 Mpx ≈ 9–12 s CPU: ≈ 1.5 s on 8 cores,
≈ 3–4 s on 4, ≈ 10 s on 2. At (B) 1600 DPI it is 36.9 Mpx ≈ 16–22 s CPU. A final export with a resampled composite
costs the same again (two samples per pixel inside the frame).

**Change**
- Per axis, compute `sin(π·d0)` once and use `sin(π(d0 − i)) = (−1)^i sin(π·d0)`. Compute `sin(π·d/3)` for the 6
  taps from one `sincos` by angle addition: 2 transcendental calls per axis instead of 12. Alternatively, use a
  2048-step-per-unit LUT with linear interpolation.
- Template `lanczosSample` on `<bits, ch>` (8/16 × 1/3/4) to remove the per-tap branch.
- Normalise weights per axis (separable `wsum`).
- Let `parallelFor` use `hw` workers when the job is the only CPU-heavy one.

**Gain:** 3–4× on resampling CPU. (A) print: 9–12 → ≈ 3 s CPU. This shortens straightened export, standard-size
export, composite preview (#6 first render) and final export.

**Risk:** low–medium. Results may differ from the current code by ±1 16-bit code on a tiny fraction of pixels (a
different rounding path). Resampled outputs are already "not bit-exact" (`notExactReasons`), and no pinned output hash
was found in `tests/freeze-regression.json`. Add a reference test: max |Δ| ≤ 1 code against the current implementation
on random images, all `kscale` values in {1, 1.5, 3}, rotations ±5°.

**AGENTS §4:** geometry stays `computeExportGeometry` / `outToScan`; depth is unchanged.

**Measure:** `fkcli export <scan> --mode straightened` (`rep.seconds`); a gtest micro-benchmark labelled `perf`
(excluded from the default gate) for Mpx/s.

### #9 Canvas rendering on the scene graph instead of QQuickPaintedItem
**Where:** `app/src/ScanCanvas.hpp:20` and `ScanCanvas.cpp:477-560`. `QQuickPaintedItem` repaints the whole item with
QPainter in software on every `update()` (every mouse move while dragging a handle, panning or zooming). That includes
bilinear `drawImage` from the pyramid, `QPainterPath::subtracted` for the dim mask (`:543-547`), the overlays, and then
a full texture upload.

**Now:** a 2560 × 1440 pt canvas at 2× DPR is 14.7 Mpx: ≈ 30–60 ms raster + 59 MB upload per frame ≈ 15–25 fps while
dragging on 4K/5K displays; worse on integrated GPUs.

**Change:**
- Upload the pyramid levels and the detail patch once as `QSGTexture`s (`QSGImageNode`), with a `QSGTransformNode` for
  the view.
- Draw the boundaries, handles and dim mask as `QSGGeometryNode`s, or as a separate small painted overlay item
  repainted only on geometry change.

**Gain:** pan and zoom become a matrix change, at the display refresh rate (60–120 fps). This is the Lightroom /
Capture One feel.

**Risk:** medium–high: rendering rewrite, T2 (needs real-window evidence), the RHI backends.

**Measure:** frame times from `frameSwapped` in a `--live` self-test pan/drag script on macOS and Windows.

### #10 Recovery snapshot and save off the UI thread
**Where**
- `AppController.cpp:775-788`: `writeRecovery` runs 3 s after each change on the UI thread. It serialises with
  `fk::projectToJson`, parses that again with `QJsonDocument::fromJson`, re-serialises it, then `writeFileAtomic` with
  fsync.
- `core/src/project.cpp:800-810`: `saveProject` reads and fully parses the previous file to decide on the backup.

**Now:** for a 4000-print catalog (≈ 8–16 MB JSON) ≈ 150–300 ms UI hitches a few seconds after each pause in editing.

**Change:**
- Build the wrapper by string concatenation around `projectToJson` (no reparse).
- Run it on the io lane with a `Project` copy.
- In `saveProject`, a cheap "previous is good" check: a stored hash, or parse only on the first save of the session.

**Gain:** removes the hitch. **Risk:** low; FK-008 recovery tests cover it. **Measure:** time in `writeRecovery` with
the 1000-scan fixture library.

### #11 One pass for all prints of a scan in image-area / full-print export
**Where:** `AppController.cpp:3488-3560`. The source is reused, but each print reads its own rows. For a 2×2 layout,
both prints of a row band need the same strips. A print band is 4113 rows × 61 KB ≈ 251 MB for (A), more than the
128 MB strip LRU, so the strips are decoded twice.

**Gain:** ≈ −40–50 % decode time of a 4-print batch export (≈ 2 s of ≈ 4.4 s decode for (A)).

**Risk:** medium (multi-sink streaming, failure isolation per output). Do it after #4, which already shrinks decode.

---

## 2. Looked at and rejected (benefit too small, or already fine)

| Item | Where | Why rejected |
| --- | --- | --- |
| Proxy accumulate loop micro-optimisation (`x / s` division, per-sample branches, `double`) | `proxy.cpp:41-60` | ≈ 0.3 s (A) / 1.2 s (B) CPU against 2.2 / 9 s of decode: < 15 %. Re-check after #4, when it becomes a bigger share (uint32 sums keep it bit-identical). |
| Stage A: `toLab` (`powf` / `cbrtf` per pixel), background polynomial, morphology | `detect.cpp:15-23, 1026-1060`; `cv.cpp:67-94` | Morphology is already O(1) per pixel (separable running counts). `toLab` ≈ 0.3–0.5 s on 5 Mpx; the rest is tens of ms. ≈ 5 % of detection. |
| `TiffSource::chunk` linear search of the LRU | `tiff_source.cpp:297-304` | ≤ ≈ 130 entries; ≪ 1 ms per band. |
| Memory-mapped TIFF reading (the "m" flag disables mmap) | `tiff_source.cpp:213` | I/O through `read()` is not the bottleneck; decode is. |
| Composite stroke culling (no AABB test before `polylineDistance`) | `composite.cpp:49-60, 178-189` | O(pixels × stroke points) is a real pathology, but no UI creates strokes yet. Add AABB culling (exact, zero risk) when the brush ships. |
| Library sort / filter | `library_view.cpp:179-197` | O(N log N), a few ms for 4000 entries. The O(N²) is in the app (#5). |
| `CacheLedger` linear scans | `core/src/cache.cpp` | Tens of entries. |
| Display profile poll every 5 s | `main.cpp` (displayPoll), `Display.cpp` | Cached by file stamp; sub-ms. |
| Parallel LZW/Deflate encoding of outputs | `tiff_sink.cpp:119-179` | ≈ 1 s per 120 MB print; needs our own codec plus `TIFFWriteRawStrip`. Revisit for Deflate only, after #1 / #8. |
| Removing `verifyOutput` re-decode | `output_stage.cpp:61-82` | It is the verification guarantee; keep it. Only overlap the file hash (#1). |
| Startup: eager dialogs (`Main.qml` ≈ 15 dialogs) and both workspaces instantiated | `app/qml/Main.qml` | Probably 100–300 ms. Unmeasured: run `QML_PROFILER` / `QT_LOGGING_RULES=qt.qml.compiler` first. QML is compiled by `qt_add_qml_module` (cachegen on). Low priority. |
| Detection memory | §3 of the budget: 197 MB accounted for 1200 A4 | Already far below the 1 GB budget; #4 lowers it further. |

---

## 3. Correctness risks noticed (separate from performance)

| # | Risk | Where | Suggested fix |
| --- | --- | --- | --- |
| R1 | **Every job leaks its `Job`.** `job->ctx.progress` captures the `shared_ptr<Job>` that owns it, a reference cycle that is never broken. That is a few hundred bytes + mutex + strings per job; detail and thumbnail jobs make thousands per session. | `app/src/Jobs.cpp:57` | Capture a `weak_ptr<Job>`, or reset `ctx.progress` after `done`. |
| R2 | **"Exports never overwrite" only holds without a race.** `SinkBase::commit` checks `exists()` then calls `std::filesystem::rename`, which *replaces* an existing target on POSIX and on Windows (`MoveFileExW` with `REPLACE_EXISTING`). A file appearing in between (a sync client, another tool, a second app instance writing to the same folder) is overwritten. | `core/src/tiff_sink.cpp:42-56` (also PNG/JPEG sinks via `SinkBase`) | No-replace primitives: `renameat2(RENAME_NOREPLACE)` (Linux), `renamex_np(RENAME_EXCL)` (macOS), `MoveFileExW` without `MOVEFILE_REPLACE_EXISTING` (Windows), or `link()` + `unlink()`; regression test with a target created between begin and finish. |
| R3 | Orphaned `.fk-tmp-*` files after a crash or kill, next to exports, projects and library folders; never cleaned up. | `sink_base.hpp:16`, `project.cpp:65`, `library.cpp:453, 809` | On library / project open and before an export into a folder, offer to remove (or remove) our own `*.fk-tmp-*` older than N hours. |
| R4 | `requestDetail`'s callback captures a raw `ScanCanvas* this`. If the canvas is destroyed while a detail job is in flight, the UI-thread callback is a use-after-free. Superseded jobs are never cancelled (#3). | `ScanCanvas.cpp:445`; `AppController.cpp:2989-2997` | Capture a `QPointer<ScanCanvas>`; cancel the previous detail job. |
| R5 | UI-thread file I/O, against CONTRACT-ui-core §1 ("core calls never run on the UI thread"). It freezes the UI on network or sleeping volumes. | `libraryInfo` → `openTiff` (`AppController.cpp:1641`); `loadDiskThumbs` (`:1602`); `saveDiskThumbs` JPEG encode + dir listing (`:1581`); `writeRecovery` with fsync (`:775`); `relocateMissing` (documented limit) | Move to the io lane (#5, #10). |
| R6 | Import: if whole-file hashing fails with an I/O error (not a cancel), detection still applies and `s->fingerprint` is overwritten with an **empty** Fingerprint. FK-007 protection is then silently off for that scan (verify is skipped when `quickSha256` is empty). There is also no stamp comparison between hashing and decoding at import. | `AppController.cpp:1913, 1974` | Fail the job (or keep the old fingerprint) when hashing fails; compare the FileStamp before and after (fits #1). |
| R7 | Full view on single-strip compressed scans: each upward pan restarts decoding from row 0 (seconds, T4/T10), and the 96 MB decode budget is smaller than the visible band at 1:1 on HiDPI, so the LRU thrashes on every pan. | `AppController.cpp:2935`; `tiff_source.cpp:413-449` | Display-tile cache (#7); for single-strip files consider a one-time decoded tile cache on disk (ADR-0006, planned). |
| R8 | `parallelFor` runs user lambdas in `std::thread`s: an exception (e.g. `bad_alloc` from `std::function` or vector growth) calls `std::terminate`. Threads are created and joined per 128-row band. | `pixel_ops.cpp:67-84` | Catch in workers and rethrow on the caller; use a persistent pool. |
| R9 | `lanczosSample` caps taps at 64 per axis, which silently truncates the kernel when `kscale` > ≈ 10.5 (heavy standard-size downscale). | `pixel_ops.cpp:46-47` | Clamp `kscale`, or allocate dynamically; test. |
| R10 | `verifyFileIdentity` returns `{same, "cancelled"}` on cancel. `startDetect` checks only `state`, so a cancelled hash proceeds as "same" (today saved only because `buildProxy` polls cancel right after). | `project.cpp:181-184`; `AppController.cpp:1893-1901` | Check `reason == "cancelled"` as `loadPreview` does, or return a distinct state. |
| R11 | Print thumbnails are an axis-aligned `boundingRect` crop of the proxy, not the straightened export geometry; tilted prints look different from their export. This is not a perf issue, but worth knowing against AGENTS §4 ("thumbnails use core/geometry"). | `AppController.cpp:2703-2728, 2746-2760` | Render thumbnails through `computeExportGeometry` at thumbnail scale (cheap at 216 px). |
| R12 | `QPointer<JobRunner>` is copied and read on worker threads (`self.data()`); QPointer is not thread-safe. This is benign today because `~JobRunner` cancels and waits. | `Jobs.cpp:56-113` | Use the runner's lifetime guarantee explicitly (raw pointer + documented wait), or post through a `QObject` that lives on the UI thread. |

---

## 4. Measurement plan (to turn the estimates into budget rows)

1. **Fixtures** (`fkfixture`):
   - (A) 10 000 × 7 000, 1200 DPI, 16-bit, LZW + predictor, 16-row strips, 4 prints;
   - (B) 13 606 × 18 709, 1600 DPI, 16-bit LZW in 256² tiles *and* 16-row strips;
   - an uncompressed variant (Epson Scan's default);
   - a single-strip LZW variant (T10);
   - corpora of 100 / 500 / 1000 scans for a library (generate in chunks with a timeout, T20).
2. **fkcli:**
   - `perf --stages` (hash / proxy / stageA / stageB / export sub-stages, peak accounted, peak RSS);
   - `bench sha|proxy|lanczos|display` microbenchmarks;
   - `--threads N` for #4.
3. **Self-test scenario `timings`:**
   - import → first `scanImageChanged` → detection done;
   - scan-switch latency with 5 quick selections;
   - composite preview first and after a mask change;
   - library open (UI blocked ms), grid scroll frame times;
   - full-view pan latency;
   - output to `scenario-timings.json`, wired into CI like the FK-005 memory batch.
4. **Determinism and correctness gates for the changes:**
   - SHA vectors (#1);
   - proxy `memcmp` serial vs parallel, and detection-identical eval corpus (#4);
   - `Composite.CachedPreviewMatchesDirect` (#6);
   - `Color.DisplayTransformOptimisedWithinOneCode` (#7);
   - Lanczos ≤ 1 code against reference (#8);
   - `test_source_untouched` and the FK-007 self-tests on every change.
5. Record device, OS, CPU, RAM and input for each result in `PERFORMANCE-BUDGET.md` §3 (AGENTS §3.8); "measured" means
   only the devices that actually ran, i.e. the owner's Windows PC, Windows laptop and Mac mini via HV runs.

## 5. Suggested order

1. #1 (SHA HW + overlap) + R6
2. #2 (progressive preview)
3. #3 (scheduling) + R4
4. #5 (library lazy thumbs + O(1) lookups) + R5
5. #4 (parallel decode)
6. #6 (composite cache)
7. #8 (Lanczos)
8. #7 (display path)
9. #10
10. #9
11. #11

R1 and R2 are small, independent fixes that can go first.
