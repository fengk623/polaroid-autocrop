# PERFORMANCE-BUDGET

Budgets are targets until a measurement row exists. Every measurement records device, OS, CPU, GPU,
RAM, input (size, depth, compression, strips/tiles), metric name, result, command and commit.
Only devices that appear in §3 are "measured"; nothing else is claimed.

## 1. Device tiers
| Tier | Example | Requirement |
| --- | --- | --- |
| Minimum | 8 GB RAM, Apple Silicon or Windows 10/11 x64, integrated GPU, SATA SSD | all workflows complete, incl. 1600 DPI A4 16-bit |
| Recommended | 16 GB RAM | time targets (set after baseline) |
| High | ≥ 32 GB | larger caches/concurrency; identical output |

## 2. Memory budgets (accounted buffer bytes and platform peak; both reported)
| Scenario | Budget |
| --- | --- |
| Idle after launch (app) | < 250 MB |
| Preview working set, one 1600 DPI scan open | < 1 GB |
| Detection, 1600 DPI A4 16-bit | < 1 GB |
| Export of one print, no rotation (streamed) | < 600 MB |
| Export with lossless 90° upright (buffered region) | < 1.2 GB |
| Largest single export, 16 GB device | < 4 GB |
| Largest single export, 8 GB device | < 2 GB |
| Batch item 100 vs item 1 (after completion) | within ±10 % |
| `mobile_lite` hard limit | 1.5 GB |

## 3. Measurements
| Date | Commit | Device / OS / CPU / RAM | Input | Scenario | Metric | Result | Command |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 2026-10-28 | phase-2-core | Cloud VM, Linux 6.18, 2 vCPU Intel Xeon 2.8 GHz, 7 GB RAM, virtio disk | 1200 DPI A4 16-bit RGB, LZW, 16-row strips, 10205×14031 (966 MB), 4 prints | detection (proxy + stage B) | time / peak RSS / accounted peak | 10.3 s / 344 MB / 197 MB | `fkcli perf <scan> --out-dir out --expected 4` |
| 2026-10-28 | phase-2-core | same | same | export full print, streamed pixel crop, 16-bit LZW TIFF (4 prints, 3484×4113 … 5256×4256) | time / accounted peak | 5.4–8.1 s / 278–325 MB | same |
| 2026-10-28 | phase-2-core | same | 1600 DPI A4 16-bit RGB, LZW, 256² tiles, 13606×18709 (1.68 GB), 4 prints | detection | time / peak RSS / accounted peak | 18.0 s / 322 MB / 192 MB | same |
| 2026-10-28 | phase-2-core | same | same | export full print, streamed (4 prints up to 7006×5674) | time / accounted peak / peak RSS | 7.0–12.0 s / 318–320 MB / 329 MB | same |
| 2026-10-28 | phase-2-core | same | same scene, every print a quarter turn | export full print with lossless upright (buffered region) | time / accounted peak / peak RSS | 9.2–15.7 s / 336–427 MB / 558 MB | `fkcli export <scan> --what print --upright` |
| 2026-10-28 | phase-2-core | same | detection corpus, 24 scans 300–400 DPI | detection per scan | median time | 1.1 s | `fkcli eval corpus` |

| 2026-10-31 | U017 (b96ab1e + a75d10a) | Cloud VM, Linux 6.18, 2 vCPU, 7.8 GB RAM (budget 502 MB) | fkfixture corpus, 300 DPI A4 8-bit RGB, deflate, 1/10/50/100 scans (3–4 prints each) | app batch: detect all → switch through all twice → 100 % view on each → composite previews of the prints of 10 scans → detection started and cancelled → steady | steady cache / app-held memory¹ / RSS / private | see §3.1 | `FK_BENCH_SCANS=N FrameKeeper --self-test DIR --scenario memory --scan CORPUS` |
| 2026-10-31 | U017 (a75d10a) | GitHub runners: macOS 15 arm64 (7 GB, budget 448 MB), Windows Server x64 (16 GB, budget 1024 MB) | same corpus kind, 5 and 20 scans | same batch | steady private bytes (macOS phys_footprint, Windows PrivateUsage) | macOS 95 MB (5) → 94 MB (20); Windows 383 → 930 MB with the cache still under its 1 GB budget (681 MB held) | CI step "Memory batch (FK-005)"; from the next run sized for 8 GB (`FK_ASSUME_RAM_GB=8`) |
| 2026-10-31 | U017 (61156f9) | GitHub runners, budget sized for an 8 GB device on all (`FK_ASSUME_RAM_GB=8`, 512 MB) | same corpus, 5 and 20 scans | same batch | steady cache / private bytes (5 → 20 scans) | macOS 253 → 136 MB / 99 → 89 MB (phys_footprint); Windows 254 → 136 MB / 375 → 258 MB (PrivateUsage); Linux 254 → 136 MB / 519 → 645 MB (RssAnon; after `malloc_trim` 361 → 222 MB) | CI step "Memory batch (FK-005)", notices on the App jobs |

¹ App-held memory = RSS after `malloc_trim(0)` (glibc only): what the app still holds once the allocator has
returned the pages it keeps after frees. RSS alone includes those pages (AGENTS §7, T22).

### 3.1 FK-005 batch, Linux VM (budget 502 MB)
| Scans | Prints | Steady cache | of it thumbnails | App-held memory¹ | Steady RSS | Peak RSS | Steady private | Accounted (steady / peak) | Evictions |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 4 | 69 MB | 0.9 MB | 210 MB | 324 MB | 324 MB | 285 MB | 40 / 118 MB | 0 |
| 10 | 30 | 124 MB | 7.5 MB | 228 MB | 699 MB | 755 MB | 659 MB | 20 / 275 MB | 39 |
| 50 | 156 | 126 MB | 39.3 MB | 238 MB | 1078 MB | 1179 MB | 1038 MB | 9 / 186 MB | 282 |
| 100 | 311 | 126 MB | 78.4 MB | 290 MB | 875 MB | 1028 MB | 836 MB | 0 / 176 MB | 539 |
| 100, budget off (`FK_CACHE_BUDGET_MB=0`) | 311 | 2493 MB | 78.4 MB | 3388 MB | 3557 MB | 3557 MB | 3527 MB | 1422 / 1422 MB | 0 |
| 100, 16 GB budget (`FK_ASSUME_RAM_GB=16`, 1 GB; the VM has 8 GB) | 311 | 594 MB | 78.4 MB | 798 MB | 1651 MB | 2015 MB | 1612 MB | 223 / 452 MB | 481 |

Reading: the cache stays at its steady level whatever the number of scans (the scan on screen, a few recent proxies
and previews); the only part that grows with the batch is the thumbnails (≈ 0.8 MB per scan, kept for the scan list
and filmstrip until the library's disk cache, UX-05). glibc keeps freed pages, so the steady RSS follows the peak
of the run (≈ 1 GB here, at 50 scans as at 100), not the number of scans. Allocator figures per stage are in each
run's `scenario-memory.json` (`mallocInUseMB`, `mallocFreeMB`).

Not yet measured: real 8 GB / 16 GB laptops (HV), app idle/preview working set on macOS/Windows outside CI.

### 3.2 Core hot paths, U038a (perf audit #1, #4, #7, #8), cloud Linux VM
Machine: cloud Linux VM, 2 vCPU (Intel Xeon 2.1 GHz, SHA-NI present), 7 GB RAM, Ubuntu 24.04; Release build, GCC 13.
These numbers are from that machine only. Before = `unit/U030-polish` ce7c157 with only `fkcli bench` added
(`/home/claude/wt/u038a-base`), after = `unit/U038a-core-perf`; both binaries run alternately in one script while
holding the build lock (no other build running, load ≈ 1.1–1.5 = the benchmark itself), page cache warm (files read
once before timing), best of 2–3 runs unless two runs are listed. Inputs (fkfixture, seed 3, 4 prints, 16-bit RGB,
LZW, sRGB ICC): **(A)** 1200 DPI A4, 10205 × 14031, 16-row strips, 954 MB file; **(B)** 1600 DPI A4,
13606 × 18709, 256² tiles, 1.66 GB file. Commands: `fkcli bench sha|detect|region|display|straighten <scan>
[--threads N] [--sha portable]`, `fkcli bench diff`, `fkcli perf <scan> --what print`.

| Path | Input | Before | After | Output |
| --- | --- | --- | --- | --- |
| SHA-256 of the whole file (`sha256File`: import, scan open, composite preview, export records) | (A) / (B) | 3.88 s (235 MB/s) / 6.70 s (236 MB/s) | 0.74 s (1232 MB/s) / 1.29 s (1231 MB/s) with x86 SHA-NI; portable fallback 294 / 291 MB/s | same digests |
| Export of the 4 prints, pixel crop, 16-bit LZW TIFF (3 SHA passes per output) | (A) | 21.6 s (5.86, 5.49, 6.00, 4.22) | 16.4 s (4.54, 4.13, 4.69, 3.06) | peak RSS 343 MB both |
| Proxy (`buildProxy`), 1 → 2 decode workers | (A) | 4.06 / 5.09 s | 1 worker 4.28 / 4.45 s; 2 workers 2.85 / 2.29 s | proxy bit-identical (SHA-256 of the floats) |
| | (B) | 8.39 / 8.62 s | 1 worker 7.75 / 7.95 s; 2 workers 3.95 / 5.33 s | bit-identical |
| Stage B (full-resolution refinement pass) | (A) | 2.97 / 2.97 s | 2 workers 1.58 / 1.68 s | detection result identical (SHA-256 of the result JSON without timings) |
| | (B) | 5.49 / 5.69 s | 2 workers 3.06 / 4.65 s | identical |
| Detection total (proxy + stage A + stage B) | (A) | 7.96 / 9.18 s | 2 workers 5.36 / 4.88 s | identical |
| | (B) | 14.67 / 15.12 s | 2 workers 7.79 / 10.78 s | identical |
| Detection accounted peak / peak RSS | (A) / (B) | 197 / 239 MB, 192 / 234 MB | 2 workers 217 / 262 MB, 238 / 282 MB | — |
| `loadRegion` of the 4 prints (read step of upright/straightened export, composite) | (A) | 6.90 / 6.95 s | 1 worker 5.47 / 5.42 s; 2 workers 3.03 / 2.95 s | bytes identical |
| | (B) | 7.90 / 7.43 s | 1 worker 5.12 / 5.13 s; 2 workers 3.07 / 3.25 s | bytes identical |
| Straightened export of the 4 prints (Lanczos-3; `parallelFor` uses 1 worker on 2 vCPU) | (A) | 46.9 s (12.6, 12.1, 13.6, 8.6) | 25.9 s (7.1, 6.9, 7.2, 4.8) | pixel-identical: max \|Δ\| 0 over 230 M samples |
| Display transform 16-bit → 8-bit RGB (4096 × 2048 region, scan sRGB → Adobe RGB) | (A) / (B) | 7.1 / 7.1 Mpx/s | 30.6 / 29.9 Mpx/s | ≤ 1 code from the full pipeline (test) |
| Display transform float → 8-bit RGB (5 Mpx, proxy display) | — | 6.2 / 6.0 Mpx/s | 42.2 / 39.5 Mpx/s | ≤ 1 code (test) |
| Display transform creation | — | 1 ms | 20 ms (tables + check on ≈ 45 000 colours) | — |

Reading: decode workers default to min(4, hardware threads − 1) — **1 on this 2-vCPU VM**, so the app here keeps the
serial timings; the 2-worker rows show the scaling the default gives on machines with ≥ 3 hardware threads (not
measured on such a machine yet). The serial "after" rows of `loadRegion` came out faster than "before" in every
run; the code path is the same loop, and the reason was not investigated (no claim is made for it). Not measured:
macOS (ARMv8 SHA2 path), Windows, real scans, uncompressed scans (decoded serially by design).

### 3.3 Edit canvas: paint and frame time per interaction frame (U038c)
Machine: cloud Linux VM (Linux 6.18, 2 vCPU Intel Xeon 2.1 GHz, 7.8 GB RAM, shared with other builds), Qt 6.8.3,
offscreen QPA, **software Qt Quick renderer** (no GPU). Input: fkfixture 1200 DPI A4 16-bit RGB LZW, 4 prints,
10205 × 14031 (954 MB; `fkfixture --dpi 1200 --count 4 --bits 16 --seed 3`). Command:
`FK_BENCH_WINDOW=WxH [QT_SCALE_FACTOR=2] FrameKeeper --self-test DIR --scan scan.tif --scenario canvasperf`
(`scenario-canvasperf.json`). 40 mouse moves per case, each waiting for the frame it causes. **Paint** =
`ScanCanvas::paint` alone (QPainter, the same code on every OS); **frame** = mouse event → frame swapped (adds the
software renderer's compositing, which a GPU backend replaces with a texture upload). Median / p90 in ms.
Before = `cad44d9` (QQuickPaintedItem repainting everything every frame); after = U038c (cached layer).

| Window (canvas device px) | Case | Paint before | Paint after | Frame before | Frame after |
| --- | --- | --- | --- | --- | --- |
| 1440 × 900 @1× (868 × 677) | drag a handle, fit (4.6 %) | 10.6 / 12.5 | 1.7 / 2.0 | 16.5 / 18.4 | 7.1 / 7.4 |
| | pan, fit (clamped: repaint only) | 11.5 / 12.1 | 0.2 / 0.3 | 17.6 / 18.3 | 6.2 / 6.2 |
| | drag a handle, 100 % (full resolution) | 2.4 / 2.7 | 1.2 / 1.3 | 8.3 / 8.7 | 7.0 / 7.2 |
| | pan, 100 % | 1.9 / 2.2 | 0.5 / 0.6 | 7.9 / 8.3 | 6.5 / 6.7 |
| | drag a handle, Full Print (fit to the print) | not measured | 5.4 / 5.9 | not measured | 11.1 / 11.7 |
| 2560 × 1440 @2× (3976 × 2434 = 9.7 Mpx) | drag a handle, fit | 58.6 / 62.6 | 8.1 / 8.9 | 75.4 / 78.8 | 19.7 / 21.0 |
| | pan, fit | 50.5 / 60.1 | 3.4 / 4.0 | 66.4 / 76.9 | 15.7 / 17.7 |
| | drag a handle, 100 % | 25.0 / 27.7 | 5.7 / 7.0 | 38.7 / 42.2 | 15.8 / 17.5 |
| | pan, 100 % | 23.4 / 25.6 | 5.4 / 5.7 | 37.7 / 39.3 | 17.8 / 19.3 |
| | drag a handle, Full Print | not measured | 16.7 / 21.7 | not measured | 28.9 / 34.1 |

What changed: the frame (surround, scan image, full-resolution patch, composite, dim mask, compare divider, the
overlays of every print not being dragged) is drawn once into a device-resolution image and reused while nothing it
shows changes; a drag frame blits it and draws the dragged print's overlays only, inside the screen area they cover
(`update(rect)`); a pan by whole device pixels shifts it and draws the strips that came into view. Quad outlines are
stroked as four lines (QPainter's scanline path) instead of a polygon (its general path filler was ≈ 20 ms per
outline of a print filling a 2× view). Not changed: geometry (core geometry only), display colour management, the
overlay colours. Remaining: on a GPU backend QQuickPaintedItem still uploads its image (the dirty rectangle only
during a drag); a scene-graph canvas (audit-perf #9) would remove that and was not needed on this measurement. Real
machines (GPU renderer, 4K/5K displays) are not measured (HV).

Gate: self-test "U038c the canvas paints a drag frame within 16 ms" (p90 of 30 drag frames at fit, CI's 300 DPI scan
in a 1440 × 900 window, and no layer rebuild during the drag). 16 ms is one 60 Hz frame; measured here ≈ 2 ms.
### 3.4 App-side waits, U038b (perf audit #2, #3, #5, #6, #10), cloud Linux VM
Machine: cloud Linux VM, 2 vCPU, 7 GB RAM, Ubuntu 24.04, RelWithDebInfo build, Qt 6.8.3 offscreen with the
**software** Qt Quick renderer (no GPU). These numbers are from that machine only. Before = `unit/U030-polish`
73096ce plus the scenario only, after = U038b's app changes on the same core (before U038a was merged); each run
alone while holding the build lock. Command: `FK_BENCH_LIBRARY=300,1000 FrameKeeper --self-test DIR --scan
scan400.tif --scenario timings` (`scenarioTimings`; fkfixture `--dpi 400 --count 4 --seed 3 --bits 16`, 108 MB,
LZW strips; the library is N names of a quarter-size 8-bit copy, 4 prints each, thumbnails cached). One run each.

| Wait | Before | After | Note |
| --- | --- | --- | --- |
| Import → first picture / detection done | 2326 / 2348 ms | 1961 / 2704 ms | the picture now comes before the result; the detection total was not faster in this single run |
| Project of 6 scans: open → scan on screen | 1737 ms | 1754 ms | — |
| Same, 5 clicks while it opens → last clicked scan shown | 10148 ms | 5072 ms | the clicked scan goes first; other scans still read for their thumbnails (low priority) |
| 5 clicks through scans not in memory → last shown | not measured (the first run's scenario ended on a scan still in memory) | 2093 ms, superseded openings cancelled | self-test: 3 of 4 openings `cancelled` (before: all `succeeded`) |
| Full-resolution view, 5 pans 200 ms apart → Full after the last pan | 2800 ms | 807 ms | superseded requests cancelled |
| Composite preview after a mask change (400 dpi print) | 1979–2106 ms | 1221–1424 ms | first preview ≈ 2.1 s both; pixels identical (self-test) |
| Library 300 / 1000 scans: open (UI thread blocked) | 660 / 2525 ms | 181 / 418 ms | thumbnails read when shown, on the image loader thread |
| Thumbnails held in memory after open | 283 / 945 MB | 0.9 / 0.9 MB | malloc in use after open: 486 → 119 MB / 1189 → 165 MB |
| Rating click (mean / max of 20) | 4.4 / 8.3 ms; 29.4 / 44.2 ms | 3.4 / 5.8 ms; 11.5 / 24.7 ms | only the changed cell is announced |
| Selection click (mean of 20) | 7.7 / 47.8 ms | 6.6 / 18.7 ms | — |
| Recovery snapshot, UI thread | 88 / 296 ms | 0.6 / 1.7 ms (copy; written on the io lane in 64 / 163 ms) | — |

Not done in U038b: the audit's < 0.2 s mask re-blend needs cached samples inside the core renderer (a new core
API; U038b may not change `core/`), so the mask change still composited once at preview size — done in U038e below.
Not measured: macOS, Windows, real scans, a GPU renderer.

U038e (2026-12-16, same VM and command with `FK_BENCH_LIBRARY=1`, i.e. without the library part; one run, holding
the build lock; build d1942f7): the composite preview keeps a core `fk::CompositePreview` per print, so a mask
change only blends again (RFC-0007 §Composite preview re-blend). 400 dpi print, preview 1414 × 1709 (scale 1),
three feather widths 0.3 / 0.6 / 0.15 mm:

| Wait | Before (U038b, row above) | After (U038e) | Note |
| --- | --- | --- | --- |
| Composite preview after a mask change, request → preview shown | 1221–1424 ms | 208–223 ms | the rest is the edge-change measure, display conversion and job hand-off (not profiled separately) |
| Compositing inside that request | ≈ 693 ms (full composite, measured in the same run with the test hook) | 35–51 ms (blend only) | self-test check: < 0.3 s and pixel-identical to the full composite |
| First composite preview of the print (reads, verifies, samples) | ≈ 2.1 s | 1139 ms | not a goal of U038e; this run's machine load differs from U038b's |

Same build, `--scenario perf` on a 300 dpi fixture (`--dpi 300 --count 3 --seed 3 --bits 16`), preview 1103 × 1317:
blend 24 ms (request 134 ms) vs full composite 498 ms (request 746 ms), same pixels. The audit's < 0.2 s goal is met
by the blend; the whole request is ≈ 0.21 s on this 2-vCPU VM. Memory (computed from the buffer sizes, not
measured): the kept preview holds at most 27 bytes per preview pixel for a 16-bit RGB scan (scan 6, distance 8,
flag 1, resampled graded values 12; 21 on the exact path), ≤ 65 MB for the 400 dpi print, counted in the cache
budget and dropped on memory pressure, instead of the decoded graded file plus the scan-only buffer (two 16-bit
RGB images, ≈ 25–30 MB). Not measured: macOS, Windows, real scans.

U038d (2026-12-16, same VM, same command, one run each, before = `unit/U030-polish` 61c433c with only the
counters and checks added): the scan list and filmstrip of the edit workspace (alive behind the library) loaded
their thumbnails synchronously: 36 / 72 of 78 / 141 cached-thumbnail decodes of the 300 / 1000 runs ran on the UI
thread (counts are cumulative over the run; U038b's run had 36 / 72 of 98 / 211). After (asynchronous Images,
picture kept until the next revision is ready, pixmap cache): 0 of 73 / 130 decodes and 0 of 190 / 300 provider
thumbnail requests on the UI thread; library open 199 / 518 → 180 / 507 ms (within run-to-run noise). The
self-test "U038d … stepping through them in the edit workspace" (6 scans, two passes): 65 provider requests (24
decodes) on the UI thread before, 0 after.


### 3.5 Very large scans, U044 scenario (run at integration)
Machine: cloud Linux VM, 2 vCPU, 7 GB RAM (other jobs idle), Qt 6.8.3 offscreen, software Qt Quick renderer,
RelWithDebInfo; cache budget 502 MB. Input: `fkfixture --dpi 1200 --count 4 --bits 16 --seed 3` (10205 × 14031,
16-bit RGB LZW, 954 MB). Command: `FrameKeeper --self-test DIR --scan scan.tif --scenario largescan`
(`scenario-largescan.json`). One run, at 5767bae's tree (1.0.0-rc.2). Peak RSS is reset before each step.

| Step | Time | Peak RSS | Cache | Accounted peak |
| --- | --- | --- | --- | --- |
| Import → first picture / detection done | 6.1 s / 10.1 s | 465 MB | 32 MB | 197 MB |
| Canvas at fit / 100 % (Full shown) | 0.20 s / 0.69 s | 295 / 346 MB | 32 / 75 MB | 197 MB |
| Switch prints (4) | 52–70 ms each | 353 MB | 72 MB | 197 MB |
| Export all 4 image areas (318 MB written) | 12.9 s | 569 MB | 72 MB | 223 MB |
| Cancel an export / a detection midway | idle after 40 ms / 4 ms; no temp file, prints kept | 569 MB | 72 MB | 171 MB |
| Composite preview of a relinked print | 8.3 s (first preview) | 893 MB | 91 MB | 485 MB |
| Final export of that print | 7.4 s | 970 MB | 91 MB | 584 MB |
| Project of 3 such scans: import / each switch | 28.7 s / 0.22–0.23 s | 863 / 733 MB | 78 MB (≤ 3 proxies) | 584 MB |
| Project closed | — | RSS 682 MB (glibc keeps freed pages; malloc in use 54 MB) | 2 MB | — |

Reading: the cache stays far under its budget at every step; the accounted peak (transient buffers of the final
export at full resolution) is 584 MB, the RSS peak 970 MB — fine on 8 GB machines, the smallest the owner uses.
Cancelling is prompt and clean. After closing, the memory is free inside the allocator (54 MB in use), not
leaked. Not measured: macOS / Windows, GPU renderer, the owner's own 679 MB scans.

### 3.6 Stage A split search on touching prints (#104, U068), cloud Linux VM
Machine: cloud Linux VM, 4 vCPU Xeon 2.3 GHz, 15 GB RAM, g++ 13, RelWithDebInfo. Before = 5bbbe17, after = this
commit. Times are `secondsDetect` of `fkcli detect FILE --json`, best of 3 single runs for the single scans.

Slow scan (prints touching into one blob of 49 224 boundary corners; 200 dpi A4, 1701 × 2339):
`fkfixture --out a.tif --seed 1763135225 --dpi 200 --bits 8 --channels 3 --compression lzw --predictor 0
--layout single-strip --icc none --count 4 --types instax_wide --frames aged --content normal,dark,bright
--features none --background 0.08 --bg-gradient 0.04 --noise 0.006 --scan-mm 216x297 --tilt-max 5
--quarter-turns any`

| Input | Before | After |
| --- | --- | --- |
| The slow scan above | 35.4 s | 3.0 s |
| Touching prints (`fkfixture --touching`, 200–500 dpi; the slowest of 30, 5 prints at 500 dpi) | 6.2 s | 1.8 s |
| 273 scans, 4 at a time, summed (see below) | 312.7 s | 147.2 s |
| Slowest of the 273 | 42.7 s | 3.5 s |
| Ordinary scans (4 separate prints, 300–1200 dpi; 4 checked singly) | 0.31–0.78 s | 0.30–0.76 s |

The 273 scans: three `fkfixture` corpora of 40 (seeds 5, 11, 29; 200–1200 dpi, 8-bit) as tagged TIFF and as
untagged PNG, 30 touching-print scans, 3 single scans. The detection JSON without its timings is byte-identical
before and after for all 273 (SHA-256 of the canonical JSON per file). The search tries the same cuts and gets
the same rectangles: the refinement keeps the hull of the points that no refined cut can move to the other
side and re-sorts only the points near the cut; the coarse search sorts its sampled points once.

Reading: the worst case was the refinement, which built two convex hulls of all boundary points for each of up
to 4 × 7 × (2·step/0.5 + 1) cuts, at each of up to 3 levels. What is left of the 3.0 s is the coarse search
(2 axes × 13 angles × up to 113 positions, ≤ 1200 points each) and the type choice per part. Guard:
ctest `detect_split_blob_time` (the slow scan, stage A ≤ 10 s). CI runners, Release, the same scan after the
change (run 50270974586): Linux x64 2.89 s, macOS arm64 3.12 s, Windows x64 4.67 s; Windows finds 5 prints where
Linux and macOS find 3 (#105: equal-score cuts ranked in the standard library's order; fixed by a chosen
order, see `docs/PROGRESS.md`). Not measured: the old code on macOS and Windows, real scans of touching prints.

### 3.7 Camera raw: LibRaw with OpenMP (#124, U071), cloud Linux VM
Machine: cloud Linux VM, 4 vCPU Xeon 2.3 GHz, 15 GB RAM, g++ 13, RelWithDebInfo, idle. Before = d3d34b2 (LibRaw
0.22.3 without OpenMP), after = this commit (the same LibRaw built with `-fopenmp`). Files: three Fujifilm X-T4
RAF (X-Trans, 26 MP, 56 MB each) of branch `testdata/raw-2026-12`. One run each.

| Step | Before | After |
| --- | --- | --- |
| `fkcli info` (open = develop), DSCF7431 / 7435 / 9830 | 12.1 / 12.0 / 11.8 s | 4.1 / 4.1 / 3.8 s |
| `fkcli detect --expected 0`, DSCF7431 | 16.2 s | 8.1 s |
| Peak RSS of `fkcli info` | 478 MB | 549 MB |
| LibRaw `dcraw_process` alone, DSCF7431, 1 / 2 / 4 threads (`OMP_NUM_THREADS`) | 12.75 s | 11.82 / 6.25 / 3.66 s |

The developed pixels are bit-identical before and after for all three files and at 1, 2 and 4 threads (FNV-1a
of the 16-bit output: `9f866b487dd0b45a`, `17f44aab463a8e0a`, `e3d0b1fe45d40a7f`), and the detection JSON of
DSCF7431 without its timings is the same. Before the change 14 of 14 stack samples of an open were in
`LibRaw::xtrans_interpolate` on one thread; LibRaw runs its tiles under `#pragma omp parallel for` when built
with OpenMP. Guard: `CameraRaw.SamePixelsOnOneThreadAndOnMany` (an X-Trans mosaic DNG of 3 × 2 tiles, one
thread against at least four).

Not changed and not measured: macOS (Apple clang has no OpenMP runtime, LibRaw stays on one thread there; see
§3.14 for what replaces it);
Windows (by CI only; a desktop with more threads was not measured). Left in `fkcli detect` after the open:
about 4 s in the scale search of `detectMeasured` for a file without a trusted DPI (the mask of the
1390 × 2082 proxy is closed, filled and labelled again for every guess); `secondsDetect` in the JSON counts the
last pass only (0.2 s). The app still develops a raw file again for every `openScan`.

### 3.8 Detection passes: mask operations and repeated work (#110, U072), cloud Linux VM
Machine: cloud Linux VM, 4 vCPU Xeon 2.3 GHz, 15 GB RAM, g++ 13, Release (`-O3`), idle. Before = e113965
(U071), after = this commit. Wall time of `fkcli detect FILE --expected 0 --json`, best of 3. The detection JSON
without its timings is the same before and after for every file below.

| File | Passes | Before | After |
| --- | --- | --- | --- |
| Polaroid 600 cropped in the scanner, 1200 dpi tag, 4158 × 5055 (the #110 case: one sure print that fills the scan, then the shrunk-scan check) | 2 | 2.25 s | 1.25 s |
| Instax Mini cropped in the scanner, 600 dpi tag, 1276 × 2031 | 2 | 0.99 s | 0.62 s |
| Polaroid 600 cropped in the scanner, 600 dpi tag, 2079 × 2528, confidence 0.48 (nothing sure at the tag, so the full search runs) | 18 | 9.08 s | 3.27 s |
| `corp29/scan_0001.tif`, A4 at 1200 dpi with a tag, four prints | 1 | 0.43 s | 0.39 s |
| `corp11/scan_0020.tif`, A4 at 200 dpi with a tag, touching prints, nothing sure | 19 → 18 | 9.21 s | 4.16 s |
| The same scan as PNG without a tag | 18 | 6.79 s | 4.62 s |
| `c29/scan_0034.png`, A4 at 1200 dpi, 16-bit PNG without a tag (2.2 s of it is decoding) | 8 | 7.21 s | 4.86 s |
| DSCF7431.RAF, 26 MP, no tag (4.1 s of it is developing the raw file) | 19 | 7.98 s | 5.73 s |

Peak RSS is unchanged (pol1200 249 MB, c29 632 / 633 MB, RAF 549 / 550 MB). Sweeps on the same VM with the
RelWithDebInfo build, 4 files at a time: the 273 corpus scans 3 min 08 s → 2 min 16 s, the 395 single files
(360 single-print crops, 29 real photos, 3 RAF, 3 scanner crops) 2 min 37 s → 1 min 38 s.

Where the time was (callgrind on the 600 dpi Polaroid crop, 19 passes, and stack samples): a file without a
trusted resolution, and a tagged one whose tag finds no sure print, is detected once per resolution guess (up to
16 guesses of 0.2–0.7 s each on a 4–5 MP proxy with the RelWithDebInfo build), then once more for the result. Each pass thresholds the proxy and runs
8 erosions or dilations, 2 labellings and a hole fill on the mask. What changed:

| Operation on a 2079 × 2528 mask (`-O3`, one call) | Before | After |
| --- | --- | --- |
| Erode or dilate, radius 3–26 | 22–27 ms | 3.9–4.6 ms |
| Label components with boundary corners | 61 ms | 9.0 ms (4.4 ms without corners) |
| Fill holes | 21 ms | 3.3 ms |

- Erosion and dilation count along rows with a prefix sum and along columns with a row of running counts, so
  every inner loop walks memory in order (the column pass stepped a whole row per pixel).
- Labelling and hole filling work on runs of pixels in a row instead of single pixels. The numbering (by a
  component's first pixel in reading order) and the order of the boundary corners are the earlier ones.
- The first labelling of a pass needs labels only and no longer collects boundary corners; a component's
  rectangle is computed once instead of twice.
- Stage A (Lab conversion, background model, distance) does not depend on the resolution. `detectPrints`
  computes it once; it was computed again by the measured search, by the shrunk-scan check and by the
  sharp-print fallback.
- When the tag finds no sure print, the measured search fell back to the very pass that had just run at the
  tag and ran it again (2.2 s for `corp11/scan_0020.tif`); it is handed over instead.

Same results: `CvMasks.*` keeps the earlier erosion, dilation, labelling and hole fill word for word and
compares them with the new ones on 10 mask sizes × 8 kinds of mask (five deliberate errors in the new code
each turn it red). The detection JSON without timings is identical for all 273 + 395 files. Core tests
359/359, also under ASan + UBSan (191 s; 340 s before).

`secondsDetect` now covers every pass of a `detectPrints` call. Each pass timed itself, so the JSON showed the
last pass only: 0.2 s for the RAF above, whose detection took 3.9 s. Numbers of §3.6 and earlier are per pass.

Not done: the guesses still run one after the other (each is independent of the others; running them on
several threads would need its masks and labels once per thread, an estimated 70 MB each on a 5 MP proxy; not
built, not measured). Stage A itself, the
picture-area search per candidate and the split search of touching prints are as before. Windows and macOS: by
CI only.

### 3.9 PNG export: Deflate strategy (U073), cloud Linux VM
Machine: cloud Linux VM, 4 vCPU Xeon 2.3 GHz, 15 GB RAM, g++ 13, Release (`-O3`). Before = 6fcff73 (U072), after
= this commit. Wall time of `fkcli export FILE --expected 0 --format png` (open, detect, export every print),
one run each.

| Source | Prints written | Before | After | PNG bytes before → after |
| --- | --- | --- | --- | --- |
| `corp29/scan_0034.tif`, A4 at 1200 dpi, 8-bit | 4 (42–48 MB of pixels each) | 40.6 s | 5.7 s | 72.0 → 68.9 MB |
| `polaroid_51.tif`, real scan, 8-bit | 1 (41 MB) | 9.5 s | 2.5 s | 14.1 → 12.8 MB |
| `polaroid_13.jpg`, real scan, 8-bit | 1 (41 MB) | 11.5 s | 4.1 s | 16.9 → 16.0 MB |
| DSCF7431.RAF, `--bits 16` | 1 (52 MB) | 8.5 s | 7.3 s | 43.0 → 43.0 MB |
| `corp29/scan_0001.tif`, A4 at 300 dpi, `--bits 16` | 4 (3–6 MB) | 1.9 s | 0.9 s | 12.2 → 12.2 MB |

The same exports as TIFF and JPEG take 4.5 s and 6.5 s for the first row: PNG was 9 times slower than TIFF.
All 11 files decode to the same samples before and after (`fkcli bench diff`: 0 differing samples; ImageMagick
and Pillow read the new files).

Cause: libpng's default asks zlib to search for repeated byte strings (`Z_FILTERED`, level 6). After PNG's row
filters a scan or photograph has short runs and noise, no long repeats, and the search runs at 5 MB/s. With
zlib's run-length strategy (`Z_RLE`) the same rows are written at 60 MB/s. libpng and zlib alone, one print of
each kind, all row filters (libpng's choice per row, as before):

| Print | `Z_FILTERED` level 6 (before) | Level 4 | Level 1 | `Z_RLE` (after) | `Z_HUFFMAN_ONLY` |
| --- | --- | --- | --- | --- | --- |
| Real scan, 4097 × 5019, 8-bit | 11.7 s, 21.3 MB | 3.0 s, 20.9 MB | 1.2 s, 24.7 MB | 1.0 s, 19.3 MB | 0.9 s, 18.7 MB |
| Real scan from a JPEG, 4092 × 4972, 8-bit | 11.7 s, 24.2 MB | 3.2 s, 23.7 MB | 1.2 s, 28.2 MB | 1.0 s, 22.7 MB | 0.9 s, 22.5 MB |
| Camera raw print, 2936 × 2939, 16-bit | 2.4 s, 43.0 MB | 2.3 s, 43.0 MB | 1.6 s, 43.7 MB | 0.9 s, 43.0 MB | 0.8 s, 43.0 MB |
| White canvas 6000 × 4500 with two photos (as a contact sheet) | 5.0 s, 11.7 MB | 1.8 s, 11.5 MB | | 0.7 s, 10.7 MB | 0.9 s, 17.2 MB |
| One flat colour, 3000 × 3000 | 0.15 s, 0.03 MB | | | 0.12 s, 0.03 MB | 0.22 s, 3.4 MB |

`Z_RLE` is the one that is never larger on what the app writes; Huffman only cannot shrink flat areas. Where
`Z_RLE` loses: regular patterns such as an ordered dither (1023 × 1243: 0.09 MB before, 0.47 MB after), which
prints and scans do not contain. Guard: `Export.PngIsWrittenWithTheRunLengthStrategyAndReadsBackExactly` (the
zlib stream's level hint is 0 with this strategy and was 2; the 8- and 16-bit files read back exactly).

Not measured: Windows and macOS (same libpng and zlib sources, CI only). Not changed: TIFF (LZW / Deflate
with predictor) and JPEG encoding, and the full-file read-back that verifies every export.

### 3.10 Split search of merged components: coarse stage as a sweep (U074), cloud Linux VM
Machine: cloud Linux VM, 4 vCPU Xeon 2.3 GHz, 15 GB RAM, g++ 13, Release (`-O3`). Before = c5c6aed (U073), after
= this commit. Wall time of `fkcli detect FILE --expected 0 --json`, best of 3. The detection JSON without its
timings is the same before and after for every file.

| File | Before | After |
| --- | --- | --- |
| `32840025.jpg`, a film photo without prints, 3129 × 2074 (one pass of 2.9 s was the split search) | 3.73 s | 1.62 s |
| `32820036.jpg`, no prints | 2.00 s | 1.33 s |
| `32820016.jpg`, no prints | 1.87 s | 1.18 s |
| `32840024.jpg`, no prints | 2.83 s | 2.62 s |
| `32810014.jpg`, no prints | 1.19 s | 1.10 s |
| `corp11/scan_0020.tif`, touching prints, tagged | 3.94 s | 2.97 s |
| `corp8/scan_0009.tif`, touching prints, tagged | 2.25 s | 1.90 s |
| `touch/t12.tif`, `corp11/scan_0038.tif` | 1.68 s, 1.54 s | 1.63 s, 1.56 s |

Where the time was (callgrind, `32840025.jpg`, RelWithDebInfo): 70 % of the instructions of the run in
`splitByHull`, which tries to cut every component that is no card into card-sized parts. Its coarse stage tried
about 2900 cuts (2 axes × 13 tilts × up to 113 positions); for each it classified up to 1200 boundary points
and built the convex hulls of both sides, and the search calls itself for the parts of its four best cuts, three
levels deep. After the change the whole run needs 22.8 G instructions instead of 56.7 G, and `splitByHull`
9 G instead of 40 G.

The change: for one tilt the signed distance of a point from the cut can only fall as the cut moves along the
axis. A point therefore enters the low part once and leaves the high part once; both steps are found by
bisection with the expression that classified the point before. Each part's hull then grows from its hull one
step earlier and the points that came in (hull(hull(A) ∪ B) = hull(A ∪ B), exact for integer pixel corners), the
low part sweeping up and the high part sweeping down. The refinement of the four best cuts, their ranking
(#105) and the recursion are as before.

Same results: the earlier coarse search stays in the library as the reference (`coarseCuts(..., reference)`),
and `SplitSearch.*` requires both to return the same cuts, bit for bit, for 36 outlines (touching prints of
three film types at two scales, with and without ragged edges, and random shapes); five deliberate errors in
the sweep each turn it red. Detection JSON identical for the 273 corpus scans and the 395 single files. Core
tests 362/362; the 32 detection tests also under ASan + UBSan. Sweeps of all files (RelWithDebInfo, 4 at a
time): 2 min 16 s → 2 min 10 s and 1 min 38 s → 1 min 30 s; the gain is on the few files that reach the split
search with large components.

Not done: the refinement stage and the recursion still copy and sort all points of a part per call (about
4 G of the remaining 9 G instructions). Windows and macOS: by CI only.

### 3.11 Resolution search: several guesses at the same time (U075), cloud Linux VM
Machine: cloud Linux VM, 4 vCPU Xeon 2.3 GHz, 15 GB RAM, g++ 13, Release (`-O3`). Before = 7290fdc (U074), after
= this commit with its automatic setting (3 guesses at the same time on this machine). Wall time and peak RSS
of `fkcli detect FILE --expected 0 --json`, best of 3 (RSS: the highest of the 3). The detection JSON without
its timings is the same before and after for every file.

| File | Wall before | Wall after | Peak RSS before | Peak RSS after |
| --- | --- | --- | --- | --- |
| `polaroid_19.jpg`, phone photo of one print, 72 dpi tag, 7.4 MP proxy | 3.13 s | 2.12 s | 259 MB | 368 MB |
| `polaroid_13.jpg`, the same kind | 3.12 s | 2.06 s | 265 MB | 365 MB |
| `corp11/scan_0020.tif`, touching prints, the tag finds nothing certain | 2.91 s | 2.37 s | 177 MB | 270 MB |
| `c11c/scan_0020.png`, the same scan without a tag | 3.44 s | 2.92 s | 168 MB | 250 MB |
| `c29/scan_0034.png`, 1200 dpi A4 PNG without a tag, 6.4 MP proxy (2.8 s of it is the PNG decode and the proxy) | 4.60 s | 4.14 s | 632 MB | 745 MB |
| `32840025.jpg`, film photo without prints | 1.61 s | 1.38 s | 109 MB | 135 MB |
| `DSCF7431.RAF`, 26 MP camera raw (4 s of it is opening the file) | 5.67 s | 5.20 s | 549 MB | 549 MB |
| `pol1200.tif`, trusted tag: no search | 1.14 s | 1.10 s | 248 MB | 248 MB |

By the number of guesses at the same time (`--detect-threads N`, same build): `polaroid_19.jpg` 2.93 / 2.25 /
2.17 / 2.03 s and 259 / 324 / 369 / 422 MB at 1 / 2 / 3 / 4; `c29/scan_0034.png` 4.68 / 4.34 / 4.26 / 4.17 s
and 632 / 714 / 745 / 822 MB. One more guess at the same time costs 31–82 MB on these 6.4 and 7.4 MP proxies
(its masks, labels and outlines; 54 and 63 MB on average, 7–10 bytes per proxy pixel); the fourth saved 2–7 % more on this
4-vCPU machine. The automatic setting is therefore min(3, hardware threads − 1), at least 1: 110 MB over the
search on one thread in these measurements, and by the same rate about 160 MB for the largest proxy
(3000 × 3000, not measured). A machine with more cores was not measured.

The change: a file without a trusted resolution tag (and a tagged one whose tag finds no certain print) is
detected at up to 16 guessed scan sizes, then once more at the best. A guess's pass reads the proxy and the
shared stage A and writes only its own result, so the guesses run in batches of up to 3, one per thread
(`detail::inOrderAtOnce` over `detail::parallelFor`). Their results are taken in the order of the guesses, and
the guess that ends the search ends it as before; passes already made beyond it are dropped (processor time,
not waiting time). The final pass, the refinement and everything after are as before.

Same results: `Detection.GuessBatchesAreTakenInOrderAndEndWhereTheLoopEnds` checks the batching for every
count of guesses up to 18, 0–6 at the same time and every guess that ends the search (taken in order, once,
none beyond the end, none made beyond the batch); four deliberate errors in it each turn it red.
`Detection.GuessesOnSeveralThreadsGiveTheSameResult` compares every field of the result on 1 thread with 2, 3
and 4 threads for four scenes. Detection JSON identical for the 273 corpus scans and the 395 single files
(the real results depend little on the order: with the results of a batch taken in reverse, 2 of the 395
files change, which is why the batching has its own test). Data races: the tests that run several threads
(`ParallelDecode.*`, `ParallelFor.*`, the two above, `Detection.ParallelDecodingGivesIdenticalDetection`) pass
under ThreadSanitizer, as do four real files through `fkcli` at 4 threads; a deliberate race (the guesses
sharing one parameter block) gives the same boxes on the test scenes and is caught only by ThreadSanitizer, so
CI's job "Core sanitizers" now runs these tests under it. Core tests 364/364; the 34 detection tests also
under ASan + UBSan.

Not gained: sweeps that already run one file per core are 3–4 % slower (4 `fkcli` at a time, RelWithDebInfo:
1 min 30 s → 1 min 34 s for the 395 files, 2 min 10 s → 2 min 15 s for the 273), from the passes that are
made and dropped. The app detects one file at a time, so it has the gain of the table. Windows and macOS: by CI only.

### 3.12 Whole-file formats: one decoded copy for the sources open at the same time (U076), cloud Linux VM
Machine: cloud Linux VM, 4 vCPU Xeon 2.3 GHz, 15 GB RAM, g++ 13, Release (`-O3`). `fkcli bench reopen FILE`:
the time of `openScan`, of a second `openScan` while the first source is open, and of one more after both are
closed; accounted buffer bytes with one and with two sources open. Before this commit every open decoded, so
the last column is also the time and the memory of a second source before.

| File | First open | Second open while the first is open | Open after both are closed | Accounted, one / two sources |
| --- | --- | --- | --- | --- |
| `DSCF7431.RAF`, 26 MP camera raw | 3.96 s | 0.0001 s | 3.93 s | 149 / 149 MB (before, a copy each: 149 / 298) |
| `c29/scan_0034.png`, 143 MP 8-bit PNG | 2.18 s | 0.0001 s | 2.18 s | 410 / 410 MB (before, a copy each: 410 / 820) |
| `polaroid_19.jpg`, 20 MP JPEG | 0.24 s | 0.0001 s | 0.24 s | 59 / 59 MB (before, a copy each: 59 / 118) |
| `polaroid_51.tif` (TIFF: read in bands, not part of this) | 0.00 s | 0.00 s | 0.00 s | 0 / 0 |

The change: camera raw, PNG, JPEG, WebP and HEIC are decoded whole by `openScan`. The app opens a scan anew for
every job (a snap to an edge, the composite preview, each print of a full-print or final export, a new
detection, the 100 % view), so a camera raw scan was developed again each time, and each job held its own copy
of the pixels beside the one of the view. Now `openScan` asks `detail::sharedDecodedScan` (`decoded_share.hpp`):
when a source of the same file is alive and the file is still the one it decoded (size, modification time,
SHA-256 of the first 64 KiB), the new source takes its pixels; opens that arrive during a decode wait for it
instead of decoding too. Nothing is kept beyond the last source, so memory never exceeds what it was, and it is
lower whenever two sources overlap. `fkcli detect` opens once: its time and peak RSS are unchanged (RAF 5.18 s
and 549 MB, PNG 4.1 s and 745 MB, JPEG 2.0 s and 369 MB before and after).

Same results: `DecodedShare.*` (5 tests): the second source reads the same rows and metadata, with Chinese
and Japanese file names; accounted bytes stay at one copy and return to the start when the last source closes;
the next open decodes again; a replaced file is decoded again while the old source keeps what it read; size,
time and first bytes each tell a changed file; six opens at the same time decode once; a failing or throwing
decode is not shared and leaves no caller waiting. Eight deliberate errors (stamp ignored or one of its three
parts dropped, pixels kept after the last source, no waiting for a decode in progress, a failed decode keeping
its claim, waiters not woken) each turn a test red or stop it at its time limit. Detection JSON identical for
the 395 single files. Core tests 371/371; `io` label 122/122 under ASan + UBSan; the 17 threaded tests under
ThreadSanitizer (CI's list now includes `DecodedShare.*`); `-DFK_WERROR=ON` Release clean.

Not measured: the app itself (no Qt on this machine); the numbers are those of the core call the app makes.
Not done here (app code): the gain needs two sources that overlap. By the app's code that is the case while
the scan is shown at 100 % (the view keeps its source). A job that opens the same scan for one print after the other
(full-print export, final export) still decodes per print when the view's source is gone; holding the
previous print's source until the next one is open makes those share as well. Not told apart: a file
rewritten with the same size, the same modification time and other bytes only beyond its first 64 KiB.
Windows and macOS: by CI only.

### 3.13 PNG export of 16-bit files that hold 8-bit data (U077), cloud Linux VM
Reported by the Mac round (#124 comment of 2026-12-18): since U073 the 16-bit PNG exports of one of the
owner's scans are 25 % larger (44 → 55 MB), where §3.9 had measured 0–9 % smaller on five other exports.

Machine: cloud Linux VM, 4 vCPU Xeon 2.3 GHz, 15 GB RAM, g++ 13, Release (`-O3`). One real print
(`polaroid_51.tif`, 4097 × 5019, 8 bit) turned into three 16-bit scans: every value times 257, every value
through a tone curve (power 1.1, 256 different 16-bit values), and with ±200 levels of noise added (real
16-bit data). `fkcli export FILE --what print --format png --bits 16`, whole command, one run; file size of
the one print. "zlib search" = before U073 (strategy `Z_FILTERED`, level 6), "run-length" = U073–U076.

| Scan | zlib search | run-length | this commit |
| --- | --- | --- | --- |
| 8-bit data × 257 | 25.9 MB, 12.3 s | 35.8 MB (+38 %), 4.2 s | 31.2 MB (+20 %), 4.0 s |
| 8-bit data through a tone curve | 51.6 MB, 15.6 s | 63.2 MB (+22 %), 5.3 s | 55.5 MB (+8 %), 5.4 s |
| real 16-bit data | not run | 95.8 MB, 5.1 s | 95.8 MB, 5.0 s |

Cause: a 16-bit file whose samples take at most 256 values repeats byte pairs after PNG's row filters. zlib's
search for repeats uses them; its run-length strategy (repeats of one byte only) and plain Huffman coding do
not. Real 16-bit data has no such repeats: on 2400 × 2400 crops with noise, with 10, 12 or 14 bits padded or
bit-replicated to 16, and smoothed, run-length is within 1.3 % of the full search (encoder alone, libpng
1.6 with the project's zlib: 26.90 / 26.90, 21.10 / 21.12, 24.97 / 24.96, 17.22 / 17.42, 17.34 / 17.55 MB).

The change: zlib's fastest level (level 1, default strategy) writes the 8-bit kind as fast as run-length
(encoder alone 0.45 s against 0.44 s and 0.64 s against 0.54 s for 34.6 MB) and 10–13 % smaller; on real
16-bit data it would be 3 % larger and half as fast, so that stays on run-length. The PNG writer tells the
kind from the first rows it is given, before any is compressed (`detail::sixteenBitRowsHoldEightBitData`):
every channel has at most 256 different values and nine in ten of the steps between neighbouring values are
128 or more; flat channels are left out, and rows that are flat in every channel count as real 16-bit. A
wrong call costs size or time, never pixels: both settings write the same pixels (0 of 61.7 M samples differ
between the files of the builds before and after, all three scans).

Levels 2–4 would come nearer to the old size (level 4: 7.84 MB for the 10.04 MB run-length crop, 7.22 MB
with the full search) at 0.5–0.6 of the speed; not taken: speed ranks above size (owner, 2026-12-18).

Tests: `Export.SixteenBitRowsOfEightBitDataAreTold` (times 257, tone curve, a border of four levels, with a
flat alpha channel: yes; noise, a clean border of neighbouring values, 12 and 9 bits padded, one real channel,
flat: no; from one row and from 64) and
`Export.SixteenBitPngOfEightBitDataIsSmallerThanWithRunLengthAndReadsBackExactly` (red before: 873 376 bytes
against 875 492 for the same picture forced to run-length; exact read-back; the same file row by row and in
bands). Six deliberate errors each turn one of them red. Core tests 373/373; `export` and `io` labels 143/143
under ASan + UBSan; `-DFK_WERROR=ON` Release clean. Not measured: the owner's scan itself (it is on the Mac
only); whether it is of this kind is the next Mac round's check. 8-bit PNG is unchanged.

### 3.14 Camera raw without OpenMP: X-Trans demosaic tiles on std::thread (#124, U078), cloud Linux VM
Machine as in §3.7, Release. macOS has no OpenMP runtime (Apple clang), so §3.7 did nothing there: a Mac test
round measured 8.2 s for a 26 MP RAF. Where LibRaw is built without OpenMP the dependency build now compiles
a copy of LibRaw's `xtrans_demosaic.cpp` in which the tile loop runs on `std::thread`
(`cmake/deps/libraw/`, `fk_tile_threads.h`): one thread per core, at most 8. Nothing here was measured on a
Mac: the numbers are from this Linux VM with that path forced (`-DFK_LIBRAW_THREADS=ON` for the dependency
build), against the OpenMP build of §3.7 that Windows and Linux keep.

Where the time goes, LibRaw alone with the parameters of `image_raw.cpp`, DSCF7431.RAF, one thread: 11.95 s,
of which 11.1 s (93 %) between the end of "pre-interpolating" and the start of "converting to RGB", the
X-Trans interpolation. Bayer files (AHD) for comparison, synthetic mosaic DNG, one thread: 24 MP 1.88 s,
61 MP 4.70 s (0.85 s and 2.11 s with OpenMP on 4 threads); these stay on one thread on macOS.

| DSCF7431.RAF | 1 thread | 2 | 3 | 4 | OpenMP build, 4 threads |
| --- | --- | --- | --- | --- | --- |
| LibRaw alone (open, unpack, develop, copy) | 12.09–12.27 s | 6.66–6.86 s | 4.81–5.00 s | 4.05–4.22 s | 3.97–4.08 s |
| `fkcli info` (best of 3) | – | – | – | 4.12 s, peak RSS 549 MB | 3.92 s, 549 MB (one thread: 11.63 s, 479 MB) |
| `fkcli detect --expected 0` (best of 3) | – | – | – | 5.29 s | 5.17 s |

Same pixels: the FNV-1a values of §3.7 for the three RAF files (`9f866b487dd0b45a`, `17f44aab463a8e0a`,
`e3d0b1fe45d40a7f`) at 1 and 4 threads, DSCF7431 also at 2, 3, 8 and 64 (never more threads than rows of
tiles); the detection JSON of DSCF7431 equals the OpenMP build's but for times and memory. Memory: a thread's
buffer is 24.6 MB (512 × 512 × 94 bytes), as under OpenMP; 8 threads hold 197 MB during the interpolation.
The tile loop's body needs 496 bytes of stack (macOS gives a thread 512 kB).

The default build is untouched: with the option off, the generated `build.ninja` and `LibRawConfig.cmake` of
LibRaw are the same text as before this change (Linux). Checks of the forced path: core tests 375/375 (373
plus two for the helper), the default build 373/373 with `-DFK_WERROR=ON`; LibRaw itself built with
ThreadSanitizer: no report at 1, 4 and 8 threads on a 3-row X-Trans DNG and at 4 threads on DSCF7431, and a
report at once (exit 66) when all threads are given one buffer on purpose; LibRaw built with
AddressSanitizer: clean at 1, 4 and 8 threads. (UBSan stops in LibRaw's own code, a left shift of −1 in the
loop body, with or without this change.) Twelve deliberate errors: eleven turn `CameraRaw.*` red or crash
it (in the helper: a tile too many, the step ignored, the last tile lost, a thread number used twice or out
of range, no other thread started, returning before the threads end; in the rewritten loop: one buffer for
all threads, a step without the overlap, the first or the last row of tiles left out); the twelfth, the
calling thread not working while others do, gives the same pixels with one thread fewer.

Not measured: macOS itself (speed, Apple silicon's efficiency cores, the universal build) — by CI and the
next Mac round. Not done: real OpenMP on macOS (Apple's compiler does not support it; a runtime would have to
match each Xcode version), so Bayer demosaic and the Fujifilm-compressed and CR3 decoders stay on one thread
there.

### 3.15 Erosion and dilation of detection masks on bits (U079), cloud Linux VM
Machine as in §3.7. Before = 44cd540, after = this commit's `core/src/detection/cv.cpp` on it. A file without
a usable resolution is searched at up to 16 guessed resolutions (§3.8, §3.11), and every guess opens and
closes its masks: `corp11/scan_0020.tif` on one thread, callgrind (RelWithDebInfo): 152 erosions and
dilations, 16.1 of 43.0 G instructions (37 %). They counted set pixels per row and column with a byte a
pixel (U072). Now a mask is packed 64 pixels to a word, a dilation is an OR of a row with itself shifted
(the window doubled: 1, 2, 4, ... bits, then the rest) and the same over rows, an erosion is the dilation of
the inverted mask, and opening and closing stay packed between their two steps. After: 28.6 G instructions
for the file, 2.2 G of them in these operations.

| Release, best of 5, mask 2182 × 3000 (6.5 MP), radius 2 / 12 / 50 / 250 | Before | After |
| --- | --- | --- |
| erode, then dilate (two calls) | 13.0 / 11.7 / 11.5 / 11.6 ms | 4.9 / 4.3 / 4.3 / 5.4 ms |
| `openMask` (one call) | the same as the line above | 3.1 / 2.8 / 2.9 / 3.9 ms |

| `fkcli detect --expected 0`, Release, best of 3, wall | Before | After |
| --- | --- | --- |
| `corp11/scan_0020.tif` (untagged, 3 prints) | 2.47 s (one thread: 2.99 s) | 2.19 s (2.67 s) |
| `polaroid_19.jpg` (phone photo, 1 print) | 1.97 s (one thread: 2.88 s) | 1.67 s (2.43 s) |
| `polaroid_13.jpg` | 1.93 s | 1.77 s |
| `32840025.jpg` (film photo, no print) | 1.36 s | 1.33 s |
| `corp8/scan_0001.tif`, `corp29/scan_0034.tif` (tagged: one pass) | 0.36 s, 1.36 s | 0.35 s, 1.24 s |
| 395 single files, two at a time, sum of the detection times | 183.5 s | 169.4 s (−8 %) |

Peak RSS is unchanged (266 and 369 MB for the first two). Run to run the wall times move by about 0.15 s on
this VM (the first line was 2.29 s → 2.09 s in an earlier run); the tagged scans are within that.

Same results: the detection JSON without timings is identical for 395 single files and 273 corpus scans.
`CvMasks.*` keeps the code before U072 as the oracle; new
`CvMasks.ErodeAndDilateAcrossWordBoundariesAreTheEarlierOnes` (widths, heights and radii around 64 and 128,
radii larger than the mask, set pixels with other values than 1: 1584 cases). Fourteen deliberate errors in
the new code: thirteen turn `CvMasks.*` red; the fourteenth removes a mask of unused bits that an inversion
applies again before anything reads them. The path for a big-endian machine (pixel by pixel) passes the same
tests when forced. `CvMasks.*` and `Detection.*` 35/35 under ASan + UBSan; core tests 377/377, also with
`-DFK_WERROR=ON` Release (on the Develop thread's 243a000).

Left in the search after this (same profile): `detectWithDpi` itself 7.5 %, `sampleLab` 7.0 %,
`connectedComponents` 6.5 %, clearing new buffers 4.6 %.

### 3.16 The lines read along a print's sides, each sample once and in memory order (U081), cloud Linux VM
Machine as in §3.7. Before = 3c7a587, after = this commit on it. A profile of a phone photo of one print
(`polaroid_19.jpg`, one thread, callgrind, RelWithDebInfo, 28.0 G instructions): 23.5 % in `sideProfiles`,
the search for the picture's edges inside a print, then the Lab conversion of the proxy 13.4 %, component
labelling 11.9 %, JPEG decoding 10.8 %. Timed in a Release build (a temporary counter around the function):

| `sideProfiles`, Release | calls, samples | Before | After |
| --- | --- | --- | --- |
| `polaroid_19.jpg` (detection 2.05 s on one thread) | 4, 22.6 M | 0.77 s (34 ns a sample) | 0.37 s (16 ns) |
| `corp11/scan_0020.tif` (2.46 s) | 7, 20.9 M | 0.52 s | 0.33 s |
| `polaroid_600_colour_q0_p5_1000.jpg` (a crop, 0.21 s) | 5, 4.1 M | 0.091 s | 0.062 s |
| `corp8/scan_0001.tif` (tagged, 0.22 s) | 4, 1.2 M | 0.039 s | 0.020 s |

From each side the function reads lines of samples up to 47 % deep into the print, so every print is
sampled about twice over, and a print that fills the proxy means 5.6 M bilinear samples a call. Before, each
sample took the sine and cosine of the rectangle's angle again, all samples of a side went into a grid (17 MB
a side for such a print, cleared first), and for the left and right sides the grid was filled against the
image rows: each sample a whole image row (about 30 kB) further on in the Lab image. Now `detail::edgeLines` (`detect.cpp`) takes sine and cosine
once (`RectToProxy`, also used by the four other loops that sample inside a rectangle), keeps three lines
(or one line across) instead of the grid, and walks the samples along the image rows whichever side it is:
along the lines for two sides, across them for the other two, adding up per depth. Every depth gets the
same numbers added in the same order as before.

| `fkcli detect --expected 0`, Release, best of 3, wall | Before | After |
| --- | --- | --- |
| `polaroid_19.jpg` (phone photo, 1 print) | 1.54 s (one thread: 2.27 s) | 1.18 s (1.72 s) |
| `polaroid_13.jpg` | 1.55 s (2.07 s) | 1.24 s (1.64 s) |
| `corp11/scan_0020.tif` (untagged, 3 prints) | 2.05 s (2.46 s) | 1.87 s (2.32 s) |
| `32840025.jpg` (film photo, no print) | 1.13 s | 1.09 s |
| `instax_wide_white_q0_p2_1800.jpg` (a crop tagged 72 dpi) | 0.46 s (0.71 s) | 0.37 s (0.54 s) |
| `polaroid_51.tif` (one print, tagged 1200 dpi) | 0.87 s | 0.71 s |
| `corp29/scan_0034.tif`, `corp8/scan_0001.tif` (tagged: one pass) | 0.49 s, 0.22 s | 0.39 s, 0.20 s |
| 395 single files, two at a time, sum of the detection times (back to back) | 179.6 s | 148.7 s (−17 %) |

Peak RSS: 369 → 337 MB and 366 → 334 MB for the two phone photos, 266 → 245 MB for `scan_0020.tif`,
162 → 148 MB for the crop; unchanged (within 2 MB) for the others.

Same results: the detection JSON without timings is identical for 395 single files, 273 corpus scans, the
105 real files and 1440 tagged copies of single-print crops (the set of #130). New
`Detection.EdgeLinesAreTheOnesOfTheSampleGrid` keeps the earlier code (grid, sine and cosine for every
sample) as the oracle: 12 angles including 44°, 45°, 46° and the quarter turns, rectangles inside the image
and reaching outside it, all four sides, and the smallest sizes; `frac` and `grad` must be equal bit for
bit. Fourteen deliberate errors in the new code: twelve turn it red; the other two only choose the other
walk, which gives the same lines (that is the design; the test also requires that both walks are used).
`test_detection` 36/36 under ASan + UBSan; core tests 380/380, also with `-DFK_WERROR=ON` Release.

Not measured: Windows and macOS. On arm64 the compilers may fuse a multiplication and an addition into one
instruction; the expressions are the ones of the earlier code (the same operators on the same values), so
the same fusions apply, but only the CI's detection tests check it there.

Left for a phone photo after this: `sideProfiles` is still about a quarter of the thread time (16 ns a
sample: a bilinear sample of three channels and two colour differences), then the Lab conversion of the
proxy (a cube root or a power per value), component labelling and the JPEG decoder.

### 3.17 Lab conversion of the proxy: tone values looked up, bands on the detection threads (U082), cloud Linux VM
Machine as in §3.7. Before = 01e11ee, after = this commit on it. `detail::toLab` turns the proxy into the
Lab image every later step of detection measures colour differences in. It took 0.32 s for the 5.1 MP proxy
of a phone photo, more than a quarter of the 1.13 s that file's detection takes after §3.16: a power function for
each of the three values of a pixel (the sRGB tone curve; two for a linear source) and three cube roots,
61 ns a pixel on one thread.

Two changes, neither of which changes a value. The proxy of an 8-bit source holds few different values: 911
in the 15.4 million of `polaroid_19.jpg`, 236 in `corp11/scan_0020.tif`. `toLab` keeps the linear light of
the values seen last in 2048 slots (a slot holds a value's bits and its result) and computes a value only
when its slot does not hold it. And the pixels are converted in bands of 65,536 on the detection threads
(up to three, §3.11): `toLab` runs before the resolution guesses start, when those threads are idle. The
cube roots stay as they are.

| `detail::toLab`, Release, best of 5 calls | Values, different | Before | After, three threads | After, one thread |
| --- | --- | --- | --- | --- |
| `polaroid_19.jpg` (2048 × 2504) | 15.4 M, 911 | 0.32 s | 0.090 s | 0.23 s |
| `polaroid_51.tif` (2049 × 2510) | 15.4 M, 843 | 0.32 s | 0.091 s | 0.23 s |
| `corp11/scan_0020.tif` (1701 × 2339) | 11.9 M, 236 | 0.15 s | 0.045 s | 0.094 s |
| `corp29/scan_0034.tif` (2041 × 2807, half of it dark) | 17.2 M, 5746 | 0.16 s | 0.066 s | 0.14 s |
| `base16_P02_FULL_v001.dng` (linear, 1295 × 1040) | 4.0 M, 15,133 | 0.072 s | 0.020 s | 0.050 s |
| `own_linear.dng` (linear, 1061 × 1283) | 4.1 M, 33,072 | 0.11 s | 0.042 s | 0.12 s (0.110 → 0.125, 0.109 → 0.121) |
| `DSCF7431.RAF` (1390 × 2082) | 8.7 M, 570,843 | 0.15 s | 0.062 s | 0.16 s (0.151 → 0.158, 0.147 → 0.159) |

The last two rows are the cost of a lookup that finds nothing: in a raw file almost every value is new
(92 to 99 % of the values of a band in two RAF files, 62 to 87 % in `own_linear.dng`; 0 to 25 % in the
8-bit files and the scans, 7 to 69 % with a median of 8 % in the other DNG), and on one thread, which is
what a PC with one or two processor threads gets, the conversion of such a file is 4 to 13 % slower, 0.01 s.
Synthetic proxies of 5.1 MP with random values: all different 0.33 → 0.35 s on one thread, 0.13 s on three;
1021 values in random order 0.33 → 0.34 s and 0.13 s. A switch to the earlier loop where most values of a
stretch are new was tried and left out: with a threshold low enough to help the linear DNG it slowed the
8-bit files down (every band starts with empty slots; the phone photo on one thread 0.23 → 0.24 and
0.27 s), and it is a second path for 0.01 s.

| `fkcli detect --expected 0`, Release, detection time, best of 5 | Before | After |
| --- | --- | --- |
| `polaroid_19.jpg` (phone photo, 1 print) | 1.13 s (one thread: 1.64 s) | 0.86 s (1.52 s) |
| `polaroid_13.jpg` | 1.13 s (1.69 s) | 0.91 s (1.55 s) |
| `corp11/scan_0020.tif` (untagged, 3 prints) | 1.87 s (2.32 s) | 1.75 s (2.23 s) |
| `32840025.jpg` (film photo, no print) | 1.08 s | 1.01 s |
| `instax_wide_white_q0_p2_1800.jpg` (a crop tagged 72 dpi) | 0.38 s (0.56 s) | 0.32 s (0.52 s) |
| `polaroid_51.tif` (one print, tagged 1200 dpi) | 0.72 s | 0.48 s |
| `corp29/scan_0034.tif`, `corp8/scan_0001.tif` (tagged: one pass) | 0.40 s, 0.21 s | 0.30 s, 0.14 s |
| `DSCF7431.RAF` (decoding included: 4.7 s) | 0.75 s (1.06 s) | 0.68 s (1.05 s) |
| `own_linear.dng` | 0.23 s (0.24 s) | 0.16 s (0.25 s) |
| 395 single files, two at a time, sum of the detection times (back to back, twice) | 139.7 s, 138.6 s | 119.0 s, 118.7 s (−15 %, −14 %) |

Peak RSS unchanged (within 4 MB for every file above): the slots are 16 kB a thread.

Same results: the detection JSON without timings is identical for 395 single files, 273 corpus scans, the
105 real files and the 1440 tagged copies of single-print crops. New
`Detection.LabOfTheProxyIsTheOneOfEachPixel` keeps the earlier formulas, pixel after pixel, as the oracle
and requires every value of `toLab` to be equal bit for bit: 48 proxies (1021 values as a 2 × 2 average of
8-bit data gives, all different values, dark values around the tone curve's knee, a few values with 0, −0,
1, the knee and its neighbours; each as an sRGB and as a linear source; sizes from 1 pixel to several bands,
with one band exactly and one band and a pixel), each on 1, 2, 3 and 8 threads. Fourteen deliberate errors
in the new code: thirteen turn it red; the fourteenth compares a slot's value without its lowest 4 bits,
and two values that differ only there never share a slot (checked: the slot numbers of such a pair always
differ). `test_detection` 38/38 under ASan + UBSan, the new test and the two of §3.11 under TSan; core tests
382/382, also with `-DFK_WERROR=ON` Release.

Not measured: Windows and macOS. A value's result comes from the same expressions as before (`srgbToLab` is
now `linearSrgbToLab` after three `srgbToLinear`, which `color.hpp` defines inline), so whatever the
platform's power function returns for a value is what the lookup returns for it.

Left for a phone photo after this: `sideProfiles` (0.37 s of thread time, §3.16), the cube roots of this
conversion (0.09 s on three threads), component labelling, the JPEG decoder, and the rest of stage A (the
distance of every pixel from the background model), which runs on one thread and is not timed yet.

### 3.18 Mask clean-up of a pass: thresholds once, weak areas filtered by their runs (U083), cloud Linux VM
Machine as in §3.7, measured on 2026-12-22, when the VM ran slower and less evenly than for §3.17 (6c0e6f3,
which is §3.17 on the Develop branch, took 0.97 s for the phone photo that day; §3.17 measured 0.86 s). Before = 406acce, after =
this commit on it; every pair below was timed in turns in the same run.

A file without a usable resolution is tried at up to 17 resolutions, and every pass began by making its
foreground mask from stage A's distances: two thresholds over every pixel, an opening of the strong pixels,
a closing and a wide opening of the weak ones, a numbering of every weak component into a label image, two
loops over that image to keep the components holding a strong pixel, a closing, a hole fill, and the
numbering of what is left. Timed with temporary timers on 6c0e6f3 (Release, one thread, `polaroid_19.jpg`,
5.1 MP proxy, 17 passes): 0.65 s of the 1.44 s of detection, of which the thresholds 0.15 s, the first
numbering 0.09 s, the two keep loops 0.11 s and the second numbering 0.13 s. In stage A the distance of every
pixel from the background surfaces took 0.066 s on one thread while the detection threads were idle.

Three changes, none of which changes a pixel of a mask:
- The thresholds do not depend on the resolution. Stage A makes the strong and the weak mask once
  (`detail::thresholdMasks`); a pass copies them (`detail::foregroundOfPass`).
- `cv::keepComponentsWith` keeps the weak components that hold a strong pixel from their runs: a run notes
  whether it holds a strong pixel, a join of two components passes that on, and the runs of the components
  without one are cleared. No label image (4 bytes a pixel) is written or read.
- Runs are found 8 pixels at a time (`nextRun`: eight clear bytes, or eight set bytes, are one comparison),
  in `keepComponentsWith` and in `cv::connectedComponents`. And the distances of stage A are computed row by
  row on the detection threads (`detail::distanceFromSurfaces`).

| `fkcli detect --expected 0`, Release, detection time, best of 5 | Before | After | Peak RSS |
| --- | --- | --- | --- |
| `polaroid_19.jpg` (phone photo, 1 print) | 1.10 s (one thread: 1.86 s) | 0.80 s (1.44 s) | 337 → 320 MB |
| `polaroid_13.jpg` | 1.02 s | 0.77 s | 333 → 318 MB |
| `corp11/scan_0020.tif` (untagged, 3 prints) | 1.88 s (2.94 s) | 1.65 s (2.85 s) | 244 → 223 MB |
| `32840025.jpg` (film photo, no print) | 1.20 s | 1.16 s | 139 → 134 MB |
| `instax_wide_white_q0_p2_1800.jpg` (a crop tagged 72 dpi) | 0.34 s (0.56 s) | 0.32 s (0.53 s) | 148 → 141 MB |
| `polaroid_51.tif` (one print, tagged 1200 dpi) | 0.54 s | 0.43 s | 237 → 238 MB |
| `corp29/scan_0034.tif`, `corp8/scan_0001.tif` (tagged: one pass) | 0.32 s, 0.17 s | 0.28 s, 0.14 s | 328 → 333 MB, 135 → 137 MB |
| `DSCF7431.RAF` (decoding included: 5.7 s) | 0.82 s | 0.72 s | 549 → 549 MB |
| 395 single files, two at a time, sum of the detection times (back to back, twice) | 158.2 s, 171.1 s | 134.6 s, 130.9 s (−15 %, −23 %) | |

The two "before" sums differ by 8 %: that is the VM that day. Instruction counts (callgrind, one thread) do
not depend on it: `polaroid_19.jpg` 22.39 → 17.27 G (−23 %), of which all passes together 14.98 → 9.89 G,
`cv::connectedComponents` 3.12 → 1.45 G, `keepComponentsWith` 0.13 G, stage A 3.43 → 3.40 G with the thresholds
(0.09 G) now in it. `polaroid_51.tif` with its trusted tag, one pass: 10.55 → 9.88 G (−6 %); its one-thread
times were 0.62 to 0.89 s for both builds in four rounds, so no time is claimed for it on one thread.

Memory: a file tried at several resolutions has 5 to 21 MB less at its peak (no label image of the weak
components in each of the up to three passes running at the same time); a file with a trusted tag has up to
5 MB more (stage A keeps the two masks, a byte a pixel each, beside the copies of the one pass).

Same results: the detection JSON without timings is identical to 406acce for 395 single files, 273 corpus
scans, the 105 real files, the 1440 tagged copies of single-print crops and the 720 single prints in a margin
of #131 and #132. Tests, each with the earlier code or formulas as the oracle and equality required for
every pixel or bit:
- `CvMasks.ComponentsHoldingASeedAreKeptAsBefore`: 20 sizes around 8, 16 and 64 pixels up to a proxy's, 8
  kinds of mask with set pixels of any value, 8 kinds of seed (one pixel, a few, the mask's own pixels,
  another mask, only the last or only the first pixel of runs, none, all), and a seed of another size.
- `Detection.ForegroundOfAPassIsTheOneOfTheEarlierSteps`: 24 pictures of distances (faint areas with and
  without a strong core, strong lines too thin to survive the opening, rings, speckle, values exactly at a
  threshold) × 4 sets of radii. It also counts the cases in which leaving out the opening of the strong
  pixels, or the filter, would change the mask (more than 40 of 96 each), and checks that a pass leaves
  stage A's masks as they were.
- `Detection.DistanceFromTheBackgroundIsTheOneOfEachPixel`: 6 sizes × flat, tilted and full surfaces, on
  1, 2, 3 and 8 threads.
- `CvMasks.ComponentsAreNumberedAndOutlinedAsBefore` (§3.8) covers `connectedComponents` with the new run
  search.

Deliberate errors, one at a time: 13 in `cv.cpp` (12 turn `test_cv_masks` red; the 13th makes the
eight-set-bytes test stricter, which only sends more stretches to the byte loop and changes no result), 12 in
`thresholdMasks` and `foregroundOfPass` (all red), 7 in the distance (all red), and 4 where detection calls
the new functions (masks or thresholds swapped, radii swapped: 3 to 5 of the 389 core tests fail each time).
Before the clean-up was a function of its own, the 388 core tests did not notice when the filter was left
out or the strong pixels were not opened; that is why it is one now, with its own test. Core tests 389/389 in
Release with `-DFK_WERROR=ON` and in RelWithDebInfo; `test_detection` and `test_cv_masks` (50 tests) under
ASan + UBSan; the two new `Detection` tests, the one of §3.17 and the two of §3.11 under TSan.

Not measured: Windows and macOS. Nothing here depends on the platform's maths library: masks are bytes, and
the distance uses the expressions it used before, in the same order.

Left in a pass after this (instructions for the phone photo, one thread): the numbering of the final
components with their outlines 1.45 G, the hole fill 0.75 G, dilation 0.74 G (§3.15); outside the
passes the Lab conversion 2.70 G (§3.17) and the picture search inside a print 4.69 G (§3.16).

### 3.19 JPEG files: libjpeg-turbo with its SIMD code (U084), cloud Linux VM
Machine as in §3.7 (its processor has AVX2), measured on 2026-12-22. Before = ef5b012 (libjpeg-turbo 3.2.1
built with `-DWITH_SIMD=OFF`), after = this commit on it (the same library with its SIMD
code); the two builds were timed in turns.

After §3.18, opening the file was the largest single step of a phone photo that the earlier units had not
touched: 3.0 G of the 17.3 G instructions of `fkcli detect` on one thread, in libjpeg-turbo's C code for
the inverse DCT (1.48 G), the colour conversion (0.47 G) and the chroma upsampling. The library ships SIMD
code for exactly these steps (SSE2 and AVX2 on x86-64, chosen when the program runs; NEON on arm64), written
to give the results of its C code bit for bit. The dependency build had it switched off.

Now `cmake/deps` builds libjpeg-turbo with it (`FK_JPEG_SIMD`, default ON). The x86-64 code is assembly and
needs NASM or Yasm when the dependencies are built; without one libjpeg-turbo warns and builds in C, so a
missing tool gives a slower library and never a failed build (tried here with no assembler on the PATH). The
NEON code is C with intrinsics. A universal macOS build compiles the library once per architecture and joins
the slices with lipo, as for libwebp (#106), because libjpeg-turbo refuses two architectures in one build
when its SIMD code is on.

| Release, best of 5 to 10, builds in turns | Before | After |
| --- | --- | --- |
| Open `polaroid_19.jpg` (phone photo, 4096 × 5008, 4:2:0), `fkcli bench reopen` | 0.239 s | 0.150 s (−37 %) |
| Open `32840025.jpg` (3129 × 2074) | 0.116 s | 0.090 s (−22 %) |
| Open `polaroid_22.jpg` (1020 × 1240), a crop of 1800 px | 0.019 s, 0.013 s | 0.013 s, 0.008 s |
| `fkcli detect --expected 0 polaroid_19.jpg`, whole run | 1.18 s | 1.04 s (−12 %) |
| `fkcli detect --expected 0 32840025.jpg`, whole run | 1.29 s | 1.22 s (−6 %) |
| `fkcli export polaroid_19.jpg --what print --format jpg` (one 13.3 MB JPEG), whole run | 2.76 s | 1.85 s (−33 %) |
| The library alone on that photo: `djpeg`; `cjpeg -quality 92 -optimize` | 0.230 s; 0.308 s | 0.136 s; 0.131 s |
| Instructions, `fkcli detect polaroid_19.jpg`, one thread (callgrind) | 17.27 G | 15.61 G (−10 %) |
| Size of `fkcli` (Linux x86-64, Release) | 5.95 MB | 6.16 MB (+0.21 MB) |

In the instruction counts the inverse DCT goes from 1.48 G to 0.23 G and the colour conversion from 0.47 G
to 0.07 G; reading the Huffman codes (0.95 G) has no SIMD code and stays. Exports of scans change little
(`corp11/scan_0020.tif`, three prints as JPEG: 2.28 → 2.23 s, best of 3), since their JPEGs are small beside the rest
of the run. Peak memory is unchanged. Nothing here was measured on Windows or macOS.

Same results:
- The library alone: 1083 JPEG files of the test sets (real photos, scans, fixture crops) decode to the same
  pixels with and without the SIMD code. 5488 more cases made for this: 7 pictures from 1 × 1 to 1800 × 1433
  pixels × 8 chroma layouts × 4 qualities × baseline, progressive, restart markers, arithmetic coding,
  grey, fast DCT and optimised tables, each written by both builds (same bytes) and read by both at full
  size, without fancy upsampling and at half size (same pixels), also with the SIMD code held to SSE2
  (`JSIMD_FORCESSE2=1`) and switched off when the program runs (`JSIMD_FORCENONE=1`). No case differs.
- FrameKeeper: the detection JSON without timings is identical to ef5b012 for 395 single files, 273 corpus
  scans, the 105 real files and the 720 single prints in a margin; three exports as JPEG (the photo's
  print, that scan's three prints and its three pictures) are the same files byte for byte.
- `Jpeg.PixelsAndBytesAreTheSameOnEveryBuild` holds SHA-256 digests taken with the C build: of the pixels of
  eight small files, one per chroma layout (`tests/data/jpeg`), and of a real phone picture, and of the
  bytes and the pixels of five pictures written as the exporter writes them. It passes with the C library
  and with the SIMD library, and CI runs it on Linux and Windows (SSE2 / AVX2) and on macOS (NEON), where
  nothing could be compared by hand. Six seeded errors in `image_file.cpp` (fast DCT in the reader or the
  writer, plain chroma upsampling, standard Huffman tables, quality one lower, block smoothing off): five
  fail the test; block smoothing changes nothing in complete files.
- Core tests 390 of 390 with the SIMD library.

### 3.20 Windows package: without the Visual C++ redistributable's installer (U085), GitHub Windows runner
Sizes are those of the files the Windows job of `release.yml` writes (`ls -la` in its log, windows-2022,
Qt 6.8.3). Before = a1201b9 (run 51165866543), after = c89cd48 on it (run 51169772384), both on 2026-12-22.

`windeployqt` adds `vc_redist.x64.exe`, the installer of the Visual C++ runtime, to the folder it deploys
("Updating vc_redist.x64.exe." in the packaging log) unless it is told `--no-compiler-runtime`. The package
does not need it: `package-windows.sh` copies the runtime's DLLs next to `FrameKeeper.exe` (`msvcp140*`,
`vcruntime140*`, `concrt140`, `vcomp140`), nothing runs the installer, and it is compressed already, so it
went into the portable ZIP and the setup program at nearly its full size.

| | Before | After |
| --- | --- | --- |
| `FrameKeeper-1.0.0-rc.2-Windows-x64-portable.zip` | 61,771,607 bytes | 36,400,983 bytes (−25.4 MB, −41 %) |
| `FrameKeeper-1.0.0-rc.2-Windows-x64-Setup.exe` | 49,949,927 bytes | 26,152,497 bytes (−23.8 MB, −48 %) |
| Files in the unpacked ZIP | 1388 | 1387 |

No file the app loads changes. In the "after" run the unpacked ZIP and the installed program pass
`check-package.py` (which now also refuses a `vc_redist*.exe` beside the app; on a mock folder it reports
the file and exits 1), the packaged and the installed app pass the self-test (572 passed, 0 failed), and
the install, upgrade from v0.6.0-alpha.1 and v0.5.0, rollback and uninstall steps all pass. The installer
deletes a `vc_redist.x64.exe` that an earlier build put into the program folder; no step of the run shows
that deletion at work. The runner has Visual Studio, so the run does not show the app starting on a PC
without any Visual C++ runtime; that is as before this change, and the DLLs that make it start there are
the ones `check-package.py` requires.

With U084 the ZIP is 25 kB and the setup program 19 kB larger (libjpeg-turbo's SIMD code; run 51163127134).

### 3.21 Refinement: a scan held in memory is read from memory; prints of several sizes in one pass (U086), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-26. Before = a0ad220, after = this commit on it; every
pair below was timed in turns in the same run, best of 5, whole runs of `fkcli detect` (the `secondsDetect`
of its output leaves out the refinement of ordinary detection).

The refinement reads the lines across every print's sides from the full-resolution file in one pass, 64 rows
at a time. When the pass has 32 MB or more to decode it opens up to three further readers of the file, so
that the bands are decoded side by side (§3.2). But a TIFF of up to 128 MB decoded is in its source's cache as
a whole by then: building the proxy has read every row. The further readers start with empty caches and
decode the file a second time. With temporary timers on 46c67c7, `corp11/scan_0005.tif` (2551 × 3508, 16
bit, deflate, 53.7 MB decoded): the pass took 0.363 s with three readers and 0.006 s from the cache. A file
that does not fit the cache still gains from the readers (`corp29/scan_0027.tif`, 859 MB decoded, LZW tiles:
1.62 s with them, 3.53 s without), so that stays.

- `detail::holdsWholePicture(src)`: the source's cache holds as many bytes as the picture has.
  `detail::decodeThreadsFor(bytes, src)` is 1 then, and `refineItems` asks it. A count forced with
  `setDecodeThreads` is kept (benchmarks, tests).
- `refineItems` has a second form with a resolution per print; how far it looks around a side, and what
  counts as a corner zone or a ramp, follow from the print's own resolution, and nothing else in a print's
  result depends on the other prints. `refineBySize` (photos taken at an angle: prints nearer to and further
  from the camera) uses it where the file is not held in memory: all size groups share one pass instead of
  one pass, and one decoding of those rows, per group. A photo that is held in memory (every JPEG, PNG and
  small TIFF) is still read group by group: a pass costs nothing there, and only one group's samples are in
  memory at a time (first tried with one pass for all: +28 MB at the peak of a 12 MP phone photo with two
  groups, for no time).

| `fkcli detect`, whole run | Before | After |
| --- | --- | --- |
| `corp11/scan_0005.tif` (16 bit, deflate, 53.7 MB decoded, 3 prints) | 0.89 s (refinement 0.343 s) | 0.58 s (0.037 s) |
| `corp8/scan_0029.tif`, `corp29/scan_0029.tif` (the same kind) | 0.87 s, 0.86 s | 0.54 s, 0.52 s |
| `corp11/scan_0009.tif` (418 MB, uncompressed: no further readers before either) | 0.97 s | 0.99 s |
| `corp29/scan_0027.tif` (859 MB decoded, LZW tiles: not held, readers kept) | 3.39 s | 3.27 s |
| `corp8/scan_0001.tif` (8 bit, 26.8 MB decoded: under 32 MB) | 0.22 s | 0.22 s |
| `polaroid_19.jpg` (12 MP phone photo) | 0.92 s | 0.92 s |
| `--perspective`: 6144 × 8192 16-bit LZW TIFF of three prints on wood, two size groups (302 MB decoded) | 5.38 s | 4.94 s |
| `--perspective`: the same size, 12 prints of one size | 5.96 s | 5.97 s |
| `--perspective`: `phone-wood-3p-a.jpg` (JPEG, two groups) | 2.53 s | 2.52 s |
| 120 corpus TIFFs, sum of the refinement times (one run each; before first, then after first) | 17.2 s, 16.8 s | 15.9 s, 15.6 s |

The whole-run sums of those two rounds say nothing: whichever build runs first on a file reads it from
the disk (80.4 s against 73.9 s, then 73.2 s against 78.0 s).

Three of the 120 corpus scans are of the kind that gains (16 bit, 300 dpi, compressed: 32 to 128 MB
decoded); they lose a third of their run. Scans at 600 dpi and more, 8-bit scans at 300 dpi and
uncompressed files take the same path as before, and their times differ by the noise of the VM. Peak RSS:
unchanged for files held in memory (`phone-wood-3p-a.jpg` with `--perspective` 236 → 234 MB); the large TIFF
with two size groups 426 → 438 MB, the samples of both groups being in memory during the one pass.

Same results: the detection JSON without timings is identical to a0ad220 for 395 single files, 273 corpus
scans, the 105 real files, the 1440 tagged copies of single-print crops and the 720 single prints in a
margin (those with the reading of this unit and again with U087 on it); with `--perspective` for the 395,
the 273 and the 105, and for 58 photos of prints at an angle (the 6 public phone photos, 36 made-up photos
of 1 to 50 prints, the 14 photos filed with issues, the two large TIFFs), there also with
`--detect-threads 1`. Tests:
- `Detection.RefinementWithAResolutionPerPrintIsTheOneOfEachPrintAlone`: one card at three sizes in a scan;
  the call with a resolution per print must give every print, bit for bit, the outline, picture area and
  statistics of a call for that print alone, in five variants (proxy scale 2, 4, 8, with and without a reach,
  a locked side, sides kept where unmeasured, outlines along the edge points), and another result for the
  large print when all get the small print's resolution.
- `Detection.PrintsOfSeveralSizesShareOnePassUnlessTheSourceHoldsThePicture`: four prints in three size
  groups behind a source that counts the passes over it: three when it says it holds the picture, one when
  not, the same results both ways, each the one of the print alone at its group's resolution.
- `Detection.RefinementOfAScanHeldInMemoryOpensNoFurtherReader`: a 16-bit LZW TIFF of 43 MB decoded; a source
  that has not read the file opens further readers where the machine has the cores, the one that holds it
  opens none (`detail::siblingReadersOpened`), and both give the same outlines.
- `ParallelDecode.ASourceHoldingItsWholePictureIsReadByOneWorker`: `holdsWholePicture` before a read, after
  a full read and after the cache has let go of rows; the worker count for each; a forced count kept.

Deliberate errors, one at a time: 10 in `refineItems` (the resolution, reach, corner zone and ramp of
another print or of the first; the flag for outlines along the edge points dropped in either form), 5 in
`parallel_read.cpp`, 1 where `refineItems` asks for the worker count, 10 in `refineBySize` (which sources
get one pass, the resolution of a group, the reach, the flag, the group limit): every one turns one of the
four tests red. One more, the flag left unused in the first form, does not compile with `-DFK_WERROR=ON`.
Core tests 403/403 in Release with `-DFK_WERROR=ON`.

Not measured: Windows and macOS. The choice depends only on the size of the file and of the cache.

### 3.22 Prints at an angle: outlines and readings on the detection threads, one reading per card size (U087), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-26. Before = a0ad220, after = this commit on U086
(§3.21); timed in turns in the same run, best of 5, `fkcli detect --expected 0 --perspective`.

With the option on, a 12 MP phone photo of three prints took 2.9 s against 0.6 s without it (a11bcb6, 4
cores). A profile of that run (callgrind, 28.3 G instructions): 55 % in `detectTilted`, all of it on one
thread while the detection threads were idle; reading every outline as every film type 6.65 G, the outlines
of the photo 6.5 G, the refinement 2.1 G. What changed, none of it changing a result:
- `cardOutlines` cuts the photo at up to nine levels (distance from the background, lightness, whiteness) and
  takes the outlines of each cut. A cut depends on nothing but its level, so the cuts run several at a time
  (`detail::inOrderAtOnce`, §3.11) and their outlines are added in the order of the cuts, as before. The
  same for the even areas of each edge level, for the card placed around each picture
  (`cardsAroundPictures`) and for the reading of each outline in `detectTilted`.
- `readTilted` read a straightened outline once per film type. Polaroid 600 and Polaroid Round have the same
  card (88 × 107 mm), the reading does not depend on the type it is tried for, and an equal score never
  replaced the earlier one: a card size is read once.

| `fkcli detect --perspective`, whole run (detection time) | Before | After |
| --- | --- | --- |
| `phone-wood-3p-a.jpg` (12 MP, three prints on wood) | 2.53 s (2.39 s) | 1.68 s (1.54 s) |
| `phone-wood-3p-b.jpg` | 2.63 s (2.50 s) | 1.73 s (1.59 s) |
| `phone-bed-2p-close.jpg`, `phone-glass-1p.jpg` | 1.39 s, 1.30 s | 1.11 s, 1.07 s |
| `phone-hand-1p.jpg`, `phone-stone-1p.jpg` | 1.78 s, 1.65 s | 1.41 s, 1.37 s |
| made-up photo of 12 prints, tilted camera | 3.59 s (3.37 s) | 2.63 s (2.41 s) |
| made-up photo of 50 prints | 2.78 s (2.67 s) | 1.74 s (1.63 s) |
| four prints on a checked cloth | 1.91 s (1.84 s) | 1.28 s (1.21 s) |
| 6144 × 8192 16-bit LZW TIFF, three prints on wood (with §3.21: 4.94 s) | 5.38 s (4.44 s) | 3.73 s (2.80 s) |
| the same size, 12 prints | 5.96 s (5.18 s) | 4.85 s (4.07 s) |
| 120 corpus TIFFs (straight scans), sum of the detection times, once in each order | 218.5 s, 221.5 s | 147.0 s, 152.6 s (−32 %) |

On one thread (`--detect-threads 1`, detection time, best of 4) nothing is slower beyond the noise of the VM:
`phone-wood-3p-a.jpg` 2.92 → 2.80 s, `phone-glass-1p.jpg` 1.56 → 1.51 s, the 50 prints 3.02 → 3.06 s, the
large TIFF 5.78 → 4.93 s (§3.21 and the one reading per card size). Peak RSS, largest of 4 runs: `phone-wood-3p-a.jpg` 234 → 236 MB,
`phone-glass-1p.jpg` 228 → 217 MB, the 50 prints 225 → 225 MB, the large TIFF 426 → 441 MB (§3.21: 438 MB).
Each cut holds two masks of the proxy's size while it runs, a byte a pixel.

Same results: the detection JSON without timings is identical to a0ad220 with `--perspective` for 385
photos of prints at an angle (the 6 public phone photos, 159 made-up photos of 1 to 50 prints on eight
tables, with five film types, with decoys and without any print, from 1 × 1 to 12288 px wide, 204 crops whose border cuts cards, the 14
photos filed with issues, the two large TIFFs), each also with `--detect-threads 1`, and for 395 single
files, 273 corpus scans and the 105 real files; without the option for those 395 + 273 + 105, the 1440
tagged copies of single-print crops and the 720 single prints in a margin. Tests:
- `Detection.OutlinesOfAPhotoAreTheSameOnAnyNumberOfThreads`: `detail::cardOutlines` on three real photos
  (`tests/data/real`), on 1 thread against 2, 4 and 8: the same outlines and pictures in the same order.
- `Detection.PrintsAtAnAngleOnSeveralThreadsGiveTheSameResult`: `detectPrints` with the option on for two
  of them, 1 thread against 2 and 4, every field of every print.
Both run under TSan in CI (the threaded tests there are 20 now); locally without a report. Deliberate
errors: each of the four loops in turn takes its results as they complete instead of in order. For
the cuts and for the even areas the two tests are red in 3 of 3 runs. For the cards around pictures and for
the readings they stay green: the prints of a photo are sorted after those loops, so the test photos give
the same prints in any order (the order still decides between outlines of equal size and confidence, which
these photos do not have). There the order rests on `inOrderAtOnce` itself, which has its own test
(§3.11), and on the comparison above.
Core tests 405/405 in Release with `-DFK_WERROR=ON`.

A test that compares thread counts cannot see a change that is wrong on every count; that is what the
comparison with a0ad220 above is for. Not measured: Windows and macOS (the threads are the ones of §3.11).

Not touched: sampling the Lab proxy for a straightened card (`sampleLab`, 18.6 % of the instructions of
that run at a11bcb6).

### 3.23 Prints at an angle: the search for a round picture area only for the reading that is taken (U088), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-26. Before = f0b2958, after = this commit on it; timed
in turns in the same run, best of 5, `fkcli detect --expected 0 --perspective`, whole run (detection time).

Since small prints are looked for (#142, 1df51ba), a made-up 12 MP photo of 50 prints on a table took 5.4 s
with the option on, against 1.8 s before (ba776c1, which found 16 of them; f0b2958 finds 41). A profile of
that run on one thread at f0b2958 (callgrind, 84.7 G instructions): `readTilted` reads 220 outlines, 531
straightened cards in all (one per card size and turn within 20 % of the outline's proportions), and 251 of
those readings ended with the search for a round picture area (`roundFrameByStep`, #97): 44 G, 52 % of the
run. That search is for a print whose picture area was not found by the colour of its frame and whose card
has the size of a round film type (Polaroid 600 and Polaroid Round, 88 × 107 mm); a small print's picture
area is often not found that way. Most of these searches could not matter: the reading was of a neighbouring
card size, or another reading of the same outline was taken.

What changed, none of it changing a result:
- `detectInner` is `innerByFrame` (film type, orientation and picture area by the frame's colour) followed by
  `roundFrameByStep`, as before for the ordinary passes. For a straightened card `detail::readCardStart` does
  the first part and says whether the search is still to do, and `detail::readCardRound` does the search.
- `readTilted` takes, of the readings that are of their card's size and whose picture area can be shown in
  the photo, the first with the lowest score. A reading whose picture area was only placed scores the same
  whether the search then finds a round picture area or not (the film type's score, the proportions and a
  fixed part), so its score is known before the search. The readings are gone through from the lowest score
  up, in their order where scores are equal, the search is run for those on the way that still lack it, and
  the first that can be taken ends it. A score that is not a number (none seen) runs every search, as before.
- The search looks for the circle at two places of the card in a blurred copy of it; the copy is made once
  for both (`StepGrid`), which is 0.5 G of that run.

| `fkcli detect --perspective`, whole run (detection time) | Before | After |
| --- | --- | --- |
| made-up photo of 50 small prints, tilted camera (41 found) | 5.38 s (5.27 s) | 3.81 s (3.70 s) |
| the same from straight above (47 found) | 5.26 s (5.15 s) | 3.88 s (3.77 s) |
| 42 prints | 3.53 s (3.42 s) | 3.34 s (3.23 s) |
| 30 prints, 12 prints | 3.45 s, 2.87 s | 3.45 s, 2.82 s |
| `phone-wood-3p-a.jpg`, `phone-wood-3p-b.jpg` (12 MP, three prints on wood) | 1.92 s, 1.96 s | 1.95 s, 1.89 s |
| `phone-bed-2p-close.jpg`, `phone-glass-1p.jpg` | 1.46 s, 1.32 s | 1.45 s, 1.30 s |
| `phone-hand-1p.jpg`, `phone-stone-1p.jpg` | 1.77 s, 1.48 s | 1.73 s, 1.48 s |
| six decoys on grey, four prints on a checked cloth | 1.67 s, 1.06 s | 1.64 s, 1.06 s |
| 6144 × 8192 16-bit LZW TIFF, three prints on wood | 4.00 s (3.06 s) | 3.96 s (2.98 s) |
| `patterned-491-2k.jpg` (a round picture in a patterned frame, straight scan) | 1.76 s | 1.78 s |

The 50 prints on one thread (`--detect-threads 1`, best of 4): 7.91 → 5.31 s; instructions of that run 84.7 →
53.4 G (−37 %), searches 251 → 79. On one thread the 30 prints 4.91 → 4.86 s, `phone-wood-3p-a.jpg` 2.83 →
2.83 s. Only photos of many small prints gain: where the frame's colour shows the picture area there was no
search to leave out (`phone-wood-3p-a.jpg` runs one now). Without the option nothing changes, also for the
scans that the search is for (`patterned-491-2k.jpg` 0.77 → 0.79 s, `patterned-494-2k.jpg` 0.78 → 0.77 s).
Peak RSS, largest of 5 runs, is the same within 1 MB for every row but one (`phone-bed-2p-close.jpg` 220 →
210 MB): 296 → 297 MB for the 50 prints, 237 → 238 MB for `phone-wood-3p-a.jpg`, 442 → 442 MB for the TIFF.
A straightened card is made again for a reading that gets the search, instead of kept.

Same results: the detection JSON without timings is identical to f0b2958 with `--perspective` for 371 photos
of prints at an angle (the 6 public phone photos, 141 made-up photos of 1 to 50 prints on eight tables, with
five film types, with decoys and without any print, 204 crops whose border cuts cards, the 18 photos filed
with issues, the two large TIFFs), each also with `--detect-threads 1`, and for 395 single files, 273 corpus
scans and the 105 real files; without the option for those 395 + 273. The version before the last change to
`readTilted` (which only removed a test that left out 3 of 79 searches) was also compared without the option
for the 105 real files, the 1440 tagged copies of single-print crops and the 720 single prints in a margin.
Tests:
- `Detection.ACardReadInTwoStepsIsTheCardReadAtOnce`: `readCardStart` + `readCardRound` against `readCard`
  for four real prints and two made ones (`tests/data/real`), each card as detection finds it, seen from each
  of its four sides and 3 % smaller, with the search's two steps (0.5 and 1 mm): every field, the number of
  searches, and that a search which finds nothing leaves the reading as it was. 20 of the 60 readings find a
  round picture, 12 search without finding one, 28 need no search.
- `Detection.RoundSearchOnlyWhereNeededGivesTheSame`: the prints of a photo with
  `detail::setRoundSearchWhenNeeded(false)`, which reads every card with `readCard` as the code before this
  unit did, against the default: every field of every print. From `detectPrints` for a made table of five
  small Polaroid 600 prints (25 searches before, 5 now) and three real files, and from `detail::detectTilted`
  alone for four photos the test makes of the two real prints with a round picture in a patterned frame
  (turned, seen from one side, one of them an eighth of the scan's size so that the search takes its coarser
  step) and one
  real photo of three prints: there the round picture is found by this search only. The number of searches
  is bounded (one per print on the table, one per photo for the five photos).
Deliberate errors, 28 in all, each built and run against these tests: `readCardRound` not copying back one of
the five things it changes, not passing one of the three it is given, not clearing its mark; `readCardStart`
not saying that a search is open, asking only after the reasons are gone, or doing the search itself; the
search reporting wrongly, looking at one place twice, with the grid of another step; in `readTilted` the
order reversed, the search never run,
going on after the reading that is taken, open readings scored by the film type alone (more searches, same
prints: the bound catches it), open or complete readings left out, every search run, the other step, another
card size for either part. 26 are red. One is no error (readings still open at the end are skipped; they
could not be taken anyway). One stays green: ending the walk at the first reading although its picture
area cannot be shown in the photo. It needs a photo where the best reading is of a picture cut by the
border and the next one is a round picture in a patterned frame; a build with that error gives the same
JSON for 216 of the photos above (165 whole photos and 51 of the crops), so nothing here shows it.
Core tests 409/409 in Release with `-DFK_WERROR=ON`.

Not measured: Windows and macOS. Left for a later unit: the search itself (11.5 G for the 79 searches of
that run), `sampleLab` for the straightened cards (7.4 G), the outlines of the cuts (`outlinesOf`,
`signedDistance`, `cv::median` and `fitLineRobust` together 12.9 G).

### 3.24 Prints at an angle: the lines of an outline, medians and the order of the refinement's pixels (U089), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-26. Before = 1cc15c1, after = this commit on it; timed
in turns in the same run, best of 5, `fkcli detect --expected 0 --perspective`, whole run (detection time).

A profile of `phone-wood-3p-a.jpg` with the option on (one thread, callgrind, 26.2 G instructions at 1cc15c1)
showed five places that did more work than their result needs:

- `signedDistance(Line, Vec2)`, one dot product, was a call into another translation unit: 1.1 G of that
  run, and 3.6 G of the 50-print photo of §3.23 (264 M calls). It is inline in `fk/geometry.hpp` now.
- `cv::median` takes its vector by value. `fitLineRobust` passed it a vector that it kept, for every
  candidate line and every round, so all distances were copied each time (`cv::median` 1.1 G in all).
  `cv::medianInPlace` reorders the vector it is given; `fitLineRobust` uses it and no longer allocates
  inside its 12 rounds.
- `fitLineRobust` starts from the line through two of the points (up to 192 candidates) whose distances to
  all points have the lowest median. A candidate is now left as soon as more than half of its distances are
  not below the best median so far: its median cannot be lower then, and is not computed. 1.9 → 0.7 G for
  the fits of that run.
- For each side of an outline, `quadAround` takes the line through two of up to 40 outline points that has
  the most points within 1.5 px (up to 780 lines, each counted over all points of the side). A count now ends
  when the points still to come cannot bring it above the most so far (`cv::countNearLine`, called from
  `detail::lineThroughMost`, which is that search moved out of `quadAround`). `outlinesOf` 4.3 → 2.2 G.
- `refineItems` puts the pixels it will read, one entry per sample of every profile across a side, in the
  order of the file (row, then column) and sorted all of them by comparison: 2.1 G, 8.2 % of that run. The
  rows are now counted, each entry is put into its row's range in place, and only the entries of one row are
  sorted by column (`detail::sortByRowAndColumn`, 0.2 G). Which of two entries of one pixel comes first is
  not the same as before and cannot matter: both get that pixel.
  (U090, §3.25, reads the profiles without that list: `detail::sortByRowAndColumn` and its test are gone
  again.)

| `fkcli detect --perspective`, whole run (detection time) | Before | After |
| --- | --- | --- |
| made-up photo of 50 small prints, tilted camera (41 found) | 4.15 s (4.03 s) | 3.37 s (3.25 s) |
| the same from straight above (47 found) | 4.62 s (4.51 s) | 3.75 s (3.63 s) |
| 42 prints | 3.55 s (3.43 s) | 2.61 s (2.50 s) |
| 30 prints | 3.46 s (3.35 s) | 2.82 s (2.71 s) |
| 12 prints | 3.11 s (2.88 s) | 2.56 s (2.34 s) |
| `phone-wood-3p-a.jpg`, `phone-wood-3p-b.jpg` (12 MP, three prints on wood) | 1.90 s, 1.93 s | 1.69 s, 1.74 s |
| `phone-bed-2p-close.jpg`, `phone-glass-1p.jpg` | 1.40 s, 1.18 s | 1.21 s, 1.13 s |
| `phone-hand-1p.jpg`, `phone-stone-1p.jpg` | 1.71 s, 1.51 s | 1.60 s, 1.41 s |
| 6144 × 8192 16-bit LZW TIFF, three prints on wood | 4.67 s (3.52 s) | 4.58 s (3.40 s) |

The times of this table and of §3.23 are of different runs of the machine and are not to be compared with
each other (the 50 prints: 3.81 s there after U088, 4.15 s here before this unit, for 53.4 G instructions
both times); before and after within a table are.

On one thread (`--detect-threads 1`, best of 4): the 50 prints 5.49 → 4.55 s, the 42 prints 5.66 → 4.21 s,
`phone-wood-3p-a.jpg` 2.95 → 2.67 s. Instructions on one thread: `phone-wood-3p-a.jpg` 26.2 → 23.7 G
(−10 %), the 50 prints 53.4 → 45.0 G (−16 %; `outlinesOf` 13.2 → 5.3 G, `fitLineRobust` 7.0 → 2.9 G, the
order of the pixels 3.4 → 0.3 G). The 42 prints gain a quarter of their time; their instructions were not
counted.

Without the option the same code runs in the refinement (the order of the pixels) and in a few line fits,
and nothing measurable changes: `corp11/scan_0005.tif` (47 MB, three prints) 0.65 → 0.60 s and on one
thread 0.71 → 0.71 s, 8.72 → 8.68 G instructions (60 % of them decode the TIFF); a 27 MB scan of one print
0.33 → 0.32 s; the 903 MB
tiled LZW TIFF `corp29/scan_0027.tif` 4.17 → 4.25 s (reading it is most of that); `phone-wood-3p-a.jpg`
0.65 → 0.66 s; the 16-bit TIFF photo 2.07 → 2.15 s; the 50 prints 0.57 → 0.52 s.

Peak RSS, largest of 5 runs, is the same within 2 MB for every row of both lists but one
(`phone-bed-2p-close.jpg` 223 → 209 MB; §3.23 had 210 MB for the code that is Before here, so that file's
peak differs from run to run): 297 → 296 MB
for the 50 prints, 237 → 236 MB for `phone-wood-3p-a.jpg`, 443 → 442 MB for the TIFF photo, 322 → 321 MB
for `corp11/scan_0005.tif`, 468 → 467 MB for the 903 MB TIFF. The row counts of `sortByRowAndColumn` are two
numbers per row of the file that is touched.

Same results: the detection JSON without timings is identical to 1cc15c1 for 4077 files, each also with
`--detect-threads 1`. With `--perspective`: 167 photos of prints at an angle (the 6 public phone photos, 141
made-up photos of 1 to 50 prints on eight tables, with five film types, with decoys and without any print,
the 18 photos filed with issues, the two large TIFFs), 204 crops whose border cuts cards, 395 single files,
273 corpus scans and the 105 real files. Without it: the 395 single files, the 273 corpus scans, the 105
real files, 1440 tagged copies of single-print crops and 720 single prints in a margin; and the 110 runs of
the sweep with wrong resolution tags give the same types, confidences and resolutions.

Tests, each against the code before this unit, which the test holds word for word:
- `CvLines.RobustLineFitIsTheEarlierOneBitForBit`: line and weights of `cv::fitLineRobust` for 0 to 4000
  points along a line, without noise and with it, with up to 80 % of the points elsewhere (204 sets), for one
  point 40 times, for a staircase of whole-pixel positions (many equal distances) and for two sides of a
  corner: every number equal bit for bit.
- `CvLines.MedianInPlaceIsTheMedian`: the value for 0 to 1000 numbers with many equal ones, and the vector
  still holds the same numbers.
- `CvLines.CountNearALineEndsOnlyWhenItCannotBeTheMost`: `cv::countNearLine` for 400 point sets and seven
  numbers to beat: the full count whenever that is more than the number to beat, never more than it
  otherwise; that it does end early (in more than 100 of the cases); a point at the distance itself is not
  near.
- `Detection.TheLineOfASideIsTheOneTheFullCountsGave`: `detail::lineThroughMost` for 300 outlines of 0 to
  900 points along one to three lines a few pixels and degrees apart, with strays: the same line, bit for
  bit, as the search with full counts.
- A fifth test held the order of the refinement's pixels against `std::sort` by row and column (none, one,
  three entries of one pixel, 2 to 50 000 entries over 1 to 3000 rows and 1 to 4000 columns, profiles across
  a side in both directions). It went with that list in U090 (§3.25).
Deliberate errors, 22 in all, each built and run against these tests (the two at call sites against the
whole suite): `fitLineRobust` leaving a candidate one distance too early, with exactly half of the distances
not below the best, or with half counted one too low, and keeping the first round's distances for the scale
of later rounds; the median taking the upper of two middle values; the count ending one point too early,
counting points at the distance, saying one less; the rows' entries not sorted by column, sorted from the
right, the last row left unsorted; `refineItems` not ordering at all (36 tests red); `lineThroughMost`
counting against a number 3 or 1 too high, within 1 px, taking a later line with as many points, not
keeping the most; `quadAround` not using the line found (2 tests red). 18 are red. Four are no errors and
give the same results: counting the distances above the best median instead of those not below it (fewer
candidates are left early), computing the median of a candidate that was left (more than half of what the
vector then holds is still not below the best, so it is never taken), ending a count one point later, and
swapping an entry that is already in its row with itself.
Core tests 414/414 in Release with `-DFK_WERROR=ON`.

Not measured: Windows and macOS. What is left in that profile (23.7 G): `cbrtf` in the conversion to Lab
2.4 G, which no exact change makes cheaper; `sampleLab` 4.5 G; the copies of `cv::median` for the side
profiles of the ordinary passes 0.3 G; the search for a round picture area (§3.23).

### 3.25 Refinement: the pixels of the profile lines without a list of them, six bytes a position (U090), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-26. Before = d2c1fa2, after = this unit on it (the
commit is on 18c97c4, which differs from d2c1fa2 in no detection source).

Asked by the Develop thread: with perspective correction on, a 9692 × 11680 flatbed scan of four Polaroids at
1200 dpi (`testdata/real-scans-0001/img20260702_0001-mosaic.tif`, 8-bit RGB, 56 MB deflate) peaked at 539 MB
against 392 MB without, with the same 226 MB accounted both times.

What held it (massif, one thread, heap at the peak 517 MB with the option, 397 MB without): `refineItems`.
With the option on every outline that may be a card is refined before it is read, here 25 at once instead
of the four prints, and at 1200 dpi each has 129 000 positions on its profile lines (3 215 175 in all,
518 460 for the four prints). For every position the pass kept an entry in a list sorted by row and column
(24 bytes) and a converted value (20 bytes): 141 MB, against 23 MB for the ordinary pass. Nothing else
differed.

Now `detail::readSpans` reads the profiles band by band: the rows that are needed are counted, the bands are
the ones of the earlier pass (64 rows from each first row needed), each band knows the lines that cross it,
and a line's positions are computed again where they are read instead of being looked up in a sorted list.
The store keeps the source's own numbers, 6 bytes a position; `detail::samplesOfSpan` converts them when a
line is analysed, with the expressions of the earlier pass. The store counts in the memory budget
(`MemCategory::other`), and so does each straightened card of `readTilted` while it is read.

| `fkcli detect`, peak RSS (accounted peak), largest of 5 runs | Before | After |
| --- | --- | --- |
| the flatbed scan, with `--perspective` | 539 MB (226 MB) | 451 MB (251 to 270 MB) |
| the same on one thread | 539 MB | 436 MB |
| the same without the option | 391 MB (226 MB) | 373 MB (229 MB) |
| 6144 × 8192 16-bit LZW TIFF photo of 12 prints, with `--perspective` | 540 MB | 424 MB |
| the same size, three prints on wood, with `--perspective` | 442 MB | 408 MB |
| made-up 12 MP photo of 50 small prints, of 12 prints, with `--perspective` | 296 MB, 286 MB | 228 MB, 223 MB |
| `phone-wood-3p-a.jpg`, `phone-bed-2p-close.jpg`, with `--perspective` | 236 MB, 223 MB | 223 MB, 209 MB |
| `phone-glass-1p.jpg`, `phone-hand-1p.jpg`, with `--perspective` | 225 MB, 226 MB | 222 MB, 226 MB |
| `corp29/scan_0027.tif` (903 MB tiled LZW TIFF, four prints), without the option | 467 MB | 447 MB |
| `corp11/scan_0005.tif` (47 MB, three prints), `phone-wood-3p-a.jpg`, without the option | 321 MB, 199 MB | 321 MB, 199 MB |

Heap at the peak of the scan with the option on, one thread: 517 → 397 MB; the refinement's own part of it
141 → 19 MB (the ordinary pass: 23 → 3 MB).

What is left of the difference to the run without the option (451 against 373 MB) are the straightened
cards: detection uses at most three threads (§3.11), each reads one card at a time, and a card of this scan
is 11 to 32 MB in the proxy's Lab numbers. They are in the accounted peak now. Forced to more threads than
the product uses, the peak follows the threads and not the refinement: `--detect-threads 8` 657 → 663 MB,
`--detect-threads 12` 757 → 745 MB (accounted 226 → 386 MB).

| whole run (detection time), best of 5, in turns in one run | Before | After |
| --- | --- | --- |
| the flatbed scan, with `--perspective` | 5.71 s (4.64 s) | 4.89 s (3.94 s) |
| the 16-bit TIFF photo of 12 prints, with `--perspective` | 6.06 s (5.20 s) | 5.28 s (4.29 s) |
| the 16-bit TIFF photo of three prints, with `--perspective` | 4.96 s (3.65 s) | 4.79 s (3.68 s) |
| 50 small prints, 12 prints, with `--perspective` | 3.47 s, 2.84 s | 3.30 s, 2.34 s |
| `phone-wood-3p-a.jpg`, `phone-bed-2p-close.jpg`, with `--perspective` | 1.92 s, 1.30 s | 1.85 s, 1.31 s |
| `phone-glass-1p.jpg`, `phone-hand-1p.jpg`, with `--perspective` | 1.31 s, 1.79 s | 1.27 s, 1.78 s |
| one thread, with `--perspective`: the flatbed scan, `phone-wood-3p-a.jpg`, 50 prints (best of 3 or 4) | 8.39 s, 2.92 s, 5.24 s | 7.91 s, 2.91 s, 5.11 s |
| the flatbed scan, `corp11/scan_0005.tif`, without the option | 1.52 s, 0.68 s | 1.52 s, 0.65 s |
| `phone-wood-3p-a.jpg`, the 16-bit TIFF photo of three prints, without the option (best of 9) | 0.74 s, 2.17 s | 0.74 s, 2.14 s |

The 903 MB TIFF without the option took 4.1 to 4.5 s with either build, the one that ran first in a pair
being 0.2 s faster both times; reading the file is most of that.

Where many outlines are refined the pass is also faster: no list of all positions is filled and sorted, and
141 MB less are written.

Same results: the detection JSON without timings is identical to d2c1fa2 for 4085 files, each also with
`--detect-threads 1`. With `--perspective`: 168
photos of prints at an angle (the 167 of §3.24 and the flatbed scan of this section), 204 crops whose
border cuts cards, 395 single files, 273 corpus scans and the 105 real files. Without it: that flatbed
scan and the 6 public phone photos, the 395 single files, the 273 corpus scans, the 105 real files, 1440
tagged copies of single-print crops and 720 single prints in a margin; and the 110 runs of the sweep with
wrong resolution tags give the same types, confidences and resolutions.

Tests:
- `Detection.TheSamplesOfALineAreTheOnesTheEarlierPassStored`: `readSpans` and `samplesOfSpan` against the
  lines of the earlier pass, held in the test word for word, with every pixel read by itself: 410 spans
  across a 523 × 391 scan (seven bands, the last one short), out of it on every side, wholly outside, in one
  row, in one column, across the border of two bands, of one position and of none, one of them twice; for
  8-bit and 16-bit RGB and grey scans and for 8-bit and 16-bit scans with a linear tone curve. Values, the
  position along the line and the outside mark of every sample equal bit for bit; the progress ends at 1.
- `Detection.SpansReadByOneReaderOrSeveralAreTheSame`: 6000 spans over a 43 MB scan read by several readers
  and, from a source that holds the picture, by one: the same numbers.
- `Detection.RefinementOfALinearScanFindsTheEdgesOfTheEncodedOne`: a dim print on a dark table, stored with
  a linear tone curve (16 bits) and sRGB-encoded (8 bits): the refinement measures the same sides, with the
  same contrast within 5 % and corners within 0.5 px. In linear numbers the contrast is a sixth and no side
  is measured (#112). No test of the suite held this for the refinement before.
Deliberate errors, 29 in all, each built and run against the first two tests (the five at the call sites
against the whole suite): the pixel of a position (column rounded up, one step further, last column left
out, outside judged by the column alone); the pass (a band's last row not counted, a span only in the band
of its first row, not in the band of its last row, starting with the band after its first row, a band's
first or last row not taken, the pixel of the row above, a 16-bit number read as its first byte, the second
channel twice, numbers written one position on, progress that ends at a half, a span's rows from one
position only); the conversion (an 8-bit number divided by 65535, the grey value not repeated, a linear
source not encoded, every source encoded, the position instead of the pixel centre, the pixel corner, the
pixel centre for a position outside the scan); the call sites (a line starts one position late, lines read
without the part further inside, the samples of another line, a sample taken one position late: 2 to 32
tests red; the linear source not told: green until the third test was added, red with it). All 29 are red.
Core tests 419/419 in Release with `-DFK_WERROR=ON`.

A first version asked `linearEncoded` for every line, which opens the scan's colour profile each time: a
phone photo with a profile took 30 s instead of 3 s with the option on. The scan of this section has no
profile and did not show it; the timing of the phone photos did. It is asked once per pass now, as before.

Not changed, and not measured on Windows or macOS: the rest of that peak is the same with and without the
option (TIFF chunk cache 149 MB, proxy 85 MB, its Lab copy 85 MB, the distance image 28 MB, masks about
30 MB; the Lab copy, the distance image and the masks are not accounted, as before).

### 3.26 The masks of a pass as bits; the lines along a print's side with one term a run (U091), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-26. Before = 36f713a, after = this unit on it (the
commit is on e7f5982, which differs from 36f713a in detection only by when a file is searched a second
time; 1838 files were compared again there, see below).

Since 26d2f60 a grainy file whose prints are not all sure is searched a second time on smoothed pixels
(0.42 → 0.90 s for one such scan), so what a search costs counts twice there. Profile of such a scan
(`corp11/scan_0010.tif`, 1701 × 2339 at 200 dpi; nothing sure is found at its tag, so each search makes 17
passes at other resolutions too; one thread, callgrind): 14.77 G instructions, of which

- 4.06 G in the masks of the passes (`detail::foregroundOfPass`, 34 calls): every opening and closing
  packed its mask into bits and unpacked it again, a byte a pixel in between (`pack` 0.92 G, `unpack`
  0.82 G), the holes were filled and the weak components filtered on bytes (`fillHoles` 0.80 G,
  `keepComponentsWith` 0.15 G), and the dilations themselves took 1.19 G;
- 4.58 G in the lines read inward from the four sides of a candidate (`detail::edgeLines`, 24 calls with
  26 M samples of the proxy's Lab numbers): `sampleLab` 3.18 G as a call from another function, 1.40 G
  around it.

Now stage A hands its two masks to the passes as bits (`cv::BitMask`), and a pass keeps them as bits
through every step: opening, closing, the filter of the weak components and the filling of holes work on
64 pixels a word (`cv::openMask`, `cv::closeMask`, `cv::keepComponentsWith`, `cv::fillHoles` for bits; the
runs and their joins are the ones of the byte versions), and the foreground is unpacked once at the end.
A pass that takes the mask found by sharpness no longer makes its own first. `sampleLab` is in the header
and always in line, and `edgeLines` takes the term of a sample's position that does not change along a run
once for the run (the sums are the ones of `RectToProxy::at`, in its order).

| `corp11/scan_0010.tif`, one thread, instructions | Before | After |
| --- | --- | --- |
| whole run | 14.77 G | 11.77 G |
| masks of the passes (`detail::foregroundOfPass`) | 4.06 G | 1.85 G |
| lines along the sides (with the band samples of `innerByFrame`) | 4.70 G | 3.89 G |

`phone-wood-3p-a.jpg` with `--perspective`, one thread: 24.01 → 21.89 G.

| whole run (detection time), best of 7, in turns in one run | Before | After |
| --- | --- | --- |
| `corp11/scan_0010.tif` (17 passes a search, searched twice) | 1.28 s (1.24 s) | 1.07 s (1.02 s) |
| `touch/t28.tif` (the same kind, two prints) | 1.37 s (1.28 s) | 1.24 s (1.15 s) |
| `phone-wood-3p-a.jpg`, `phone-hand-1p.jpg`, without the option | 1.75 s, 2.48 s | 1.57 s, 2.38 s |
| `polaroid_23.jpg` (72-dpi JPEG of one print), a film scan without prints | 0.62 s, 0.65 s | 0.58 s, 0.59 s |
| `corp11/scan_0003.tif`, `corp11/scan_0005.tif` (found at the tagged resolution: one pass a search) | 0.92 s, 0.65 s | 0.91 s, 0.64 s |
| the 9692 × 11680 flatbed scan of §3.25 | 1.42 s (0.43 s) | 1.31 s (0.38 s) |
| with `--perspective`: `phone-wood-3p-a.jpg`, `phone-bed-2p-close.jpg`, `phone-hand-1p.jpg` | 1.66 s, 2.30 s, 2.11 s | 1.55 s, 2.15 s, 2.13 s |
| with `--perspective`: 50 small prints, 12 prints, the flatbed scan | 3.06 s, 2.25 s, 4.92 s | 2.97 s, 2.15 s, 4.46 s |
| with `--perspective`: `corp11/scan_0010.tif` | 1.64 s | 1.49 s |
| one thread (best of 5): `corp11/scan_0010.tif`, `touch/t28.tif`, `corp11/scan_0003.tif` | 1.77 s, 1.63 s, 1.19 s | 1.50 s, 1.39 s, 1.20 s |
| one thread: `phone-wood-3p-a.jpg` without and with `--perspective`, 50 prints with it | 2.33 s, 2.50 s, 4.79 s | 2.00 s, 2.36 s, 4.29 s |

A file whose prints are found at its tagged resolution makes one mask a search and gains nothing
measurable; a file that is tried at many resolutions gains 10 to 16 %, on one thread 15 %. Wall times of single runs on this machine
scatter by 5 to 8 %, which is why the binaries ran in turns.

Peak RSS (largest of the runs) is the same or lower: 263 → 259 MB and 264 → 262 MB for the two scans tried
at many resolutions, 220 → 212 MB for `corp11/scan_0003.tif`, 244 → 231 MB for `phone-wood-3p-a.jpg`,
373 → 361 MB for the flatbed scan (453 → 437 MB with `--perspective`), 94 → 91 MB for the JPEG. A pass held
two byte masks and a packed copy before and holds bits and one byte mask now, and stage A no longer keeps
its two byte masks (2 bytes a proxy pixel) for the length of the search. `fkcli` is 6 468 176 → 6 496 960
bytes (+29 KB: the sample in line at 13 places, and the bit versions beside the byte versions, which the
other callers keep).

Detection JSON identical to 36f713a (apart from times and memory) for 5581 files, each also on one thread:
without the option 395 single files, 273 corpus scans, 105 real files, 1440 tagged crops, 1800 margin crops
(tag of 72 dpi, true tag, none, 300, half size), 228 grainy and print-less files and 7 photos; with it 168
photos, 204 border crops, 395 + 273 + 105 and 188 grainy and print-less files. The scan-with-wrong-tag
sweep (10 scans × 11 tags) gives the same counts. On e7f5982, again against its own base and also on one
thread: 395 + 273 + 105 + 228 and 360 margin crops without the option, 168 photos, 204 border crops and the
105 real files with it, identical.

What is left in that profile (11.77 G): the samples of the lines along the sides 3.9 G (about 100
instructions a sample in line, the arithmetic of one bilinear sample of three numbers; fewer only by taking
fewer samples, which is not this unit), the dilations 1.19 G, the second search's smoothing and grain
measure 0.97 G (and three tenths of the run's first-level cache misses), stage A twice (Lab numbers, blur,
distances) about 2.3 G.

### 3.27 The second search's smoothing in one pass over the rows; grain counted, not put in order (U092), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-27. Before = 282690e, after = this unit on it (the
unit was made on 3f6d3df and moved three times with the branch; the comparisons below name their base).

A file whose prints are not all sure is searched a second time on smoothed pixels when it is small or
grainy (26d2f60, 0665a8f). Before that search, `grainy` put the steps between neighbouring pixels (every
second pair of every third row: 0.66 M for a 1701 × 2339 proxy) into a list and put the list in order
around its median, and `smoothed` copied the proxy and went over the copy four times, a line at a time
through a buffer. Two of the four passes went down the columns, where each value read and written lies
20 KB from the last one (§3.26: three tenths of the first-level cache misses of a scan searched twice).

Now `detail::grainy` counts the steps at or below the limit: the median is above the limit exactly when at
most half of the steps are not. `cv::average3x3Twice` makes both averagings in one pass over the rows: of
each of the two stages it keeps the three rows last made (seven rows of buffers), reads the proxy once and
writes the result once. Every value is the sum it was, in the same order, `((before + itself) + after) / 3`,
so the smoothed proxy is the earlier one bit for bit.

| the two steps alone, on noise (best of 7) | Before | After |
| --- | --- | --- |
| 1701 × 2339: smoothing, grain measure | 209 ms, 11.7 ms | 35 ms, 3.3 ms |
| 2182 × 3000 (a proxy of full size) | 444 ms, 21.8 ms | 64 ms, 5.6 ms |
| 1000 × 700 | 15.8 ms, 1.9 ms | 6.7 ms, 0.5 ms |

| whole run (detection time), best of 7, in turns in one run | Before | After |
| --- | --- | --- |
| searched twice: `corp11/scan_0010.tif`, `corp11/scan_0003.tif`, `touch/t28.tif` | 1.04 s (0.99 s), 0.94 s (0.76 s), 1.12 s (1.03 s) | 0.86 s (0.81 s), 0.77 s (0.59 s), 0.96 s (0.86 s) |
| searched twice: `phone-wood-3p-a.jpg`, `phone-hand-1p.jpg`, without the option | 1.42 s, 2.22 s | 1.15 s, 1.96 s |
| searched once: `corp11/scan_0005.tif`, `polaroid_23.jpg`, a 150 dpi JPEG scan, a 3000 px JPEG of four prints | 0.61 s, 0.58 s, 0.18 s, 1.06 s | 0.63 s, 0.55 s, 0.18 s, 1.10 s |
| with `--perspective`, searched twice: `corp11/scan_0010.tif`, `phone-bed-2p-close.jpg` | 1.59 s, 2.06 s | 1.45 s, 1.80 s |
| with `--perspective`, searched once: `phone-stone-1p.jpg`, 12 prints, a film scan without prints | 1.36 s, 2.12 s, 2.24 s | 1.36 s, 2.21 s, 2.21 s |
| one thread (best of 5): `corp11/scan_0010.tif`, `corp11/scan_0003.tif`, `phone-wood-3p-a.jpg` | 1.40 s, 1.27 s, 2.03 s | 1.22 s, 1.11 s, 1.77 s |

Instructions, one thread (callgrind): `corp11/scan_0010.tif` 11.75 G → 10.98 G; a photo of 12 prints with
`--perspective`, which is not searched twice, 31.186 G → 31.186 G (its 2.12 s → 2.21 s above is the scatter
of this machine).

Peak resident memory is the same within 1 MB in all 18 runs (the smoothed proxy is filled as it is made
instead of being a copy that is then changed). `fkcli` is 6 507 184 → 6 507 416 bytes.

Results: the detection JSON apart from the time and memory fields is byte for byte the earlier one, each
file also run on one thread, on four heads of the branch as it moved: against 3f6d3df 4313 files (without
the option: 7 phone photos, 273 corpus scans, 720 of the margin set, 105 real scans, 1440 tagged copies, the
395 files of the format list, 228 grainy and print-less files; with `--perspective`: 168 photos, 204 cut
crops, the 273, the 395 and the 105), against 4b906f3 2445 files (300 made-up scans on 25 grounds as PNG and
as JPEG, 70 copies of a real scan, 84 pale frames on white, 80 corpus scans as JPEG, 1080 of the margin set
with other tags, and 531 with the option), against 282690e 1308 files (the 395, the 273, the 105, the 300
JPEG scans, the 70 copies, 165 photos with the option), against da2e775 619 files (the 273, the 70, 200 of
the JPEG scans, 76 photos and print-less files with the option). No file differs. The tag sweep of ten corpus scans
gives the same table.

Seeded errors (39, one at a time, in `average3x3Twice`, `grainy`, `smoothed` and their two calls): 38 turn
a test red, one does not compile.

### 3.28 The proxy's box sums in whole numbers, without a division a pixel (U093), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-27. Before = f9902c0, after = this unit on it.

`buildProxy` reads the source once and gives every proxy pixel the mean of the `scale` × `scale` source
pixels it covers. Its loop turned every sample into a double, divided the column by the scale (a 64-bit
division by a number known only at run time) to find the proxy pixel, and added the sample to that pixel's
sum. A profile of `img20260702_0001-mosaic.tif` (9692 × 11680, deflate, one thread, 26.15 G instructions)
has 3.33 G there, 12.7 %; the file's three decodes are 55.7 % (`inflate_fast` 31.8 %, zlib's `adler32`
10.8 %, libtiff's `horAcc8` 13.1 %) and are not this unit.

`detail::addRowToBoxSums` walks a row proxy pixel by proxy pixel and adds its samples as whole numbers; the
sums of a proxy row are `uint64_t`. A double held the same whole numbers exactly (a sum is at most
scale² × 65535), so the quotient and the float made of it are the earlier ones bit for bit.

| alone (`-O3`, best of 5), per source pixel | Before | After |
| --- | --- | --- |
| 8-bit RGB, 9692 px wide, scale 5 | 2.64 ns | 0.63 ns |
| 16-bit RGB, 9692 px wide, scale 5 | 2.63 ns | 0.63 ns |
| 8-bit RGB, 4032 px wide, scale 2 | 2.62 ns | 0.92 ns |
| 8-bit RGB, 2550 px wide, scale 1 | 2.63 ns | 1.40 ns |
| 8-bit grey, 5100 px wide, scale 3 | 2.62 ns | 0.52 ns |

| whole run, best of 7, in turns in one run | Before | After |
| --- | --- | --- |
| `img20260702_0001-mosaic.tif` (9692 × 11680, 8-bit, deflate) | 1.48 s | 1.40 s |
| `corp29/scan_0027.tif` (10205 × 14031, LZW tiles) | 3.33 s | 3.29 s |
| `polaroid_13.jpg` (4092 × 4972) | 0.98 s | 0.94 s |
| `phone-hand-1p.jpg`, `phone-wood-3p-a.jpg` (3072 × 4096) | 1.80 s, 1.06 s | 1.74 s, 1.04 s |
| `corp11/scan_0010.tif` (1701 × 2339), `corp11/scan_0005.tif` (2551 × 3508) | 0.85 s, 0.59 s | 0.83 s, 0.59 s |
| a 3000 px JPEG of four prints | 0.51 s | 0.50 s |

The detection time is the same in every pair (the proxy is made before it) and so is the peak resident
memory, within 1 MB. `fkcli` is 64 bytes larger.

Instructions, one thread (callgrind), `img20260702_0001-mosaic.tif`: 26.15 G → 24.58 G; the box sums
3.33 G → 1.76 G.

Results: the detection JSON apart from the time and memory fields is byte for byte the earlier one, each
file also run on one thread: 3353 files against f9902c0 (without the option: the 395 files of the format
list, 273 corpus scans, 105 real scans, 1440 tagged copies, 360 of the margin set, 70 copies of a real scan,
150 made-up scans on 25 grounds as PNG and JPEG; with `--perspective`: the 395 and 165 photos) and
714 (the 395, the 70 copies, 100 made-up scans, 72 of the margin set; with
`--perspective` 77 photos and corpus scans) against 538af80, to which the unit was moved. No file differs.

Seeded errors (26, one at a time, in `addRowToBoxSums` and its use): 24 turn a test red, one does not
compile, one (the quotient as a product with the inverse) changes no value of the test images.

### 3.29 The proxy of a scan decoded whole, on several threads (U094), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-27. Before = 6312d1d, after = this unit on it.

`buildProxy` and `loadRegion` split their rows between up to four readers, one a thread
(parallel_read.cpp, perf audit #4). Further readers existed only for a compressed TIFF, each with the file
open again. A JPEG, PNG, WebP, HEIC or camera raw file is decoded whole by `openScan` and then served from
memory, and for it the pass stayed on the calling thread: reading every row out of the decoded picture and
summing it was one thread's work, 5.7 % of the instructions of `polaroid_13.jpg` (4092 × 4972, a real
scan) and all of them one after the other.

`detail::openSiblingReaders` now gives such a source further readers of the same pixels
(`detail::siblingOfDecoded`, image_file.cpp): a reader holds the shared decoded picture, nothing is decoded
and nothing copied, and the pixels are never written through a source. The parts are the ones a compressed
TIFF's readers work on, so the proxy and the region are the earlier ones bit for bit. Passes below 32 MB
keep one reader, as before (`decodeThreadsFor`); the refinement keeps one reader for a source that holds its
whole picture (U086).

| whole run, best of 7, in turns in one run | Before | After |
| --- | --- | --- |
| `fkcli bench proxy --repeat 9` (open, decode, proxy): `polaroid_13.jpg` (4092 × 4972 JPEG) | 0.215 s | 0.192 s |
| the same: a 3734 × 4500 PNG of four prints | 0.234 s | 0.215 s |
| the same: `phone-wood-3p-a.jpg` (3072 × 4096 JPEG) | 0.106 s | 0.096 s |
| `fkcli detect`: `polaroid_13.jpg` | 0.97 s | 0.96 s |
| `fkcli detect`: the 3734 × 4500 PNG | 0.77 s | 0.74 s |
| `fkcli detect`: `phone-wood-3p-a.jpg`, `phone-hand-1p.jpg` | 1.11 s, 1.80 s | 1.10 s, 1.78 s |
| `fkcli detect --perspective`: `phone-wood-3p-a.jpg`, `phone-bed-2p-close.jpg` | 1.45 s, 1.58 s | 1.42 s, 1.55 s |
| `fkcli detect`: `polaroid_24.jpg` (below 32 MB decoded: one reader as before) | 0.24 s | 0.24 s |

The step that opens the file and makes the proxy is 0.01 to 0.02 s shorter, a tenth of it; the decode
itself (one thread, libjpeg-turbo or libpng) is the rest of that step and is not this unit. A whole
detection gains 1 to 3 %. The peak resident memory is the same within 1 MB (a part's band is two source
rows here), and so is the size of `fkcli` (288 bytes more).

Results: the detection JSON apart from the time and memory fields is byte for byte the earlier one, each
file also run on one thread: 1878 files against 6312d1d (without the option: 105 real scans, 165 photos, 70
copies of a real scan, the 395 files of the format list, 600 made-up scans on 25 grounds, 273 corpus scans
and their PNG and JPEG copies; with `--perspective`: the 105 and the 165). 154 of them are decoded whole and
are 32 MB or larger, so their proxy came from several readers. No file differs. Moved to 43d9144, the unit
gives the same for 333 more (104 scans and photos, 109 with `--perspective`, 120 of the format list and
the corpus copies); `ctest` passes 437 of 437 there.

Seeded errors (7, one at a time: no further reader, one too few, one too many, never or always none from
`siblingOfDecoded`, a reader that reads a column off, rows beyond the end let through): each turns a test
red.

### 3.30 The search for one card, and what a pass keeps in memory (U095), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-27. Before = 0fae70b, after = this unit on it.

Of a detection on three threads, 65 to 80 % of the time is one thread's (§3.29, docs/PROGRESS.md). One of
those parts is the search for one card (`sharpCardFallback`, detect.cpp): when a file gives one weak print,
or one print that fills it, two finders look for a single card in a copy of the lightness reduced to 1200
pixels, a sharp print on a blurred ground (#97) and a bright card on a dark one (#115), and a pass is run at
each resolution the found card's shape allows. A reading of a file asks up to four times.

- The blur both the sharp finder and the grid of a print's steps use (`detail::blurApprox`, three box means
  along x and along y) went down every column value by value, 4 × width bytes from one value to the next.
  Along y it now keeps one running sum a column and goes through the rows in the order of memory, with the
  last r + 1 rows as they were before the pass in a ring. The sums are the same doubles added in the same
  order, so the result is the earlier one bit for bit.
- The reduced lightness is made once a call for both finders (each made its own).
- A finder that found no card for a stage A does not look again in the later calls with it: it reads the
  Lab image alone, so it would find none again. In 177 files (every third of the margin set and the samples
  of `tests/data/real`) this is the only repeat inside one stage A: the bright finder in 20 runs, the sharp
  one in 8. A card that was found is looked for again, as before.
- The passes at the found card's guesses run at the same time, taken in their order (`inOrderAtOnce`, as
  the guesses of the measured search, U075).
- Every pass (`detectWithDpi`) kept the label image of its mask's components, four bytes a proxy pixel that
  nothing read, and a second copy of the mask, for as long as it ran. Both are now given back as soon as
  the components are made. With three passes at a time this is the peak of most files.

| alone, best of 5 | Before | After |
| --- | --- | --- |
| the blur of an 850 × 1169 image (the reduced lightness of a 20-megapixel scan), over 1.5 and over 6 px | 12.6 ms, 12.6 ms | 6.5 ms, 6.9 ms |
| the same for 1200 × 900 (a 12-megapixel phone photo) | 13.7 ms, 13.8 ms | 7.2 ms, 7.4 ms |

| `fkcli detect`, whole run, best of 7, in turns in one run | Before | After | Peak resident memory |
| --- | --- | --- | --- |
| `polaroid_13.jpg` (4092 × 4972 JPEG, one print that fills the scan: no card, the bright finder asked twice) | 1.04 s | 1.00 s | 310 → 280 MB |
| `polaroid_24.jpg` (the same kind, 1.3 megapixels) | 0.27 s | 0.25 s | 73 → 69 MB |
| `phone-hand-1p.jpg` (12 MP phone photo: a bright card with two guesses in both readings of the ground) | 1.97 s | 1.92 s | 239 → 221 MB |
| `phone-glass-1p.jpg` (12 MP phone photo, no card) | 0.98 s | 0.90 s | 231 → 219 MB |
| a print on a blurred copy of itself (4600 × 5000 JPEG: a sharp card, two guesses) | 1.33 s | 1.26 s | 347 → 329 MB |
| `raf-7431-2k.jpg` (a re-photographed print: a bright card, two guesses) | 0.70 s | 0.65 s | 147 → 140 MB |
| `synthetic-polaroid-600-black-dark-e5.jpg` (a print in a dark margin) | 0.84 s | 0.74 s | 73 → 70 MB |
| `instax_wide_colour_dark_e2.jpg` of the margin set | 0.26 s | 0.25 s | 86 → 80 MB |
| `corp11/scan_0010.tif` (nothing sure at the tag: sixteen guesses a search, three at a time) | 0.92 s | 0.87 s | 260 → 242 MB |
| `phone-wood-3p-b.jpg` (12 MP phone photo of three prints) | 1.23 s | 1.22 s | 232 → 217 MB |
| `corp11/scan_0003.tif` (six prints, searched a second time on smoothed pixels) | 0.76 s | 0.79 s | 212 → 207 MB |
| `corp11/scan_0012.tif`, `corp11/scan_0001.tif` (sure at the tag, one pass; best of 9) | 0.28 s, 0.29 s | 0.28 s, 0.29 s | 154 → 150 MB, 162 → 157 MB |
| the 9692 × 11680 scan of §3.28 | 1.19 s | 1.16 s | 361 → 359 MB |

A file where one card is looked for is 4 to 12 % shorter when a card is found or the file is small, and 0
to 5 % otherwise. The peak resident memory is lower for every file measured, by 2 to 30 MB: with the passes
at a card's guesses at the same time but the labels kept, `phone-hand-1p.jpg` was at 247 MB in three runs
of eight (239 before), which is why the labels were looked at; it is at 221 to 222 MB now in eight runs of
eight. `corp11/scan_0003.tif` runs none of the changed paths and executes the same instructions (10.256 G
before and after on one thread, callgrind); its 0.03 s were there again in a second run of nine (0.78 s,
0.81 s) and not in four single runs (0.83 s each), so they are within what the placement of the code
moves. `fkcli` is 2456 bytes larger.

Results: the detection JSON apart from the time and memory fields is byte for byte the earlier one, each
file also run on one thread: 3880 files against 43d9144 (without the option: 720 files of one print in a
margin with a 72 dpi and with the true tag and 1080 more without a tag, at half size and tagged 300 dpi, 105
real scans, the 59 samples of the repository, the 395 files of the format list, 148 files without prints,
91 photos, 234 copies of real scans and pale frames, 273 corpus scans, 300 made-up JPEG scans on 25
grounds; with `--perspective`: the 105 real scans, 166 photos, 204 cut pictures). No file differs.
The unit was made on 43d9144 and moved to 0fae70b unchanged: 282 more files there (105 real scans without
and with `--perspective`, the phone and table photos with it, half of the margin set, the repository's
samples) give the same; `ctest` passes 439 of 439 on both.

Seeded errors (29, one at a time): 26 turn a test red (all 14 in the blur: a pass or a value of the window
too few, a value or a row ahead or behind taken one off, sums in float, the ring a row short or read after
it is written, the two values added one after the other; in the search: the reduction factor read before
it is set, a finder skipped because the other found none, the sharp finder run in a call for the bright
card alone, what was found kept for all files, the switch for tests without effect in either direction,
every pass at the first guess, only the first guess tried, the passes refining, the card's mask not handed
on; in the pass: the mask given away or cleared before its components are made). 3 change no result in any
sample: a found card counted as none for the later calls with its stage A, for either finder (no file of
the samples asks again after a card was found), and the passes taken last first (no two guesses of a
sample tie).

### 3.31 The parts of stage A that one thread does (U096), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-27. Before = 7c0181b, after = this unit on it.

Stage A reads the ground of a proxy and says which pixels stand out from it; a search runs it once, a file
searched a second time on smoothed pixels twice. Its Lab image and the distances from the ground are made
on the detection threads (U083). The rest was one thread's work, the second of the serial parts the Develop
thread named (§3.30):

- The two masks, strong and weak, were made as a byte a pixel each and then packed into bits (U091), with
  every distance turned into a double for the comparison. `cv::bitsAbove` makes both as bits in one pass
  over the distances: a float is compared with the largest float that is not above the limit, which says
  the same for every float, 64 pixels go into bytes and are packed a word at a time.
- Otsu's threshold copied the distances at every other pixel into a list, two bytes a proxy pixel, and then
  counted the list. `detail::otsuOfEveryOtherPixel` counts them as it reads them; the bin of a value and
  the threshold of the counts are the earlier code's (`cv::otsuBin`, `cv::otsuThresholdOfCounts`).
- The background model put every sample into three lists, one a channel, 72 bytes a sample, and fitted a
  surface to each list; the three fits made the same 36 sums over the positions. `cv::Poly2Fit3` takes a
  sample as it goes by, makes the sums once (the half above the diagonal; the other half holds the same
  numbers), and solves for the three channels in one elimination. Every sum gets the same doubles in the
  same order and every step of the elimination is the one `cv::fitPoly2` does for that channel, so the
  surfaces are the earlier ones bit for bit.

| callgrind, `corp11/scan_0003.tif` (1700 × 2339 proxy, two stage A), one thread, instructions | Before | After |
| --- | --- | --- |
| the two masks | 169 M | 58 M |
| Otsu's threshold with its list | 191 M | 72 M |
| the background model | 273 M | 231 M |
| the whole run | 10.255 G | 9.967 G |

| `fkcli detect`, whole run, best of 7, in turns in one run | Before | After | Peak resident memory |
| --- | --- | --- | --- |
| `polaroid_13.jpg` (4092 × 4972 JPEG, one print that fills the scan) | 0.97 s | 0.92 s | 280 → 281 MB |
| `polaroid_24.jpg` (the same kind, 1.3 megapixels) | 0.25 s | 0.23 s | 69 → 67 MB |
| a real scan of 5100 × 7000 without a print in it (`32840024.jpg`) | 1.56 s | 1.42 s | 326 → 323 MB |
| `corp11/scan_0010.tif` (nothing sure at the tag: sixteen guesses a search) | 0.84 s | 0.76 s | 242 → 233 MB |
| `corp11/scan_0003.tif` (six prints, searched a second time on smoothed pixels) | 0.74 s | 0.74 s | 207 → 208 MB |
| `corp11/scan_0012.tif` (sure at the tag, one pass) | 0.26 s | 0.23 s | 150 → 148 MB |
| `phone-hand-1p.jpg` (12 MP phone photo) | 1.78 s | 1.67 s | 221 → 226 MB |
| `phone-glass-1p.jpg` (12 MP phone photo, no card) | 0.85 s | 0.81 s | 219 → 212 MB |
| a print on a blurred copy of itself (4600 × 5000 JPEG) | 1.18 s | 1.14 s | 330 → 330 MB |
| `raf-7431-2k.jpg` (a re-photographed print) | 0.62 s | 0.62 s | 140 → 140 MB |
| the 9692 × 11680 scan of §3.28 | 1.17 s | 1.15 s | 359 → 359 MB |

The 105 real scans, each run three times in turns: the sum of the best detection times goes 53.3 → 50.8 s.
A whole run is 0 to 10 % shorter, more than the instructions say: the masks of bytes and the list were
written once and read once, 4 bytes a proxy pixel that went through the cache for nothing. `fkcli` is
4464 bytes larger.

Memory. The unit asks for less: no masks of bytes (two bytes a proxy pixel), no list for Otsu (two more),
no lists of samples (up to 19 MB in three pieces for a 2000 × 1300 proxy). The memory the program accounts
for at its peak is the same number as before in every run looked at (69.4 MB for `32840025-2000.jpg`). The
peak resident memory of the 105 real scans (largest of three runs) is lower by more than 1 MB for 14 files
(by up to 16 MB), higher for 3 (`32820036.jpg` 137 → 140 MB, `32810014-2000.jpg` 167 → 174 MB,
`32840025-2000.jpg` 163 → 169 MB), and 37 MB lower in sum. The three and `phone-hand-1p.jpg` were looked
at, because the Develop thread's condition is no more memory at the peak. On one thread the difference is
there in every run (`32810014-2000.jpg` 133.0 → 141.6 MB), and the system calls show where it comes from
(`strace -k` of both binaries). The first search maps its large buffers one by one and gives them back.
Once it has freed its 30 MB Lab image, glibc's malloc takes every buffer below that size from the heap,
so the second search (the smoothed proxy of 30 MB, its Lab image, the distances, the label image of the
first pass) grows the heap, and the heap is given back at the end only. Before the unit the lists of the
first background model had grown the heap by 12.6 MB early, and that room stood free at its end: the
smoothed proxy went partly into it and added 17.6 MB. Without the lists it adds 28.6 MB. The second stage
A then adds 3 MB less than before (20.3 for 23.3 MB), and the heap ends at 96.9 MB where it ended at
89.3 MB. So the buffers of the second search are the same; the earlier code had made room for one of them
by accident. With malloc told to keep one limit for mappings (`MALLOC_MMAP_THRESHOLD_`, tried from 128 kB
to 16 MB) both binaries peak at the same 155 to 157 MB for `32840025-2000.jpg`, lower than either does by
default, but every run is 7 to 12 % longer, so that is not done. A build of the unit with the lists kept
gave the same higher peaks on three threads for the three files (140, 175, 169 MB), so the fit from sums
stays in. What is left is where glibc puts the buffers of the second search, lower for more files than
higher; the allocators of Windows and macOS were not measured.

Results: the detection JSON apart from the time and memory fields is byte for byte the earlier one, each
file also run on one thread: 1064 files against 7c0181b (with `--perspective` 166 photos; without it 91
photos, 234 copies of real scans and pale frames, 273 corpus scans, 300 made-up JPEG scans on 25 grounds)
and, with the unit moved unchanged to 6e018e5, 526 files there (the 105 real scans without and with
`--perspective`, and 316 more without it: the repository's samples, the scans of corp11, a third of the
margin set, a fifth of the made-up PNG scans, half of the pale frames as JPEG). No file differs. `ctest`
passes 444 of 444 on 7c0181b and 445 of 445 on 6e018e5.

Seeded errors (50, one at a time): 48 turn a test red. In the masks (15): a value at the limit counted as
above it, in either mask, in whole words or at a row's end; the limits of the two masks swapped; the float
limit taken as the nearest float, or always a step lower; a limit that is no number, past the largest
float or below the lowest one turned into another; the bytes of a word packed last first, or seven of the
eight; the weak row given the strong word; the masks' earlier content left in at a row's end. In Otsu's
threshold (12): the even columns of every row, every pixel, the other colour of the chessboard; 256 bins;
values to 255; the bin a value too wide, computed in float, the last bin never used; the sum below a bin
too high; the lower end of the bin; the last of equal splits; the total without the first bin. In the fit
(11) and the background model (5): the sums of the diagonal left out or the ones below it left at 0; two
channels swapped; x and y swapped; the points not counted; another ridge or none; a pivot row or the
elimination leaving out a right-hand side; no pivoting; every channel given the first right-hand side; a
fit from 5 or only from 5000 samples on; a and b swapped; a value changed on its way into the sums; a
sample past the gate fitted. In stage A (5): the two masks swapped, either limit for both, Otsu's threshold
replaced by 0 or by its upper limit of 20. The last one passed the whole suite before this unit: in most
scans a bright frame puts Otsu's threshold above 20, so no test showed that it was used at all.
`Detection.PaleCardsAreFoundAtTheScansOwnThreshold` does now (two prints that differ from the ground by
less than 20: found whole at the scan's own threshold, one item 5 mm off at 20). 2 change no result: the
last whole word of a row left to the loop for the row's end, which gives the same bits, and a term of the
fit that nothing fixes not set to 0, which no input reaches behind the ridge (in `cv::fitPoly2` neither).

### 3.32 The refinement of the outlines and the check of a resolution tag (U097), cloud Linux VM
Machine as in §3.7, Release, idle, measured on 2026-12-27. Before = 4c58fad, after = this unit on it.

Once the prints of a scan are found on the proxy, `refineItems` reads profiles across every side of every
card and of every picture area from the source at full resolution and puts the outlines on the edges. A
detection calls it once at the end, and `tagFitsTheEdges`, the check of a scan's resolution tag before a
trusted tag is changed, calls it once more for the cards alone. The profiles were read on the detection
threads (U091); the rest was one thread's work, the third of the serial parts the Develop thread named
(§3.30):

- Reading. A span of a profile was looked at pixel by pixel in every band of 64 rows that it crosses, with
  the position of each pixel computed anew each time to see whether it lies in the band. The rows of a
  span rise or fall along it, so the part of a span inside a band is found by a binary search of its two
  ends (`firstPast`) and only those pixels are computed. The position itself is the earlier expression
  (`pixelAt`), so the same pixels are read.
- The outer edge. Every outer profile was analysed twice: once to learn the print's contrast (the median
  over its profiles), and once more with that contrast. The analysis reads the contrast only when the
  scan's border cuts the profile off, so for every other profile the second analysis said what the first
  had said. A profile is now analysed once and its answer kept; only one that the border cuts off is
  analysed again, when the print has a contrast to give it.
- The lines of an item. Each side of each item went through the lines of all items to find its own. The
  lines of an item lie one after the other, so the place of each side's lines is noted as they are made.
- The items are analysed at the same time on the detection threads. An item's result depends on its own
  lines only, and the order of the items in the result is the earlier one.
- The tag check looked at the cards' sizes only but had the picture areas refined too. It now asks for
  the outlines alone (`picture = false`): no lines are made, read or analysed for the picture areas.
- Small: the medians of an analysis are computed once where they were computed twice, and the lists for
  them are asked for at their final size.

| callgrind, `corp11/scan_0003.tif` (six prints; the tag check runs), one thread, instructions | Before | After |
| --- | --- | --- |
| `refineItems`, both calls | 924 M | 383 M |
| of that for the tag check | 316 M | 105 M |
| the analysis of the outer edges | 417 M | 125 M |
| reading the spans | 204 M | 107 M |
| the whole run | 9.967 G | 9.426 G |

| `fkcli detect`, whole run, best of 7, in turns in one run | Before | After | Peak resident memory |
| --- | --- | --- | --- |
| `corp11/scan_0003.tif` (six prints, the tag check runs) | 0.77 s | 0.71 s | 208 → 208 MB |
| `corp11/scan_0031.tif` (six prints) | 0.35 s | 0.31 s | 116 → 116 MB |
| `corp11/scan_0012.tif` (three prints, sure at the tag, one pass) | 0.25 s | 0.24 s | 148 → 148 MB |
| `corp11/scan_0010.tif` (nothing sure at the tag: sixteen guesses a search) | 0.86 s | 0.84 s | 240 → 240 MB |
| `polaroid_13.jpg` (4092 × 4972 JPEG, one print that fills the scan) | 1.01 s | 1.00 s | 281 → 281 MB |
| `polaroid_24.jpg` (the same kind, 1.3 megapixels) | 0.23 s | 0.23 s | 67 → 66 MB |
| a real scan of 5100 × 7000 without a print in it (`32840024.jpg`) | 1.50 s | 1.49 s | 323 → 323 MB |
| `phone-hand-1p.jpg` (12 MP phone photo) | 1.71 s | 1.74 s | 226 → 226 MB |
| `phone-glass-1p.jpg` (12 MP phone photo, no card) | 0.86 s | 0.84 s | 212 → 212 MB |
| `patterned-491-2k.jpg` (a print on a blurred copy of itself) | 0.72 s | 0.71 s | 182 → 182 MB |
| `raf-7431-2k.jpg` (a re-photographed print) | 0.66 s | 0.66 s | 140 → 140 MB |
| the 9692 × 11680 scan of §3.28 (four prints at 1200 dpi) | 1.31 s | 1.24 s | 359 → 359 MB |

| The refinement at the end of a detection alone (`secondsRefine`), best of 7 | Before | After | After, one thread |
| --- | --- | --- | --- |
| `corp11/scan_0003.tif` | 30.3 ms | 10.6 ms | 16.5 ms |
| `corp11/scan_0031.tif` | 50.3 ms | 20.8 ms | 30.9 ms |
| `polaroid_13.jpg` | 12.3 ms | 10.7 ms | |
| the 9692 × 11680 scan (most of it is reading the profiles from the strips of the file) | 374 ms | 333 ms | |

The 40 scans of corp11, each run three times in turns: the sum of the best whole runs goes 23.15 → 22.53 s,
for the 26 scans with three prints or more 15.82 → 15.36 s. The 105 real scans (92 with one print, 13 with
none): 55.76 → 55.08 s. What the unit can give is bounded by what the refinement was: a tenth of a
detection for a scan of several prints where the tag check runs, one or two hundredths for one print. `fkcli` is
2168 bytes larger.

Memory. The unit keeps one small record a profile of an item while that item is analysed and asks for
nothing else; the tag check no longer reads the pixels of the picture areas' profiles. The memory the
program accounts for at its peak is the same number as before in every run looked at. In the timing runs
the peak resident memory of the unit's binary was 0.3 to 0.8 MB higher for every file, also on one thread
and for a scan with one print, where the unit runs nothing at the same time. Both binaries make the same
calls to the system for memory (`strace`, same number and sizes of `brk` and `mmap`), and with both
binaries copied afresh in the same way the difference is gone (`polaroid_24.jpg` on one thread, five runs
each, twice: 52.3 to 52.7 MB for both). So it came from how each program file lay in the system's cache,
not from the code. In these runs (both binaries copied
afresh) the largest peak of seven runs is the same number for 11 of the 12 files above and 1 MB lower for
one; over the 105 real scans it is the same for 81, 1 MB lower for 14, 1 MB higher for 8 and 7 to 8 MB
lower for 2; over the 40 scans of corp11 the same for 36, 1 MB lower for 3 and 8 MB higher for one
(`scan_0010.tif`, 232 against 240 MB as the largest of three runs; 240 for both as the largest of seven
in the table above: the sixteen guesses of its search run at the same time and the heap they leave differs
from run to run).

Results: the detection JSON apart from the time and memory fields is byte for byte the earlier one, each
file also run on one thread: 1722 files against 4c58fad (without `--perspective`: 273 corpus scans,
600 made-up scans on 25 grounds as PNG and JPEG, 270 repository samples, copies of real scans and pale
frames, the 105 real scans; with it: the 105 real scans, 165 photos, 204 cut pictures) and, with the unit
moved unchanged to deebf0f, 1213 files there without `--perspective` (the 40 scans of corp11, the 58
samples of the repository, the 720 files of the margin set with their true tag and with one of 72 dpi,
the 395 files of the format list). No file differs. `ctest` passes 447 of 447 on 4c58fad and 448 of 448
on deebf0f.
The five tests of the refinement were also run under ThreadSanitizer: no report. The sanitizer step of CI
picks its tests by name and does not pick the new one; that is for the Develop thread, whose file it is.

Seeded errors (50, one at a time): 45 turn a test red. In the reading (13): a span's part of a band that
starts or ends a position off, rising or falling; every span taken as rising, or as falling; only a span
that starts above the band, or ends below it, given its part; the numbers written from the span's start;
the search stopped a step early; a row cut off toward 0, a position below the scan, the rows counted from
the next position. In the outer edge (13): no line analysed again; the lines inside the scan analysed
again and the cut ones not; the second analysis without the contrast, the first one with one; a side given
the answers of another side's lines; each kept part of an answer lost (position, noise, paper colour,
contrast, that the paper reaches the border, that the line is cut off); the answers kept from the second
line on. In the lines of an item (9): a side that starts one or twelve lines late, the outer lines ending
one early, the end of the picture's lines not set, a side that takes every line after its first or the
lines from the first side on, a picture's side that takes the outer lines. In the outlines alone (2 of
3): the picture analysed all the same, the outline not put in the item. In the items (2 of 3) and the
counters (3): every turn analyses the first item, the last item left out, a counter not counted, the
switch of the test not read. In the analysis (3): a noise from the wrong median.

The first run of the seeds showed that the test as first written could not see errors that its two ways
shared: it compared the unit switched on with the unit switched off, and 15 of 42 seeds passed. The
earlier way is now a path of its own (the lines found by the earlier filter over all lines, every outer
line analysed twice), and the test has scenes that it lacked: prints cut by the border on three sides and
at an angle, a print that fills the scan, and a print with 1.2 mm of ground around it, where every profile
is cut off and none is analysed again; a label on an edge shows in two of them that lines are judged
against the side's paper. The last scene was added for two seeds that the others let pass (the first
analysis with a contrast; a cut line no longer marked as cut where nothing is analysed again).

5 seeds stay green. 3 change no result and cannot: the items analysed on one thread, and the picture's
lines made and read for the outlines alone, in `refineItems` or by the tag check asking for them; the
last two undo a gain, which the instruction counts above show and no test does. 2 are a gap older than
this unit: in the tag check's call, sides that cannot be measured kept where they are, and outlines put
on the edge points instead of around them, pass the suite. The tag check has no test that shows which
outlines it must get; noted for the Develop thread.

### 3.33 A file that is one print and larger than its card (U098), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-27. Before = d020b52, after = this unit on it. A unit for
right results, not for speed; the measurements say what it costs.

A file that is one print, at a resolution tag used as it is, was "confirmed by its tag" (0.90, accepted
automatically) whenever it lay within 8 mm below and 12 mm above a card. The 1440 tagged crops (five types,
four crops of each fixture, twelve tags from 10 % too low to 15 % too high) hold 20 wrong film types at 0.90.
Sorted by cause:

| Cause | Files | What the file is at its tag |
|---|---|---|
| A crop inside a Polaroid 600 or Round, tag 15 % too high | 9 | 74.3 × 90.3 mm: an Instax Square's shape, 2.3 and 4.7 mm larger than one, no margin seen |
| A dark margin of 5 % read as a black frame, the file smaller than a Polaroid 600 | 5 | 85.1 × 101.2 mm (tag 7 % too low) or 84.1 × 102.3 mm (15 % too high): 2.9 to 5.8 mm smaller |
| The same, at a tag that makes the file a Polaroid 600's size | 6 | within 3.6 mm of 88 × 107 mm, with a picture where a Polaroid 600 has it |

The rule: such a file gives 0.70 at most, with `film_type_uncertain`, when its outline is larger than its
type's card by more than the size tolerance (2.5 mm + 1 % of the longer side: 3.4 to 3.6 mm) on either
side. Two wider rules were measured and dropped:

| Rule | Wrong types at 0.90 marked, of 20 | Right types at 0.90 marked, of 1077 |
|---|---|---|
| File larger or smaller than the card by more than the tolerance | 14 | 195 |
| **File larger than the card by more than the tolerance (this unit)** | **9** | **57** |
| Larger or smaller, and the picture's share of the outline more than 5 % off the type's | 4 | 6 |

The picture does not tell the two groups apart: its share of the outline is 0.8 to 7.6 % off the type's in
the 14 wrong files and 0 to 9 % in the 195 right ones. The direction does: a file smaller than its card is
a print cropped inside its frame, as the real scans are, and its outline is all there is of the print; a
file larger than its card has an outline outside the card.

The 57 right results that lose their 0.90: 25 crops at a tag 7 % too low and 25 at a tag 5 % too low (the
file reads 2.3 to 5.7 mm larger than its card), 5 at the true tag with a margin of 2 % that is not seen
(black frames on dark ground, the outline 1.1 to 2.2 mm outside the card on every side), 2 Polaroid Round
with a margin of 5 % at tags 4 and 5 % too high. No crop at its true tag without an added margin changes.

| Set | Files | Results that differ |
|---|---|---|
| Tagged crops | 1440 | 66 (the 9 and the 57 above) |
| Real scans (11 of them one print confirmed by a 1200 dpi tag, 1.3 to 2.3 mm smaller than the card) | 105 | 0 |
| Fixture crops without a usable tag | 395 | 0 |
| Margin sets, 72 dpi tag and true tag | 720 | 0 |

Time and memory do not change: the rule compares four numbers of a finished result and starts no search
(four tagged crops, best of 7, d020b52 → unit: 0.12 → 0.12 s, 0.15 → 0.15 s, 0.14 → 0.14 s,
0.13 → 0.13 s; peaks within 1 MB).

Checked by `Detection.AFileLargerThanItsCardIsNotConfirmedByItsTag`, which failed on d020b52 (0.9 for both
wrongly tagged crops). 18 seeded errors: 17 turn it red; one, the rule not called at all, does not compile
(an unused function) and is the state the test was first written against.

### 3.34 A resolution that leaves a card-shaped rectangle unexplained (U099, #178), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-27. Before = d915dfb, after = this unit on it. A unit for
right results; the measurements say what it changes and what it costs.

Without a usable tag the resolution is measured by guesses of the scan's size, the nearest to 297 mm
first, each a quick pass; the first guess whose prints are all sure ends the search. In a quick pass a
component that is no card at the guess is skipped. Found with the scans of §3.33's retest in which a print
is cut off by the scan's border: a scan 245 mm long gets the guess "306 mm long" (240 dpi) before the
right one (300 dpi). At 240 dpi an Instax Square is 90 × 107 mm with a picture of 77.5 mm, a Polaroid 600
to 2 mm; the Instax Wide beside it is 135 × 107.5 mm, no card, and was skipped. The cut print took no
part in it.

The rule: a guess with every print sure that leaves a clean rectangle inside the scan (0.95 of it filled,
not on the border) with a card's shape (sides within 3 % of a film type's) as no card holds the search
open. From then on only one kind of guess counts: one with every print sure that leaves no such
rectangle. It ends the search and is taken when its score is higher. Without one the result is the one
the held guess gave before.

A first version let the highest score of all the guesses win once the search was held. It gave the same
numbers on the scans below and changed two of 204 crops of made-up table photos with perspective
correction on: one print fell from 0.75 to 0.55 at another resolution, and one photo got two Instax Minis
at 0.24 that are not there. The rule above leaves both as they were.

| A fixture scan on dark ground at 300 dpi, cropped from below, no tag (whole: two Instax Squares, an Instax Wide) | Before | After |
|---|---|---|
| 2890 rows (245 mm) | 240 dpi: Polaroid 600 1.00, no type 0.40, Polaroid 600 0.70 | 301 dpi: Instax Square 1.00, Instax Wide 1.00, Instax Square 1.00 |
| 2700 rows (229 mm) | 249 dpi: Polaroid 600 1.00, no type, two Instax Minis 0.30 | 301 dpi, the three right at 1.00 |
| 2950 rows (250 mm) | 301 dpi: the Instax Wide without a type at 0.40 | 302 dpi, the three right at 1.00 |

The cut set (162 scans made from three fixtures: every side cut a little or through a card, white and
dark ground, true tag, 96 dpi tag, no tag; 600 whole prints), perspective correction off:

| | Before | After |
|---|---|---|
| Whole prints right | 458 | 470 |
| Whole prints wrong at 0.80 or more | 2 | 0 |
| Whole prints wrong below 0.80 | 52 | 42 |
| Whole prints lost | 88 | 88 |
| Prints with the frame cut, picture right (of 84) | 64 | 64 |
| Prints with the picture cut, not given (of 126) | 86 | 86 |
| Files whose result differs | | 4 |

Where the search is held (a count from a build that prints it; the regular sets are those of §3.33):

| Set | Files | Held | Results that differ |
|---|---|---|---|
| Cut set, option off | 162 | 20 | 4, all above |
| Cut set, option on | 162 | 20 | 4: the same scans, their three prints 0.80 → 1.00 |
| Real scans, option off and on | 105 | 0 | 0 |
| Fixture crops without a usable tag | 395 | 0 | 0 |
| Generated corpus | 273 | 2 | 0 |
| Grounds (PNG), pale frames, margins, files without prints | 300 + 84 + 70 + 148 | 0 | 0 |
| Made-up table photos, option on | 141 | 9 | 0 |
| Crops of table photos, option on | 204 | 7 | 0 |

Time, best of 5 on an idle machine, whole run of `fkcli detect` (before → after):

| File | Held | Time |
|---|---|---|
| The fixture scan cropped to 2890 rows | yes, and another guess is taken | 3.17 → 1.00 s (peak 426 → 341 MB) |
| The same cropped to 2700 rows | yes, and another guess is taken | 2.88 → 0.76 s |
| Three scans of the cut set whose result stays | yes | 0.36 → 0.39 s, 0.35 → 0.37 s, 0.34 → 0.35 s |
| Two scans of the generated corpus | yes | 0.74 → 0.76 s, 0.40 → 0.42 s |
| A margin scan, a corpus TIFF, a real scan | no | 1.87 → 1.88 s, 1.94 → 1.99 s, 0.97 → 1.01 s |
| Five table photos, option on | yes | 0.62 → 0.94 s, 0.80 → 1.07 s, 0.94 → 1.09 s, 0.94 → 1.16 s, 2.12 → 2.30 s |
| A table photo, option on | yes | 2.16 → 2.05 s |

The two cropped scans are also faster; where the time went at the wrong resolution was not looked into.
A held search runs every remaining guess, each a quick pass: 0.01 to 0.03 s more for a scan,
0.15 to 0.3 s more for a table photo with the option on (16 of 345 such photos are held). Not done here:
running only the guesses at which the held rectangles would be cards, which would take most of that back.

Checked by `Detection.ACardShapedRectangleThatFitsNoCardKeepsTheResolutionOpen`, which failed on d915dfb
(the Instax Wide without a type at 0.40). 21 seeded
errors: 19 turn it red (nothing counted or the count not used, the border, the filling and the shape each not
asked for or asked for the wrong way round, the shape's tolerance 0.5 or 0, the card turned, the search held
at every sure guess or only without a rectangle, a held search taking any better guess, ending at a sure
guess that leaves a rectangle, at an unsure one that leaves none, at none, at the next, or without taking
the guess that ends it, the guesses not counted); two change no result (a search held also after a
card-size ending, which is only slower; every guess counted twice).

### 3.35 Film types decided together, the reserve for a split print, what the readings of a scan share (U100, #180), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-28. Before = aad3c29, after = this unit on it. Two parts
for right results and one for time; the order they were done in.

**1. Polaroid 600 read as Instax Square in cut scans without a resolution (#180).** The repository's copy
of a real scan of four Polaroid 600 (`mosaic-0001-3300-q90-tag1200`, 348 dpi by its outlines) cut every
5 mm from each side, each cut at full size and at 1000 px, no tag: 192 files, 278 prints whole in them.
Two ways led to Instax Square: the guess of the scan's size that fits an Instax Square came first and
made every print sure, or the search ended right and the check at the outlines' scale took the reading
as Instax Square for its higher score (a fourth picture found, two outlines 5 mm off). In all of them
each print's picture lay nearer to the Polaroid's layout (0.7 to 2.6 against 2.9 to 4.5), none by enough
to count by itself. Over 566 calls of `typeAllByLayout` (these cuts and 192 fixture scans of four prints
of one type), summing the prints with a picture found gives the wrong type in no call with two prints
or more; the true type's margin is 1.04 a print or more in all calls but one, of a single print. The rule: more than half of the prints, at least two, on
average 1 mm nearer to another type of their shape, and all get it; the same sum in favour of their own
type rules a reading as the other type out at the outlines' scale, unless its own prints turn that
reading back into their type.

| 192 cuts, 278 whole prints | Before, option off | After | Before, option on | After |
|---|---|---|---|---|
| Right type and box within 1.5 mm | 233 | 237 | 268 | 270 |
| Wrong type at 0.80 or more | 6 | 0 | 0 | 0 |
| Wrong or no type below 0.80 | 4 | 3 | 0 | 0 |
| Right type, box more than 1.5 mm off | 23 | 26 | 9 | 7 |
| Lost | 12 | 12 | 1 | 1 |
| Cut prints given another type at 0.80 or more | 5 | 0 | 1 | 0 |
| Files with the resolution more than 8 % off | 18 | 14 | 18 | 14 |

Four files change with the option off; no print is worse. (c876e21 had 214 right, 8 wrong at 0.80 or
more and 33 files with the resolution off.) A first version skipped every reading that was ruled out:
in nine of 70 copies of the uncut scan (JPEG quality 30 and 50, PNG at 1200 px) the fourth picture, found
only at the Instax Square's scale, was then placed instead of found (one print 1.00 → 0.70, a picture box
39 and 48 px off in two files). With the reading turned back by its own prints those nine are as before.
192 fixture scans of four prints of one type (Instax Square or Polaroid 600, three grounds, cut and
uncut) give the same results as before.

**2. The narrow ground for a print split by guess.** aad3c29 reads the reserve of #180 only for four
marks; five prints that 3f2c5da had got right were wrong again (an Instax Wide with a pale picture on a
patterned ground, read as two Instax Mini at 0.2 to 0.3). Two more marks were tried on the 600 scans on
patterned grounds (300 scenes as PNG and JPEG, about 1200 prints each):

| Marks that ask for the reserve | Right, PNG | Right, JPEG | Worse |
|---|---|---|---|
| As in aad3c29 | 1064 | 969 | |
| + a print split by guess (`touching_split`) | 1065 | 973 | 0 |
| + an item without a type on the scan's border | 1064 | 969 | 1 (an Instax Wide split in two), 1 better |
| + both | 1064 | 973 | 1 |

Only the first is in. Seven of the 600 files change: the five prints, one print 0.70 → 1.00 and one
1.00 → 0.80 in a sixth scan, sub-pixel boxes in a seventh.

**3. What the readings of a scan share.** A scan that leaves things out or has an unsure print is read
again: the narrow ground at three weak limits, the low strong limit of #181, the smoothed proxy, the
search at any angle, the checks at the outlines' scale. Each reading made the Lab image of the proxy and
both models of the ground again, and each scale tried by the check its own stage A. They are made once a
proxy (`ProxyGround`), and the check uses one stage A. Not shared: the distances from the ground (0.4 of
36 G below; keeping two of them would raise the peak by 9 MB for a 2.2 MP proxy). The file's Lab image is
given back before the smoothed proxy is read, as before.

| Instructions (callgrind, G) | Before | After | Lab images | Ground models |
|---|---|---|---|---|
| A noisy four-print scan on white, no tag (seven readings) | 42.21 | 36.44 | 7.02 → 2.16 | 1.04 → 0.26 |
| `mosaic-0001-right-1000-q88` (a cut real scan) | 12.29 | 10.63 | 1.68 → 0.49 | 0.66 → 0.22 |
| `phone-wood-3p-b-2k`, perspective correction on | 19.78 | 17.98 | 3.24 → 1.62 | 0.29 → 0.15 |

The passes themselves are untouched: 31.1 of the 36.4 G of the noisy scan (seven readings of 17 guesses
each; the guesses of two readings have the same radii but other masks, so nothing of them can be shared
exactly).

Time on the idle machine, `secondsDetect`, before → after:

| Set or file | Time | Peak memory |
|---|---|---|
| 105 real scans, one run each, three pairs of runs | 47.7 → 46.9 s, 54.7 → 52.0 s, 52.9 → 51.3 s; no file slower by 0.2 s; results the same | |
| Ten noisy fixture scans | 8.4 → 7.4 s, 8.1 → 7.4 s | |
| 300 JPEG scans on patterned grounds | 81.2 → 71.3 s (6 files slower by 0.1 s or more, 42 faster) | |
| 96 cuts of the real scan at 1000 px | 59.3 → 54.0 s | |
| The noisy four-print scan (best of 5) | 2.90 → 2.66 s | 154 → 155 MB (accounted 78.9 → 78.9) |
| `mosaic-0001-right-1000-q88` | 0.97 → 0.88 s | 35 → 35 MB |
| `mosaic-0001-bottom5-1000-q90` (now Polaroid 600) | 0.51 → 0.40 s | 47 → 47 MB |
| `mosaic-0001-3200-q50` | 0.69 → 0.59 s | 123 → 122 MB |
| `synthetic-striped-ground-wide-150dpi` (now read with the reserve) | 0.21 → 0.39 s | 85 → 87 MB |
| `polaroid_13-2k` (one print, one reading) | 0.42 → 0.43 s | 156 → 156 MB |
| A corpus TIFF, four prints, one reading | 0.53 → 0.52 s | 208 → 208 MB |
| `phone-wood-3p-b-2k`, option on | 1.25 → 1.20 s | 177 → 177 MB |
| `photo-3-polaroid-600-1600`, option on | 1.10 → 0.96 s | 113 → 112 MB |

Results against aad3c29, row by row (type, confidence, reasons, boxes, warnings):

| Set | Files | Differ |
|---|---|---|
| Noise set, option off / on | 432 / 216 | 0 / 0 |
| Fixture cut set (§3.34), option off / on | 162 / 162 | 0 / 0 |
| Small copies of #131, two sets | 360 + 360 | 0 |
| Fixture crops without a usable tag, option off / on | 395 / 395 | 0 / 0 |
| Generated corpus, option off / on | 273 / 273 | 0 / 0 |
| Real scans, option off / on | 105 / 105 | 0 / 0 |
| Tagged crops, tag sweep | 1440 + 110 | 0 |
| Pale frames, margins, corpus copies (TIFF, JPEG), files without prints (off / on) | 84 + 70 + 40 + 40 + 148 / 148 | 0 |
| Grounds, PNG / JPEG | 300 / 300 | 3 / 4, part 2 above |
| Table photos, their crops (936 rows), phone photos, photos on a white table, corpus TIFFs, option on | 141 + 204 + 6 + 18 + 120 | 0 |

The Develop thread's own sets (554 and 219 files) were not run here.

Checked by `Detection.PrintsOfOneScanShowTheirFilmTypeTogether`,
`Detection.APrintSplitByGuessAsksForTheNarrowGround` (both fail on aad3c29: Instax Square at a resolution
23 to 24 % too high; five items) and `Detection.TheReadingsOfAScanShareItsLabImageAndGround` (eleven real
samples, everything made again on one thread against shared on three: equal field for field). 29 seeded
errors: 23 turn a test red (the prints never decide together, no reading ruled out, a ruled-out reading
never or always counting or counting for the wrong prints, the margin 3, the fit 2, the sums swapped, more
prints asked for than there are, one print enough, a print retyped with the others left sure, no reserve
for a split print, nothing shared, the Lab image or the wide model made for every stage A, the narrow model
standing in for the wide one, a wrong verdict on the whole ground kept, a stage A for every scale or one
made with default parameters, the ground made anew for every stage A, two counters not counting). Six
change no result: types of any shape compared and prints with a placed picture counted (other conditions
cover both), the file's Lab image not given back before the smoothed proxy (memory only), and three around
a ground handed to stage A for another proxy than its own. Stage A refuses such a ground and starts anew;
with that refusal taken out and the smoothed proxy's ground left for the file's proxy, about 1400 files
(crops, grounds, pale frames, margins, noisy scans, files without prints) still give the same results, so
no test shows that mistake.

Not done: the passes of the extra readings; the 14 cuts whose resolution is still off and the 12 lost
prints of the cuts; the cream or white print with a bright picture beside a dark frame at noise 0.015
(#181's remainder, below the strong limit's floor).

### 3.36 Cut scans: when the narrow ground is asked for, split prints, prints cut by the border (U101, #180), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-28. Before = 8d7516d (U100), after = this unit on it. All
four parts are for right results; time and memory were only checked.

**1. The narrow ground for a scan read as pictures alone or as one print.** The reserve of #180 was read
for four marks of the first reading. Two more cases had none of them. In a scan cut 25 mm from the bottom
(pale frames on a pale ground) the first reading showed the pictures without their frames, as things of no
card's size, at a resolution 27 % off. And several cuts from the left were read as one Instax Mini that
fills the file at 295 or 975 dpi: the mark for its misplaced picture is given only by the checks that
follow the readings. Now a reading in which nothing has a film type asks for the reserve, and the one
print of the file's size is asked itself what that check asks (a missing margin, a picture that is not its
type's size).

**2. The halves of a split print.** When the reserve's reading is compared with the first one, the two
halves of a print split by guess counted 0.3 each, so a reading with the print whole and sure was 0.4
ahead and not taken. They do not count against a reading that shows one print of a film type, not split
itself, where two of them lie (`evidenceAgainst`). A first version took the halves off whatever the other
reading showed: on a table photo cut through a print, perspective correction on, a reading with that
print as one doubtful Instax Mini (0.58, its picture placed) was then taken where nothing had been given
before (1 of 936 rows of that set). With the condition that row is as before.

**3. Prints cut by the border, their picture placed.** From the Mac round on 8d7516d (1854 cuts of the
original scan; files with a sure wrong type on a whole print 32 → 12 by U100). Two of the cases left are
in the repository now. 40 mm cut off the left, 1000 px, the right 103 dpi in the file: the two whole
Polaroid 600 were Instax Squares at 1.00 and 0.80 at 132 dpi, because the print cut to 66 mm is an Instax
Mini at that resolution, a third type, and the question what the prints show together (U100) was asked
only of scans whose prints had one type. Such a print is left out of that question now; the layouts of
the two whole prints are 1.2 and 1.7 from the Polaroid's and 3.9 from the Instax Square's. 40 mm cut off
the bottom at full size (1200 dpi; here at 5600 px): what is left of a Polaroid 600 is 88 x 72 mm, an
Instax Square's size, and it was one at 0.80; a print cut by the border whose picture is placed is at 0.7
at most now, with `film_type_uncertain`. In every other set here no item with those two marks was above
0.7 before, and none changes.

The repository's copy of the scan cut every 5 mm from each side, full size and 1000 px, no tag (192 files,
278 whole prints, as in §3.35):

| 192 cuts, 278 whole prints | Before, option off | After | Before, option on | After |
|---|---|---|---|---|
| Right type and box within 1.5 mm | 237 | 244 | 270 | 270 |
| Wrong type at 0.80 or more | 0 | 0 | 0 | 0 |
| Wrong or no type below 0.80 | 3 | 2 | 0 | 0 |
| Right type, box more than 1.5 mm off | 26 | 27 | 7 | 7 |
| Lost | 12 | 5 | 1 | 1 |
| Files with the resolution more than 8 % off | 14 | 8 | 14 | 8 |

Option off, nine files change: nine prints better (seven lost ones and two without a type are right at
1.00) and two worse. Worse: in the cut 45 mm from the left at 1000 px one of the two whole prints goes from
right at 1.00 to 0.55 with its box 5.3 mm off and `inner_asymmetric` (the reserve's reading is taken now,
and in it the refinement pushes one side of that print to the scan's border: the reach of the refinement
on small files, not in this unit); in the cut 85 mm from the right at full size the print that was right
at 0.44 is lost and the other one, split in two before, is right at 1.00. Option on: no print changes its
class, seven go from 0.80 to 1.00 and one from 1.00 to 0.80.

Other sets against 8d7516d (results without their time fields):

| Set | Files | Differ |
|---|---|---|
| Option off: noise 432, fixture cuts 162, crops 360 + 360 + 395, corpus 273, real 105, tagged 1440 + 110, margin 70, white 84, corpus copies 40 + 40, one type 192 | 4063 | 0 |
| Option off: patterned grounds, PNG and JPEG | 600 | 3 (three prints right instead of split, none worse; right 1065 → 1066 and 973 → 975) |
| Option on: noise 216, fixture cuts 162, table photos 141 and 204 crops of them, phone 17 + 36, scans 120, crops 395, real 105, corpus 273 | 1669 | 0 |

48 cuts made from the full-size mosaic scan (branch `testdata/real-scans-0001`) as the Mac round names
them (left 40 and 65, right 90, top 15, bottom 10 and 40 mm; 1000 and 2000 px; three resampling filters;
true tag and none) show no wrong type at 0.80 or more with this unit; two of them change (a split print
found whole). The Mac's bottom-10-mm cut that is read as one print fails only on the original scan, which is
not public.

Time on the idle machine, `secondsDetect`, one run each, before → after: 105 real scans 45.6 → 45.6 s (two
runs each way: 44.5 to 45.8; results the same); 300 scans on patterned grounds (JPEG) 63.0 → 63.2 s; the
192 cuts 146.1 → 150.9 s. Seven cuts are read once more and cost 0.3 to 1.1 s more: three of the files
that are right now, and four in which every print is cut and nothing has a type (bottom 130 and 135 mm:
same result as before). Largest peak RSS over the cuts 374 → 374 MB.

Seeded errors (`/tmp` scripts of the unit, each rebuilt and run against the seven tests): 35; 28 red, 1 does
not compile, 6 without a change of result: "nothing has a type" asked of any item instead of all (0 of 300
ground scans differ); the missing margin alone (the samples' prints also have the wrong picture size);
every whole-file print asks (time only); the reserve's reading compared by its plain score (it has no
halves in the samples); a single cut print left out of the question (the cap covers it); every print with
a placed picture counted as cut (those not at the border are at 0.7 or below already). 462 tests.

### 3.37 A side beside the scan's border in a small file (U102, #180), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-28. Before = 5372549 (U101), after = this unit on it. For
right results; time and memory were only checked.

**The defect.** The cut 45 mm from the left at 1000 px that §3.36 names as worse, and the cut 40 mm from
the left beside it: a whole Polaroid 600 lies 3 to 6 mm from the scan's right border at 105 dpi, and its
right side was put on that border, 5.3 and 5.5 mm out (0.55, `inner_asymmetric`). A profile of the outline
runs from 4.8 mm outside the pass's outline to 6.7 mm inside it at that resolution. The border cuts some of
them off before they reach the ground; what is left of such a profile ends in the picture, so its "paper"
sample is unquiet, no crossing counts, and the profile says "paper up to the border". #131's rule drops
such positions only while they are a quarter of the side's crossings at most; here they were more, and
the containment step moved the side out to them.

**The rule.** A border position beyond the outlier gate is no containment point either where the pass's
outline lies more than 1.5 mm inside the border and the line fitted through the side's own crossings lies
within 1.5 mm of that outline: the pass saw ground beyond the side there, and the crossings agree with it.
Where the pass's outline is on the border (a print that fills the scan, a print the border cuts), all is
as before.

**Tried first and dropped.** A shorter reach of the profiles in millimetres (3.0, 3.4, 3.5 and 4.0 mm; for
the outline alone or for the picture too; inside only) mends the two files, and at every limit up to
3.5 mm `mosaic-0001-right-1000-q88` loses a print whose side the long inside reach pulls in by 22 px; at
3.0 mm the patterned grounds at 150 dpi shuffle (PNG 17 prints better, 6 worse with three pale prints
lost; JPEG 14 and 4, one box 1.7 mm off at 1.00), and a placed picture stays 3.4 mm off. Calling a cut-off
profile with an unquiet rest "no reading" puts the outline of a print the border really cuts on its
picture's edge. A first version of the rule without the condition on the border moved the sides of a print
that fills its scan 7 to 43 px inwards (`Detection.SnapKeepsThePrintThatFillsTheScan`).

The 192 cuts of §3.35, 278 whole prints:

| 192 cuts, 278 whole prints | Before, option off | After | Before, option on | After |
|---|---|---|---|---|
| Right type and box within 1.5 mm | 244 | 246 | 270 | 271 |
| Wrong type at 0.80 or more | 0 | 0 | 0 | 0 |
| Wrong or no type below 0.80 | 2 | 2 | 0 | 0 |
| Right type, box more than 1.5 mm off | 27 | 25 | 7 | 6 |
| Lost | 5 | 5 | 1 | 1 |
| Files with the resolution more than 8 % off | 8 | 8 | 8 | 8 |

Two files change, the two named: the outline of the print is 0.8 and 0.9 mm off instead of 5.5 and 5.3
(against the uncut copy of the same size), at 0.80 and 1.00 instead of 0.55 twice; with the option on one
goes from off to right and the other from 0.80 to 1.00. No outline or picture of the other 190 files
moves by more than 1 mm.

Other sets against 5372549 (results without their time fields):

| Set | Files | Differ |
|---|---|---|
| Option off: noise 432, fixture cuts 162, crops 360 + 360 + 395, corpus 273, real 105, tagged 110, white 84, corpus copies 40 + 40, patterned grounds 300 + 300, files without prints 148, one type 192 | 3301 | 0 |
| Option off: tagged crops | 1440 | 1 (a print split in two at 0.2 and 0.3, as before; the right side of one half no longer on the border) |
| Option off: margin copies | 70 | 2 (the copies at 1200 px, JPEG quality 50, of the repository's `mosaic-0001-1200-q50`) |
| Option on: noise 216, fixture cuts 162, table photos 141 and 204 crops of them, phone 17 + 36, scans 120, crops 395, real 105, corpus 273, files without prints 148 | 1817 | 0 |

In those two copies and in `mosaic-0001-1200-q50` the fourth print, 3 mm from the right border at 127 dpi,
goes from 0.70 with `film_type_uncertain` to 0.80; its outline is 1.9 mm from the full-size result's
instead of 3.7 mm, its picture 0.3 mm as before.

Time on the idle machine, `secondsDetect`: 105 real scans, two runs in each order, 48.4 and 61.7 s before,
50.0 and 54.7 s after (the build that runs second is the slower one each time; results the same);
the 192 cuts,
several at a time, sum of the detection times, 211 → 205 s. The rule is a few comparisons for each border position of a side.

Seeded errors (`/tmp` script of the unit, each rebuilt and run against the detection tests): 16; 9 red, 7
without a change of result. Red: the rule off; every cut-off profile beyond the gate left out; the new
rule without #131's quarter rule; the fitted line must lie away from the pass's outline; the border not
asked (the first version); the border must lie inside the outline; the border point asked in place of the
line; 0.2 mm; 8 mm. Without a change: the gate not asked for the new rule; the line not asked (it guards
a case no sample has: where it fails, all is as before this unit); the border anywhere but on the pass's
outline; the line asked at its anchor; agreement within 0.6 mm; within 3 mm; in pixels instead of
millimetres. 463 tests.

### 3.38 One thing of no film type does not ask for the narrow ground (U103), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-28. Before = cd081ef (U102), after = this unit on it. For
time; the results must stay.

**The defect.** Found by the Mac round on 5372549: a private phone photo of one print cost three times the
work since U101 for the same result (18.5 → 54.7 G instructions and 0.59 → 1.99 s with perspective
correction on, 14.3 → 50.6 G and 0.48 → 1.88 s with it off). None of 579 files that
the Develop thread timed and none of 2200 files here shows it, so a build with a trace of every reading
(branch `trace/U103-readings`, not merged; numbers only, the photo stays on the Mac) was run there. The
ground is "wide with reserve"; the first reading shows one thing of no film type and nothing else; U101's
rule "nothing has a film type" then reads the narrow ground at its three weak limits, on the file's proxy
and again on the smoothed one: eight readings and 128 guesses of the resolution instead of two and 32, the
six added ones with no evidence against none, three quarters of the time.

**The rule.** U101 added that trigger for pictures found without their frames, which carry no mark. Those
are several things. Now it needs at least two things of no film type; one thing alone is the scan's
subject. In the files here that read this reserve (86 of 369 table and phone photos, 170 of 192 cuts, 60 of
800 scans on patterned grounds, 8 of 168 on white), the trigger alone (ground "wide with reserve", no other
mark) led to a reading that was taken only in the cut 25 mm from the bottom, with three things; with one
thing it was asked eight times in six files (the cuts 130 and 135 mm from the bottom at both sizes, one
scan on a fibre ground, one table photo crop) and never taken.

**Tried first and dropped.** "No further weak limit when the first one shows nothing better": on patterned
grounds the reading at 1.2 or 1.4 is often the first that is taken (35 of the 66 times the reserve was read
there, 7 of 86 in the photos).
"No reading when the narrow ground's mask has the components of the wide one's (to 1 px and 1 %)": never
taken in 870 readings, but that holds for only 86 of the 576 readings that brought nothing. A reading that
brings nothing costs about as much as the first one, half in the guesses and half in the last pass with its
refinement; in the table photos of the first group that is 3 of 4 readings for 74 of 86 files. That cost is
older than U101 and stays (no stop was found that keeps every result).

`mosaic-0001-bottom130-1000-q90` (every print cut; read like that photo): stage A 8 → 2, guesses 128 → 32,
the result the same (one thing of no film type at 0.30). The four kinds of file here that the rule
touches, on the idle machine, `secondsDetect`, best of 5:

| File | Before | After |
|---|---|---|
| `mosaic-0001-bottom130-1000-q90` | 0.78 s | 0.31 s |
| The cut 135 mm from the bottom, full size | 1.71 s | 0.57 s |
| A fixture scan on a fibre ground, 150 dpi | 2.25 s | 0.65 s |
| A crop of a table photo | 0.50 s | 0.10 s |

The phone photo itself is private and is timed by the next Mac round; by its trace it goes back to the two
readings it had before U101 (0.48 s).

Sets against cd081ef (results without their time fields):

| Set | Files | Differ |
|---|---|---|
| Option off: noise 432, fixture cuts 162, crops 360 + 360 + 395, corpus 273, real 105, tagged 1440 + 110, margin 70, white 84, corpus copies 40 + 40, patterned grounds 300 + 300, files without prints 148, cuts of the real scan 192, one type 192 | 5003 | 0 |
| Option on: noise 216, fixture cuts 162, table photos 141 and 204 crops of them, phone 17 + 36, scans 120, crops 395, real 105, corpus 273, files without prints 148, cuts of the real scan 192 | 2009 | 0 |

Time on the idle machine, `secondsDetect`: 105 real scans 47.2 → 45.6 s (no file differs by more than
0.2 s, results the same); two public phone photos of one print 0.66 → 0.68 s and 1.37 → 1.42 s (they do
not ask for the reserve; within the noise of the runs). Peak RSS the same.

Seeded errors (`/tmp` script of the unit, each rebuilt and run against the detection tests): 8; 6 red, 2
without a change of result. Red: one thing counts (U101's rule); four things needed; exactly two; pictures
alone never ask; things of a type count instead; one thing never asks whatever its marks. Without a change:
three things needed (the one sample has three; two is the rule because two prints' pictures are pictures
alone as well); any thing without a type instead of all (as in §3.36). 464 tests.

### 3.39 A tag below 150 dpi that still says something (U104, #180), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-28. Before = db007b3 (U103), after = this unit on it. For
right results; time must not suffer elsewhere.

**The defect.** The Mac round's cuts of a real scan of four Polaroid 600, made 1000 px high by a preview
program that divides the resolution tag with the pixels (103 and 107 dpi, which is right): 40 and 65 mm off
the left were read at 132 dpi as Instax Square and Instax Mini at 0.55 to 1.00, 10 mm off the bottom as one
Instax Square filling the file at 297 dpi. A tag below 150 dpi is not trusted, since 72 and 96 are written
whatever the picture is, so the resolution is measured by guesses. The traces of §3.38's build show that
the guess near the tag found the right prints in both left cuts (106 dpi; a whole Polaroid 600 at 0.80 and
the one on the border at 0.64) and lost by its score to the guess at 132 dpi (two or three sure Instax,
1.60 and 2.40 against 1.44), which also ended the search. The cut 65 mm off the left fails the same way
when it is made from the public mosaic copy with the same program (`mosaic-0001-left65-1000-tag103`); cuts
of that copy made with another resizer do not.

**The rule.** A tag below the trusted resolution says something when it is not 72 or 96 and the file is a
flatbed's size at it (60 to 450 mm). (1) Between two guesses: one within 10 % of such a tag that shows a
print of a film type whole in the scan goes before a guess further from it, unless that one shows 0.25
more of such prints (summed confidence; prints on the scan's border do not count: what the border cuts
has the size of what is left). (2) A file read as one print more than 20 % from such a tag asks for the
reserve readings. (3) A result more than 20 % from it without a print whole in the scan and sure has its
film types at 0.7 at most (`film_type_uncertain`).

**Limits tried.** With the guess further away needing 0.5 more and counting only beyond 20 % from the tag
(the first version), a fixture scan of four Polaroid 600 tagged 30 % too high was read at the tag's guess
as four Instax Square below 0.7 (the right guess led by 0.31), and the three Instax Squares tagged right
were still read as a Polaroid 600 (its guess is 13 % from the tag). 0.25 and one limit of 10 % read both
right.

| File, option off | Before | After |
|---|---|---|
| `mosaic-0001-left65-1000-tag103` | 132 dpi, Instax Square 0.80 twice | 106 dpi, Polaroid 600 1.00 twice |
| the same, option on | 132 dpi, Polaroid 600 0.80 twice | 106 dpi, Polaroid 600 1.00 twice |
| `mosaic-0001-left40-1000-tag103` | 106 dpi, Polaroid 600 1.00 and 0.80, one cut print as Polaroid 600 0.55 | 106 dpi, Polaroid 600 1.00 and 0.80, both cut prints things of no type 0.36 |
| `synthetic-instax-square-three-1000-tag86` | 75 dpi, Polaroid 600 0.55, Instax Mini 0.30 twice | 91 dpi, Instax Square 0.80 twice, the third not found |
| `synthetic-instax-mini-file-tag110` (a made-up tag) | Instax Mini 0.80 | Instax Mini 0.70, `film_type_uncertain` |

Tags that are wrong, the risk of the rule: 40 fixture scans as 1000 px JPEG (86 dpi), each tagged with
0.75, 0.80, 0.82, 0.90, 1.00, 1.10, 1.22, 1.25 and 1.30 of its resolution (360 files; the factors around
0.8 and 1.22 are where an Instax Square and a Polaroid 600 change places). 358 are read as before. The two
that differ are one scan (three Instax Squares) at the right tag and at 1.10 of it, both better: resolution
more than 8 % off in 5 → 4 and 13 → 12 of 40 files. Prints with a wrong film type at 0.80 or more: 2 at 0.80
and 2 at 0.82 before and after (older than this unit), none elsewhere. The 96 cuts of the mosaic copy at
1000 px with their true tag (another resizer): 110 of 139 whole prints right before and after; three files
move by less than 0.1 mm. In all these 456 files no result more than 20 % from its tag has a type above
0.7 without a sure whole print, so rule 3 changes none of them.

Sets against db007b3 (results without their time fields), the sets of §3.38:

| Set | Files | Differ |
|---|---|---|
| Option off, among them the tagged crops 1440 and the scans with swept tags 110 | 5003 | 0 |
| Option on | 2009 | 0 |

Time on the idle machine, `secondsDetect`: 105 real scans 51.7 → 50.6 s and, with the builds in the other
order, 50.7 → 49.2 s (the same results; the build run second is the slower one in both). The
files of the table, best of 5: left 65 0.26 → 0.52 s, left 40 1.13 → 1.58 s (the reading that ended at the
guess of 132 dpi with every print sure now goes on to the next weak limit), the three Instax Squares 0.50 →
0.27 s, the Instax Mini 0.10 → 0.10 s. Peak RSS the same.

Seeded errors (`/tmp` script of the unit, each rebuilt and run against the detection tests that read a
tag): 19; 18 red, 1 without a change of result. Red: the tag says nothing between guesses; near within 3 %
and within 30 %; a guess further away needs no more, or one whole print more; a near guess counts without
a whole print; prints on the border count as whole; a guess further away is never refused; a near guess is
never taken for the tag; 72 and 96 say something; a trusted tag says something here too; any file size at
the tag; far beyond 60 % and beyond 5 %; a sure whole print does not keep the types; a print on the border
keeps them; the limit is 0.5; the limit is not applied to results. Without a change: a file as one print
far from the tag does not ask for the reserve (rule 2; no file here reads the reserve for it, the Mac
round's bottom cut below does). 468 tests.

**The Mac round** (build of this unit's code, the cuts of the original scan at 1000 px with their true
tags; the files are private, numbers only). All three are right, with the option off and on:

| Cut | Before (db007b3) | After, option off |
|---|---|---|
| 65 mm off the left, tag 103 | 132 dpi, Instax Square twice, sure | 105.6 dpi, Polaroid 600 1.00 twice |
| 40 mm off the left, tag 103 | 132 dpi, Instax Square and Instax Mini, sure | 105.9 dpi, Polaroid 600 1.00 and 0.80 (on the border), both cut prints things of no type 0.36 |
| 10 mm off the bottom, tag 107 | 297 dpi, the file as one Instax Square 0.80 | 109.8 dpi, Polaroid 600 1.00 twice, the two cut prints Polaroid 600 0.60 on the border |

In the bottom cut's first reading no guess showed a print (§3.38's trace: only the file as one print, and
no reserve asked), so it is rule 2 that reads the narrow ground there. With a tag of 96 or without a tag
the three files are read as before (132, 132 and 297 dpi, sure and wrong): nothing in them but the tag
says which reading is right. A second pale scan without a tag is unchanged as well (593 dpi, the file as
one Instax Square at 0.80).

### 3.40 What lies in the picture of a card cut by the photo (U105, #144), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-28. Before = d6346a5 (U104), after = this unit on it. For
right results with perspective correction on; nothing may change with it off, and no whole print may be lost.

**The defect.** A card that the photo's border cuts through its picture gets no box (#144). The Develop
thread cut the six public phone photos by 22 % on each side (24 files) and found a box inside such a picture
in two: three Polaroid 600 on wood, right 22 % off: an "Instax Square" at 0.45 with `inner_asymmetric` and
`frame_cut_off`, a window pane in the third card's picture; two cards on a white cloth, right 22 % off: a
thing of no film type at 0.30, the dark half of the lower picture. Neither search finds the cut card: on
wood the three touching cards are one piece of foreground that reaches the border; on the cloth the paper
is not told from the ground and only the dark parts of the pictures stand out. A rule "the box lies in the
picture of a card that runs out" therefore has nothing to hold on to, and the first two rules, fitted to
the two full-size files, did not hold at 2000 px (wood: an "Instax Wide" at 0.55 a tenth of the prints'
area; cloth: the search at an angle read the thing without the mark the rule asked for).

**The rules**, by what the box is:
1. `onlyCompletePictures`: a card at the border with a found picture whose margins are not its film type's
   is left out. It was kept at 0.45. In 936 crops of table photos these margins occurred on none of 565
   prints that were whole or had only their card cut, and on two of the six cut pictures that were returned.
2. `detail::dropFarTooSmall`: what would be a print 2.5 times smaller than two sure prints beside it goes.
   Three sure ones were asked for with the thing itself counted when it was sure, so an unsure thing needed
   three prints beside it.
3. `detail::dropThingsWithoutAPicture`: a thing of no film type goes where the search at an angle found no
   picture either and only placed one. Kept: the file as one thing, a picture seen without its frame
   (`frame_not_visible`; without this two scans lost the 0.06 box of a print whose paper is not told from
   the ground) and what the search at an angle returned.

**Cuts of the six public phone photos**, 10, 22 and 35 % off each side, full size and 2000 px, 144 files,
judged against the cards' true corners, option on:

| | before | after |
|---|---|---|
| whole cards found | 104 of 104 | 104 of 104 |
| card cut, picture at least 97 % inside: returned | 56 of 64 | 54 of 64 |
| picture cut: returned | 10 of 96 | 8 of 96 |
| boxes on no card | 2 | 2 |

The two that go in the second row are the thing of no type on the cloth photo's lower card, at both sizes:
it covered half of the picture, not the card. Still returned with a cut picture: four files read as one
print (a single card cut by 35 %, Instax Square at 0.32 to 0.60) and two cards with 4 and 5 % of the picture
outside, at both sizes (0.55 and 0.60, `frame_cut_off`). The two boxes on no card are one of those files and
a small thing beside a cut card (0.55). The two cuts of the report at eight sizes and qualities each
(1200 to 3072 px, JPEG quality 60 to 92): wood, seven wrong boxes in six files, none left; cloth, the thing
in all eight files, left in two (1600 px, and full size at quality 60), where the search at an angle reads
nothing at all: it stays at 0.30, as with the option off.

**Everything else, option on** (before → after, file by file):

| set | files | differ |
|---|---|---|
| noise on fixture scans | 216 | 0 |
| cut fixture scans | 162 | 0 |
| files without prints | 148 | 1: a thing of no type at 0.30 on a photo of a note goes |
| table photos A to D | 141 | 0 |
| phone photos, wrong-tag photos | 24 | 0 |
| crops of table photos | 936 | 2: cards with 3 and 13 % of the picture outside, "Instax Wide" at 0.45, go |
| fixture scans, two sets | 668 | 0 |
| real scans | 105 | 0 |
| cuts of the real scan | 192 | 7: seven boxes at 0.45 on cut prints go, five of them with a wrong film type; whole prints the same |

10 of 2592. Option off: the three places run only with the option on; the 24 cuts of the report and the 105
real scans were run all the same: 0 differ. ctest 471.

**Tests.** `Detection.WhatLiesInThePictureOfACardCutByThePhotoGetsNoBox` (`phone-wood-3p-a-right22-2500`:
four items on d6346a5, the two prints now) and `.APartOfACutPictureInWhichNoPictureIsFoundGetsNoBox`
(`phone-bed-2p-close-right22-1200`) fail on d6346a5; `.ThingsWithoutAPictureAndThingsFarTooSmall` asks
rules 2 and 3 with made-up items. Seeded faults: 13 (three sure prints as before, one, or the thing itself
among two; the margins kept at 0.45; no reading or every reading counts as without a picture; things of a
film type, the file as one thing, a picture without its frame, what the search at an angle returned or a
thing elsewhere taken out as well; the readings asked after the filters; nothing taken out), 13 red.

**Time.** The six public phone photos, option on, idle, best of three each: 6.71 → 6.69 s together (0.74
to 1.48 s each), peak memory the same (197 to 233 MB). The rules read the items' lists only.

**Not covered.** A single card cut by a third that fills the photo is read as one print (0.32 to 0.60); a
card with a few % of its picture outside is returned with `frame_cut_off`; where only the flat search sees
a part of a cut picture, the thing of no type stays at 0.30.

**A cut that is worse since U104** (found by the Mac round on its 1854 cuts, one file; reproduced here from
the public mosaic copy: 35 mm off the top, 1000 px, Lanczos, JPEG quality 80, tag 120). Before U104 the
search ended at a sure guess at 155 dpi (two Instax Square) and the layout rule turned both prints into
Polaroid 600 at 123 dpi; that guess happened to find all four edges of the picture of the print at the
scan's border. U104 takes the guess at the tag's scale, 124 dpi, which is the right one, and there three
of the four edges are found: the print is a cut print with a placed picture, 0.80 → 0.70 with
`inner_prior_fallback` and `film_type_uncertain` (U101's and #168's limits), its box and picture box the
same to 0.5 px. With the option on such a print is left out as a part of a card and the tilted reading
takes its place: the same box within 4 px on the public copy; on the private original its left side is
9 mm out, a reading that was there before and lost to the flat one. Tried and dropped: keeping a border
print as large as a sure print of its type (the #168 limit applies as well, and the tilted reading at 0.80
is preferred to 0.70 anyway). Of 18 such cuts here (30, 35, 40 mm; three filters; two qualities) one shows
it. Solved with §3.41.

### 3.41 A picture's edge a fraction of a pixel beyond its margin's window (U106, #180), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-28 and 29. Before = a203eca (U105), after = this unit on it.
For right results in small cuts without a usable resolution; whole prints may not be lost.

**The defect.** The public cut of a real scan, 65 mm off the left, 1000 px, without its tag (or with 72 or 96):
two Instax Squares at 0.80 at 132 dpi; true are two Polaroid 600 at 106 dpi. And §3.40's cut, 35 mm off the
top: a print at 0.70 with its type in doubt. In both the print at the border has a right margin of 7.63 mm
at the right guess; the window around the nominal 4.58 mm ends at 7.58. That is a fifth of a pixel (0.24 mm).
Three of four edges found is a print without a picture, so the right guess did not end the search.

**The rule.** Where a side has no edge in its window, one on the next pixel counts (`chooseType`), if
`detail::scaleIsGuessed`: no trusted tag, and two things or more found.

| Tried | Result |
|---|---|
| window ±3.2, 3.5, 4.0 mm; a second look 0.5 to 1.5 mm further | fixes the cuts; with 1.0 mm one full-size cut is measured at 425 instead of 346 dpi |
| the next pixel, always | 3 of 110 files with a tag 20 % off (trusted): wrong types 0.70 → 1.00 |
| the next pixel, without a trusted tag | a lone Instax Square cut at the top (0.80, right) → Polaroid 600 at 0.70 |
| the next pixel, without a trusted tag, two things or more | taken |

**Results.** The five public cuts (left 65 mm with no tag, 72 and 96; left 40 mm with 96; top 35 mm with 120): all right,
every whole print sure. 192 cuts of the real scan, option off: 15 files differ; whole prints lost 5 before and
after, none of a wrong type at 0.80 or more; prints at the border: three 0.70 → 0.80, one 0.55 → 0.60, one 0.60 → 0.55;
one box measured off: 0.70 → 0.80. **Costs:** in two files the second print goes from 1.00 to 0.80, because its
outline now reaches the scan's border by 1 to 2 pixels (another guess wins), and in one the outline's bottom
side is 1.6 instead of 1.2 mm off. Option on: 10 files differ, whole prints right 271 of 278 before and after.

Of all 5003 files with the option off 22 differ: the 15 cuts above; the public scan at 1200 px in four forms (the fourth
print 0.70 → 0.80, right); two cuts of one fixture print (a print at the border 0.20 → 0.45, of the right type); a film
photo without prints (one more doubt on a thing at 0.20). None of the 105 real scans, the 273 and 395 fixture
scans and crops, the 1440 tagged crops, the 110 wrong tags, the 600 files on patterned grounds or the 432 noisy
ones. With the option on 10 of 2592 differ, all cuts of the real scan.

**Tests.** `Detection.APicturesEdgeOnePixelBeyondTheMarginsWindowCounts` (fails on a203eca) and
`.TheNextPixelCountsOnlyWhereTheResolutionIsAGuess`; three older tests changed with the results (see
TEST-PLAN). Seeds: 6, all red (no second look; found but not used; also at a trusted tag; also for one print;
U101's and U100's rules off).

**Time.** One more look at one side's profile where nothing was found: not measurable.

### 3.42 A picture with a corner outside the photo (U107, #144), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-29. Before = U106, after = this unit on it. Perspective correction on.

The Mac round on a203eca cut all phone photos by 10, 22 and 35 % on each side and found three prints with a cut
picture at 0.80, two of them public. They carry `frame_cut_off`, which says "the card runs out, its picture is
complete", but a corner of the picture lies outside. How far the outermost corner of the picture is inside the
photo (+) or outside (−), in card sizes, for the 39 marked cards in the six public photos and cuts of them:

| Corner | Cards |
|---|---|
| −0.18 to −0.02 | 9 |
| −0.02 to 0 | 0 |
| 0.002 to 0.21 | 30 |

**The rule:** a marked card goes when a corner is more than 0.01 outside (`onlyCompletePictures`).

| 144 cuts (10, 22, 35 %; full size and 2000 px) | Before | After |
|---|---|---|
| whole cards found | 104 of 104 | 104 of 104 |
| card cut, picture at least 97 % inside: returned | 54 of 64 | 44 of 64 |
| picture cut: returned | 8 of 96 | 4 of 96 |

The ten in the second row have 97.9 to 99.9 % of the picture inside and a corner outside. The rule asks for the
complete picture, so they go too. None of the 2592 other files read with the option on differs (real scans 105,
cuts of a real scan 192, fixture scans 668, table photos 141, crops of them 936, noise, cuts, photos without prints).
With the option off the search at an angle does not run.

Seeds: rule off, limit 0.05 outside, limit 0.05 inside: 3, all red. Time: a comparison of four points a card.

### 3.43 Half a picture taken for a print, with the option off (U108, #183), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-29. Before = U107, after = this unit on it.

The public photo `phone-bed-2p-close` without the perspective option: an Instax Mini at 0.52 (the dark half of the
lower card's picture; the paper cannot be told from the cloth) and a thing of no film type at 0.13 that reached
191 px above the photo. After: two Polaroid 600 at 0.60, the lower one marked `frame_cut_off`. 13 resized, turned
or recompressed copies give the same.

| Option off, 5003 files | Differ | Only a hint box cut at the border |
|---|---|---|
| fixture scans 273; 40 of them as TIFF and as JPEG | 24; 4 | 24; 4 |
| patterned grounds 600, white grounds 84 | 103; 10 | 103; 10 |
| fixture cuts 162, noisy scans 432 | 53; 24 | 53; 24 |
| cuts of a real scan 192 | 2 | 2 |
| scans of one film type and cuts of them 192 | 2 | 0: two halves → the whole print (0.60 and 0.80), right |
| all others (105 real scans, crops, tags, frames, photos without prints) | 0 | |

A hint box is `frame_not_visible`, 0.3 at most: a picture seen without its frame, and the widest frame there is
around it. With the option on 0 of 2592 differ.

**Time** (idle, best of three): the photo 1.79 → 2.13 s, a scan of four touching prints 1.54 → 2.36 s; files that do not
ask are the same (phone-wood-3p-a 1.44 and 1.32 s, phone-glass-1p 1.17 and 1.19 s). 16 of 230 photos ask.

**Not covered.** The box of a print that touches the scan's border can still reach up to 5 % of a side past it; a card
at an angle changes nothing with the option off. Seeds: no part replaced, hints left outside: 2, both red.

### 3.44 More things than a scan can hold prints (U109, #188), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-29, idle, best of three. Before = U108, after = this unit on it.

The file: the public photo of 50 small cards, 3072 x 4096, as a TIFF tagged 96 dpi, which is wrong (a conversion
wrote it). The Windows laptop measured 4.0 s in b7441b3 and 7.4 s in a203eca.

| | 538 (5238bba) | before | after |
|---|---|---|---|
| tag 96, option off | 1.10 s | 6.69 s | 1.21 s |
| tag 96, option on (one run) | 5.91 s | 9.70 s | 4.41 s |
| no tag, option off | 0.67 s | 1.71 s | 1.79 s |

At the tag the first reading holds more things than `maxCount` (50) and warns `too_many_candidates`. It then asked for
the reserve of #180 (the narrow ground at weak limits 1.0, 1.2 and 1.4), 8.5 s of 10.8 in a trace on a loaded machine,
and took none. `readTheGround` returns the first reading in that case. The items are the same, 11 with the option off and
50 with it on. 0 of 5003 files with the option off and 0 of 2592 with it on differ by it.

**Not covered.** Without a tag nothing is found in that file, which is what the reserve is for, so its three readings
stay (about 1 s here, 0.5 s on the laptop). Seed: rule off, red.

### 3.45 Pale paper taken for ground in JPEG copies of a cut scan (U110, #180), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-29. Before = 1520a5c (U109), after = this unit on c58182c, which has the
same detection.

The public mosaic scan (`img0001-mosaic`, four Polaroid 600 on a white lid) with 20 to 60 mm cut off at the bottom, two
prints whole, at 1000 to 8000 px without a tag. Whole prints returned as Polaroid 600 at 0.6 or more:

| JPEG quality | Copies | Before | After |
|---|---|---|---|
| 40 | 30 | 60 of 60 | 60 |
| 50 | 19 | 16 of 38 | 38 |
| 55 | 39 | 55 of 78 | 78 |
| 70 | 19 | 25 of 38 | 38 |
| 75 | 30 | 58 of 60 | 60 |
| 90 | 10 | 20 of 20 | 20 |

The uncut scan is right at every quality from 50 to 90, before and after (its narrow fit is calm).

**Why.** The surface is fitted to the pixels within 6 (ΔE) of it, starting from the median colour along the border,
in two rounds. The lid runs from 238 to 246 in grey and the paper is 6 to 8 from it, so the first rounds hold both.
In `b40_3000_q70` the noise was 1.40 after two rounds (weak limit 6.4: parts of the paper count as ground) and is 0.61
with the range at 5 and four rounds (weak limit 3.6). More rounds at 6 end at 0.6 in some files and at 2.1 in others.

| Whole prints in 192 cuts of the public scan (278) | Before | After |
|---|---|---|
| option off: right (type, corners within 1.5 mm) | 245 | 250 |
| lost | 5 | 1 |
| wrong or no type below 0.8 | 2 | 0 |
| box off | 26 | 27 |
| option on: right / lost / box off | 271 / 1 / 6 | 270 / 0 / 8 |

With the option off 27 of these files differ and 0 of the 4811 others; with it on 27 and 0 of 2496.

**Time** (`secondsDetect`, better of two, idle): 12 of the copies above 35.3 → 39.8 s (not looked into),
24 of the 1000 px cuts 15.6 → 12.5 s, six phone photos 6.4 → 6.8 s, 20 patterned scans 9.4 → 9.2 s,
14 plain scans 4.1 → 3.9 s.

**Tried first and dropped.** The new fit started from the first one instead of the border's colour: 5 of 19 copies of
quality 50 stayed wrong. The new ground used for the first reading, or asked for by one sure print of the file's size:
a made-up Instax Wide with a black margin was cut in two (0.80 → two halves at 0.30).

**Not covered.** One cut (`L040_1000`, 106 dpi) has a print whose box goes from 0.8 to 1.6 mm off: the outline's
bottom side has two edges to choose from near that resolution (known since U102). One whole print of the 278 stays lost
with the option off. Seeds: no second fit, two rounds, range 6, the two other classes of ground, one untyped
thing asks, one print of the file's size asks: 7, all red.

### 3.46 Small JPEG copies without a resolution (U111, #167), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-29. Before = 73422e9 (U110), after = this unit.

Made-up scans of one to six prints reduced to the size in the first column and saved at JPEG quality 75 without a
resolution, as messengers do. Prints returned with their film type:

| Long side | Dark ground, 40 scans, 140 prints: before | After | Light ground, 48 scans, 156 prints: before | After |
|---|---|---|---|---|
| 900 px | 86 | 108 | 137 | 156 |
| 1080 px | 85 | 113 | 121 | 155 |
| 1440 px | 100 | 113 | 137 | 156 |
| 2000 px | 110 | 116 | 148 | 156 |
| full size (2339 px) | 117 | 118 | 156 | 156 |

A wrong type at 0.80 or more: 1 → 0 on the dark ground, 1 → 0 on the light one. The rule was made on the dark set; the
light set (`fkfixture --background 0.85/0.92/0.97`) was made afterwards.

**Why.** The ground of such a file is calm: its noise is at the least that stage A assumes (0.5), so the weak limit is
at its lowest (3.25 ΔE). The JPEG's marks around the prints are above that. Cards that stand out clearly grew together
or lost their shape: in `synthetic-gold-four-1080-notag` no print was found. The limit doubled for every reading gave
113 prints at 1080 px too, but cost prints at full size (117 → 116, at 1.5 times 113), so it is a reading of its own.

| Other sets | Before | After |
|---|---|---|
| 300 patterned grounds, JPEG (1200 prints): right (type, corners within 1.5 mm) | 975 | 1048 |
| boxes that are no print | 35 | 7 |
| 300 patterned grounds, PNG: right | 1066 | 1077 |
| 84 scans on white lids (336 prints): type right / right | 300 / 277 | 307 / 283 |
| 192 single cards cut by the scan's border: right type at 0.80 or more | 306 | 311 |

All sets, measured with this unit and U112 (§3.47) together, against 73422e9: 153 of 5003 files differ with the option
off (129 patterned grounds, 11 white lids, 10 single cut cards, 3 others) and 1 of 2688 with it on (a dark note is an
Instax Square at 0.20). Of the prints on patterned grounds and white lids 91 got right and 1 got wrong, none of them
sure of a wrong type. 105 real pictures: no difference.

**Time.** 164 real pictures, one after the other (`secondsDetect`): 86.4 and 86.9 s → 86.9 and 89.3 s. A file that asks is
searched once or twice more: the 84 scans on white lids 30 → 54 s, the 200 dark copies above 212 → 341 s of processor
time. The second extra reading is left out when the first one shows the same.

**Tried first and dropped.** Decided on the readings instead of the finished results: at 1080 px 103 prints instead of 113,
many are sure until the checks look at them. Without the rule that nothing found may go: a touching print was
lost in three files. One reading at three times the limit: 110 at 1080 px and two wrong types at 0.80. Not asking for
prints at 0.75: a fifth less time on the white lids, four types fewer.

**Not covered.** At 900 px 32 of 140 prints on the dark ground still have no or a wrong type (below 0.80). On white
lids three hint boxes (0.06, no type) of six went where the print beside them became sure.

### 3.47 Two sure and wrong results in cut scans (U112, #180), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-29. Before = U111 (§3.46), after = this unit.

**A cut card typed by its shape, option on.** The public mosaic scan with 6 to 14 mm cut off one side, 2000 px, true
tag, TIFF: 36 files. The wrong type on a cut Polaroid 600 (Instax Square at 0.55, in real scans on the Mac 0.80): 8 → 0
files. The search at an angle knows no size, and a Polaroid 600 without a strip of its frame has an Instax Square's
shape; the check against the file's resolution left out cards that the file cuts off. Two files keep an Instax Mini at
0.30 there: a print split by guess, another cause.

**The file as one print.** Two private scans of four Polaroid 600 were Instax Squares at 0.80. Their "picture" has
opposite sides that differ by 3.7 and 4.6 %. Largest difference in 95 real pictures that are one print: 1.8 % (at 1000 px),
in 497 made-up ones: 0.14 %, but for one round picture read as a Polaroid 600 (3.2 %). Above 3 % the result is 0.70 at
most, and it asks for the narrow ground.

### 3.48 One print beside others, ground beside a print (U113, #180), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = 309afbf (U112), after = this unit.

| 192 cuts of the public mosaic scan, 278 whole prints | Before | After |
|---|---|---|
| option off: right (type, box within 1.5 mm) / lost | 250 / 1 | 252 / 0 |
| option on: right / box off | 270 / 8 | 275 / 3 |

The boxes still off are 1.5 to 2.9 mm out, in 1000 px files.

**One print in a part of the file.** With 55 mm cut off at the right, 1000 px, four pale prints were read as one of them
at 0.80. The wide reading found no card; the search for a single card found one, and a sure print asked for nothing
more. It covers 28 % of the file. The ground kept in reserve shows both whole prints at 1.00. The file takes 0.16 s instead
of 0.10 s.

**Ground beside a print.** With 105 to 125 mm cut off at the bottom and the option on, the box of the right print reached
up to the file's border, 7 mm above the print. The search at an angle read card and ground as an Instax Square (0.80,
type and all), which lowered every flat print to 0.75 and then took its place.

All sets against 309afbf: 4 of 5003 files differ with the option off, 9 of 2688 with it on, all for the better or
without a change of the prints. Beside the mosaic: a made-up scan whose Instax Square was a Polaroid 600 at 0.70 and
240 dpi is right at 1.00 and 301 dpi, and one with two whole pale prints, of which one was found, gets the other at 0.75.

**Time.** 45 real pictures one after the other: 25.0 and 23.2 s before, 24.4 and 22.6 s after. A file that asks is read up to
three times more: the scan with the two pale prints takes 3.4 s instead of 0.5 s.

### 3.49 Single prints with a few millimetres cropped off (U114, #167), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = 150f2a9 (U113), after = this unit.

One print fills the file, a random strip is cropped off each side, half of the files are turned by 180°, 500 to 1600 px long, JPEG 60 or
85, no resolution. The limits were set on the first group; the second was made afterwards with other random numbers.

| Group | Prints | Right type: before | After | Wrong at 0.80 or more: before | After |
|---|---|---|---|---|---|
| First (0 to 3 mm a side) | 160 made-up Instax Square | 48 | 93 | 39 | 24 |
| | 160 made-up Polaroid 600 | 134 | 145 | 0 | 0 |
| | 76 copies of 19 real Polaroid 600 | 60 | 63 | 1 | 1 |
| Second (0 to 2.5 mm) | 240 made-up Instax Square | 101 | 183 | 63 | 20 |
| | 240 made-up Polaroid 600 | 213 | 229 | 0 | 0 |
| | 76 copies of 19 real Polaroid 600 | 65 | 65 | 0 | 0 |

No print that was right got wrong. (In 22 and 14 of the Instax Squares nothing is to be seen: white on white.) The real Instax
Square of #131 without its resolution is right at 320 to 900 px; it was a Polaroid 600 at 0.70 to 0.80. Whole prints
reduced to 800, 500 and 320 px (the other 267 copies): the same types as before.

**Why.** Both cards are 1 : 1.2. In the scale that its picture gives, an Instax Square's margins are 2.8 mm wider than a
Polaroid's at one end and 1.9 mm at the sides, so it takes some cropping before they pass for a Polaroid's. Whole real Polaroid 600
cards have margins up to 0.7 mm wider than the type's. The limit is 1.0 mm.

**Tried first and dropped.** 0.5 mm where another margin is over 1.2 mm narrower: ten more Instax Squares right in the second
group, but a real, whole Polaroid 600 became an Instax Square at 0.70, in all its copies. A found picture before a placed one also
beside round pictures: three small copies of pale round prints became Instax Squares.

**Not covered.** An Instax Square cropped evenly by 2 to 3 mm has the margins of a Polaroid 600 and stays one, at 0.80. A
cap for all cropped prints was worked out on the first group: it would leave 4 or 5 of 15 such results sure and take the
certainty from 51 to 87 of 90 right Polaroids.

All sets against 150f2a9: 2 of 5003 files differ with the option off (a black print on a white margin, 1400 px: its box moves by
2 px and the resolution from 304 to 302 dpi; still 0.45), 0 of 2688 with it on. The sets of several prints were run with the
0.5 mm limit, the ones with single prints with the final one. Nothing is read once more, so the time stays.

**U115, a side effect of the second rule.** 432 copies (500, 320 and 240 px) of made-up crops: two black Instax Squares in
black frames had become Polaroid 600 (0.55 before and after). The guess as a Polaroid 600 had found the picture at 0.68,
with a margin 1.2 mm too wide; the guess as an Instax Square missed one side in the black. Now a found picture that is not
sure (below 0.80) and whose margins say another type does not go first: both are right again, the other 430 and the 476
cropped copies above keep type and confidence. Without the 0.80, two Instax Squares of the held-out group became Polaroid
600 at 0.80 and some 30 right ones fell to 0.70.
The sets with single prints and the real files (1943 off, 526 with the option on) do not change.

### 3.50 A shade as light as the paper (U116, #180), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = 79e6f4b (U115), after = this unit.

**A correction first.** The corners of the four prints of the public mosaic scan were noted in U103 from the detector's own
boxes. Read off the picture at three times its size they lie 0.6 mm further in, the lower right one 2.1 mm. With the old
corner that print lay outside the file and was never counted. "Right" (within 1.5 mm) in §3.38 to §3.48 is therefore measured
against corners that were too far out; types and found prints there are not affected.

**What was wrong.** Beside the pale lower right print lies a strip of shade up to the scan's border, 87 to 90 in
lightness where the paper has 86 and the lid 93. Its hue is the lid's. The measurement of the side at full size goes by
lightness and took the far end of the strip, or the scan's border, for the end of the paper. The points there pulled the
whole side out. In the full-size scan the right side was 1.3 mm (top) and 2.1 mm (bottom) outside; now 1.2 and 0.4 mm.

| Furthest corner of the box, 370 whole prints in the 192 cuts | Off: before | after | On: before | after |
|---|---|---|---|---|
| more than 1.5 mm off | 226 | 185 | 165 | 126 |
| more than 2 mm off | 95 | 13 | 67 | 4 |
| median (mm) | 1.63 | 1.51 | 1.22 | 1.15 |

Types, found prints and confidences are the same. One file is worse: 5 mm cut off at the bottom, 1000 px, option on. There the
flat reading takes the place of the tilted one for two prints (1.4 → 2.7 and 2.5 → 3.4 mm).

The Mac's case was rebuilt by widening the mosaic at the right (90 files, 210 whole prints): more than 2 mm off 79 → 8.

**Is paper cut off?** 59 made-up scans with white or patterned lids differ. In the 73 prints whose box moved, none
loses more than 0.02 mm of paper that it did not lose before. A first version cut 0.29 mm off a white
print on a lid hardly lighter than it (JPEG 30); hence the 4 %. Moving every point by its hue, not only those outside the
fitted line, made points of two kinds in a side and cost sure prints their confidence (dropped).

**Made-up table photos**, option on: of 37 boxes that moved in 24 photos, 14 are more than 0.1 better (sum 5.7 better), 5
worse; the largest loss is a print on a floral cloth at 0.24 (0.7 → 2.6).

All sets, run with a version without the two last conditions (4 % and 2.5 mm); the files that differed were repeated with
the final one, except the last two. Option off: 0 of 1943 single-print, corpus and real files beyond 0.1 px, 1 of 162 fixture cuts, 0 of 432 noise files.
On: 0 of 105 real files, 2 of 273 corpus files, 0 of 162 cuts, 1 of 216 noise files, 0 of 936 cut photos.

### 3.51 Single prints with one side cropped (U117, #167), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = 33f8f10 (U116), after = this unit.

The Mac thread's real crops had 30 of 1464 Polaroid 600 as Instax Square at 0.80, most with the top cropped. Here 1 to 6 mm were cropped
off one side of 19 real Polaroid 600 (1200 px, JPEG 88, no resolution). The limits were set on these. The four prints of the
public mosaic scan (1000 px) were cropped the same way to check them; the wider limit below came from that check.

| Cropped | Prints | Right type: before | After | Right at 0.80 or more: before | After |
|---|---|---|---|---|---|
| Top, 2 to 3 mm | 38 real | 27 | 34 | 27 | 30 |
| Top, 4 to 6 mm | 57 real | 2 | 26 | 1 | 1 |
| Bottom, 2 to 3 mm | 38 real | 33 | 38 | 31 | 27 |
| Bottom, 4 to 6 mm | 57 real | 6 | 52 | 1 | 0 |
| Top, 2 to 6 mm | 20 mosaic | 8 | 11 | 6 | 6 |
| Bottom, 2 to 6 mm | 20 mosaic | 0 | 20 | 0 | 0 |

Cropped left or right nothing changes. Wrong at 0.80 or more: 3 before and 3 after, all at the top.

**Why.** With 3 mm off its top or bottom a Polaroid 600 has an Instax Square's shape. At the bottom the picture is found and three margins are
still the Polaroid's. At the top the reading as an Instax Square puts the picture's upper edge where that card has it, some 10 mm
too low, and its picture is 5 to 10 % wider than high; the reading as a Polaroid had a square one and lost, because its card
was a little further from the file's shape.

**The groups of §3.49** (cropped at all four sides by random amounts): Polaroid 600 right 145 → 148 of 160 and 229 → 235 of 240,
the real ones 63 → 64 and 65 → 66 of 76. Instax Square 93 → 93 of 160 and 183 → 177 of 240, wrong at 0.80 or more 24 → 24 and 20 → 19.
An Instax Square with a strip off three sides can have three of a Polaroid's margins.

**Tried first and dropped.** A square picture also winning when its guess came second: files that are no card at all (a print
with a black margin) became Instax Squares at 0.70 or got another box, 7 of 360. All three margins 0.8 mm wider without asking
that the two sides are alike: as many Polaroids, more Instax Squares lost.

The sets with single prints and the real files (1943 off, 526 with the option on) do not change. The sets with several prints
were not run: both rules ask only for a print that fills its file.

**Not covered.** 5 to 6 mm off the top: the file is then more than 5 % from the Polaroid's shape and is not read as one.

### 3.52 A side that the scan's border cuts (U118, #180), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = ba16bd5 (U117), after = this unit.

The Mac thread's round on U116 showed two sides that cut into the paper, both of prints cut by the file's border: the paper goes on to
the border, 10 of 100 profiles see some edge (the picture's end, a shade), and three of them had been moved by U116's rule. The line through
the rest was slanted. Both show in the public mosaic cuts (left 15 mm at 1000 px, right 10 mm at full size), and so do older cases without
U116: right 10 mm at 1000 px, 3.6 mm into the paper at 0.80.

Now such a side is not measured and stays where the pass saw it. It is one whose middle lies on or beyond the border and of whose
profiles fewer than half see an edge.

| 192 mosaic cuts, option off, all prints, 1976 sides | U115 | U117 | After |
|---|---|---|---|
| more than 1 mm of visible paper outside a side | 45 | 47 | 34 |

No side got worse. The 34 left belong to boxes of the wrong type or to strips taken for a print, all below 0.80. Of the 370 whole
prints three boxes move, by 0.05 mm or less, to the better. Cut prints at 0.80 fall to 0.60, as others
cut the same way had.

Made-up table photos, option on: two cards cut by the photo's border keep their box side at the border and get a wrong type
(Polaroid 600 at 0.75 → Instax Square at 0.60).

All sets were run, those with several prints too (which U117 had left out). Files that differ from U117: 20 of the 192 mosaic cuts with the
option off, all in prints that the border cuts and three whole ones by 0.05 mm; up to 20 with it on; 4 of 936 cut cards in the
table photos; none elsewhere.

A print that the border cuts and whose picture was placed, not found, now has the reason `film_type_uncertain` at any
confidence. Before it came only with the cap at 0.70. This was changed after the sets; in the 192 cuts nothing else moves by it.

**Tried first and dropped.** The same for sides up to 1 mm inside the border: a whole print 1.4 mm from the border fell from 0.80 to
0.60 in two JPEG 50 copies.

### 3.53 The picture of a print with one side cropped (U119, #167), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = 5554528 (U118), after = this unit.

The Mac thread's round on U117 left 14 Polaroid 600 called Instax Square at 0.80. In the six it measured, the upper side of the
picture lay 2.7 to 5.7 mm inside the picture and the other three sides were right. The picture's edge is looked for where the film type has it.
With a few millimetres cropped off the top it lies further out, and a line inside the picture is taken for it.

Now the other three margins, when alike (ΔE 8), give the paper's colour. Where at least 1.5 mm outside the edge taken is not of
that colour, the side goes out to the first line of paper. Among the guesses of the resolution such a reading counts as one whose picture
was placed. The margin opposite the cropped one may be up to 1.6 mm narrower than the type's.

| 19 real Polaroid 600, one side cropped, no tag | Before | After |
|---|---|---|
| top 3 to 5 mm: picture's height more than 1 mm off | 49 of 57 | 22 of 57 |
| top 3 to 5 mm: right type | 41 of 57 | 48 of 57 |
| bottom 4 to 6 mm: right type | 52 of 57 | 57 of 57 |
| all 456 crops: wrong type at 0.80 | 3 | 1 |

| Other cropped copies | Before | After |
|---|---|---|
| 4 prints of the public mosaic, top 3 to 5 mm: height off | 9 of 12 | 0 of 12 |
| the same, top 5 mm: right type | 0 of 4 | 4 of 4 |

Copies cropped at all sides: 552 of Polaroid 600, made up and real, wrong type 33 → 25; 400 of Instax Square, no change (87).

All sets were run, those with several prints too: 7571 readings, 54 differ, all of made-up single prints. Real
scans and photos do not change. In 48 of the 54 (a card inside an even 5 % margin of ground, tagged 7 to 15 % wrong) the picture's box
had three sides on the card's edges and the print was shown at 0.90. Its fourth side now lies there too, and the print is at 0.55.
Of six black frames whose picture is as dark, two pictures lie nearer (3.9 → 1.5 mm off), one further off (1.5 → 4.0 mm, at 0.45), and
three wrong types fall from 0.70 or 0.64 to 0.55.

Left: a top cropped by 6 mm leaves no paper there, and the picture is still placed (17 of 19 are Instax Squares, all below 0.80). A pale
sky of the paper's colour hides the edge (the one left at 0.80).

**Tried first and dropped.** The new edge counting as found among the guesses: seven more made-up Polaroid 600 with all sides
cropped became Instax Squares, because their file has that card's shape and the reading as that card now had a picture too.

### 3.54 The shape of the picture (U120, #167), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = dcc2986 (U119), after = this unit.

A Polaroid 600 with a few millimetres cropped off has the shape of an Instax Square's card, and its margins alone leave the type
open. Its picture is not cropped, and has another shape: 76.8 × 78.9 mm by the maker (0.973 as wide as high), an Instax Square's is a
square. Real prints agree:

| Whole real prints | Number | Picture's width / height |
|---|---|---|
| Polaroid 600, scans and photos, here | about 40 | 0.968 to 0.980 |
| Polaroid 600, flatbed scans, measured by the Mac thread | 29 | 0.9692 to 0.9790, median 0.972 |
| Instax Square, flatbed scans, measured by the Mac thread | 6 | 0.9927 to 0.9996, median 0.995 |

One print reads 0.003 to 0.005 higher on one scan than on another, so 0.984 to 0.990 stays undecided.

| 19 real Polaroid 600, one side cropped, no tag | Before | After |
|---|---|---|
| all 456 crops: right type at 0.80 | 142 | 230 |
| all 456 crops: right type below 0.80 | 184 | 96 |
| all 456 crops: wrong type at 0.80 | 1 | 0 |
| all 456 crops: wrong type below 0.80; no type or several boxes | 45; 84 | 46; 84 |
| left or right, 1 to 3 mm: right type at 0.80 | 45 of 114 | 111 of 114 |
| top or bottom, 1 to 3 mm: right type at 0.80 | 97 of 114 | 108 of 114 |

| Other cropped copies | Before | After |
|---|---|---|
| 4 prints of the public mosaic, one side (112): right type at 0.80 | 38 | 79 |
| 152 copies of real Polaroid 600 cropped at all sides: right type at 0.80; wrong type | 73; 14 | 99; 7 |
| 400 made-up Instax Squares, 400 made-up Polaroid 600 (square picture), all sides; 55 crops of a real Instax Square | | no change |

All sets were run, those with several prints and those with perspective correction too: none of 7571 readings differs. 508 tests pass.

Left: 6 mm off the top leaves no paper there, the picture is placed (17 of 19 are Instax Squares, all below 0.80); 4 to 6 mm off the left or
right (83 of 114 have no type: the file has no card's shape). An Instax Square with a square picture that its margins make a Polaroid 600
stays one, because the type table and the made-up prints have a square picture for that too.

### 3.55 The whole file as a card (U121, #180), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = U120, after = this unit.

The Mac thread's round on U118: with the option on, one real scan (one print, 12 mm of ground around it, the file nearly of a card's shape)
got a box around the whole file, Instax Square at 0.22, instead of the print's, Polaroid 600 at 0.80. The flat search takes the
file for the card and the print for its picture in every build. A flat reading at 0.20 or more keeps out what the search at an angle finds
where its picture is; U118 keeps the sides at the border steady, and the reading went from 0.17 to 0.22.

An unsure reading (below 0.5) that is the whole file no longer keeps out a sure print (0.80) with a picture of its own. The scan is not in
the cloud and 36 look-alikes from the public scans do not fail, so the test has the scan's boxes; the Mac has to confirm the file.
Sets with the option on (1826 readings, tables, cut scans and the mosaic): none differs.

Left, option off: the same scan still gets the box around the whole file. And `fkcli detect --dpi N` (the app has no such field) skips the
second readings: all nine copies of patterned prints that are right with N as the file's tag are wrong with it.

### 3.56 A square picture (U122, #167), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = 3e19f26 (U121), after = this unit. Files are single prints without a resolution.

An Instax Square with a few millimetres cropped off has the shape and nearly the margins of a cropped Polaroid 600. After U120 only a
square picture is left to tell them apart. Such a print is now at 0.70, and of the type as which about the same is cropped off every side.

| Cropped at all sides, up to 3 mm each | Before | After |
|---|---|---|
| 400 made-up Instax Squares: right type (at 0.80) | 270 (112) | 301 (112) |
| the same: wrong type at 0.80; below 0.80 | 43; 44 | 11; 45 |
| 55 crops of one real Instax Square: right type; Polaroid 600 | 24; 9 | 27; 6 |
| 152 copies of real Polaroid 600 | | no change |
| 400 made-up Polaroid 600 with the maker's picture shape: right type (at 0.80) | 397 (383) | 397 (383) |
| 400 made-up Polaroid 600 of the fixtures, square picture: right type (at 0.80) | 386 (241) | 358 (20) |

**The price** is in the last row. The fixtures' Polaroid 600 have a picture of 79 × 79 mm, which no print measured so far has. For the row above it
their pictures were made 76.9 mm wide.

**Tried first and dropped.** Every such print an Instax Square: 309 of the 400 Instax Squares right, but nearly all of the fixtures' Polaroid
600 wrong.

All sets were run together with the next unit (§3.57): 7571 readings, 101 differ. Of these 40 come from this unit: the fixtures' Polaroid 600 with 1.5 mm cropped
off every side keep box and type and fall from 0.80 to 0.70. 510 tests pass.

### 3.57 The edge of a pale sky (U123, #167), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = U122, after = this unit.

The Mac thread's round on U119: with 4 mm off the top the picture's upper side was still wrong in 61 of 92 crops, with paper left above all of
them. A sky is darker than the paper at the picture's edge, and has the paper's colour a few millimetres further down. Seen from the place where
the type has its picture, everything up to the border is paper, and no edge is found. Now such a side is read from the border inwards.

| 19 real Polaroid 600, no tag | Before | After |
|---|---|---|
| 1 to 5 mm off the top: picture's height more than 1 mm off | 23 of 95 | 2 of 95 |
| 5 mm off the top: right type | 13 of 19 | 18 of 19 |
| 4 mm off the top: right type at 0.80 | 0 of 19 | 3 of 19 |
| 152 copies cropped at all sides: right type (at 0.80); wrong type | 142 (99); 7 | 145 (100); 4 |

Cropped Instax Squares (400 made up, 55 of a real one) differ in one. All sets (7571 readings, §3.56): 61 differ through this unit, all a made-up card inside an even 5 %
margin of ground, tagged 7 to 15 % wrong. The picture's box lies on the card's edges there, as before at 0.55 in 49 of them; 12 come to it from
0.70. 511 tests pass.

Left: two of the 95, where a line inside a pale sky is taken for the edge. 6 mm off the top leaves no paper.

### 3.58 Prints on one table give each other's size (U124, #145), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = U123, after = this unit. Only with perspective correction on; off, 60 files of the general set
give the same results as before.

Equal cards on one phone photo came out with different types (#145): the margins of one were read a little wrong, or its frame was the picture's edge (white cards on
a white cloth). The existing rule for equal cards compares their areas and margins in the photo, and neither helps there. Cards on one table lie in one plane, though, so the known
ones give every other one's size in millimetres: 72 × 86 and 88 × 107 mm are 20 % apart, where the proportions are 2 % and the margins 1 mm apart.

| With the option on | Before | After |
|---|---|---|
| 48 new photos, 216 prints, seen at 0.3 to 0.7 of the tilt scale: wrong type | 16 | 3 |
| the same: right type and frame, at 0.80 | 138 | 144 |
| 62 photos of the table sets with 4 or 9 prints or 4 of one type: wrong type | 11 | 6 |
| the same: right type and frame | 287 | 291 |

Sizes measured from the corners alone, in a trial of the same fit: for all 607 prints of these photos and the smaller table sets whose frame was right, the size nearest was the right one (corners 0.1 to 1.2 mm off).

All sets with the option on (2568 readings): 18 differ, all for the better. An Instax Square beside other cards gets its type in eight files that
show the same made-up scan cut in different ways, three Instax Wide in two photos and four cut Polaroid 600 get theirs; three pictures whose cards have the colour of the
ground get the whole card; one frame of no print's size falls from 0.70 to 0.55.

One plane through one other card alone is not enough: real cards are not quite flat, and the error grows with the distance. All corners are fitted together for that reason. Time: photos of 20 and 30 cards take as long as before (4.7 and 5.7 s; differences below the noise). 513 tests pass.

Left: a frame that is neither a card's nor a picture's size stays as it is (0.55). Prints of less than 290 px are not used as measures, so photos of 40 and more cards do not change.

### 3.59 One print in an added margin (U125, #131), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = U124, after = this unit.

A scan of one print to which an editor added a white or pale margin: white paper differs from a margin of 245 or 255 by one to ten levels. The whole file became the
print's outline, at 0.90 with a right resolution tag, or an Instax Square's; other files had the right outline marked for its faint frame. No pixel tells such a margin from the
paper, but it has one even colour, so the mean over a tenth of a side shows a step of 0.6 levels at the pixel where the paper begins.

| Option off | Before | After |
|---|---|---|
| Public samples, margin 245 (30 files): right type | 16 | 30 |
| the same: outline within 5 px / whole file as the outline | 6 / 23 | 30 / 0 |
| the same: right and sure (0.80) | 6 | 30 |
| Public samples, margin 255 (30 files): right type | 28 | 30 |
| the same: outline within 5 px / right and sure | 20 / 8 | 30 / 30 |
| Public samples of one white print, margin 255 (12 files): right type | 6 | 12 |
| 190 new files (19 real prints, margins of 5 colours, 1000 and 2600 px): right type / outline within 1 mm | 189 / 184 | 190 / 189 |
| the same: right and sure / sure and wrong | 161 / 3 | 188 / 1 |
| 74 new files that hold no print (ordinary pictures in such a margin): sure prints | 0 | 0 |

19 prints whose paper is burnt out to 255, so that paper and margin are one, keep their results. The one that stays wrong was sure before and is not read again.

Of about 19 000 local files, 4 900 have such a margin, nearly all of them made-up margin sets. Of the other files none is read differently, as the rule is not reached. 1065 of the 4 900 were read with both versions: 106 differ, all with the
right outline and type (four of them 0.70 instead of 0.80: their resolution tag is a little off). With perspective correction on, 68 of 453 differ in the same way.

Time: the search for the margin takes 0.6 ms and ends at the first rows of most files. A file that has one and is not sure is read a second time: 0.74 s → 0.98 s and 0.71 s → 0.87 s for two samples of 1400 px. 515 tests.

### 3.60 Whole cards with the perspective correction off (U126, #115, #116), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = U125, after = this unit. All rows with the option off.

Three private real pictures (two cards with patterned borders, a camera photo of a white card on a pale cloth) were right with the perspective correction on and wrong with it off,
though each card is seen straight on. The search at any angle now also runs when nothing clear was found, when a thing has no print's size, or when a type is in doubt, and its whole
straight cards are used. The pictures of the made-up photos are the 19 public prints and, in the photos of many cards, real scans that stay private.

| Option off | Before | After |
|---|---|---|
| 56 made-up camera photos, one white card on pale cloth: outline within 2 % and type right | 28 | 48 |
| the same: right and sure (0.80) / sure and wrong | 27 / 1 | 38 / 1 |
| 57 made-up pictures of a coloured or patterned card on a blurred ground: outline and type right | 50 | 54 |
| the same: right and sure / sure and wrong | 50 / 1 | 54 / 1 |
| 9 made-up photos of 12 to 42 cards on a table (228 cards): found at 0.60 or more, outline within 2 % | 0 | 220 |
| 20 made-up photos of 9 white cards on a pale quilt (180 cards): the same | 0 | 176 |
| 192 ordinary pictures that hold no print: files that differ | | 0 |

Of 624 mixed local files 3 differ, all for the better, and of 2881 made-up photos and cuts 35: the photos of many cards above, five others with more or surer cards, and one card whose
outline moves by 5 px of 1248 (0.80 before and after). In one of them a card's corner is 3 % of its width off, marked for a look (0.60). With the option on this path is not taken.

Not found yet: a table photo in which some cards are clear and the others are not (three sure, the rest hints) keeps its hints, as the search runs only when nothing is clear.

Time: one more reading for a file in which nothing clear was found. 36 such files: median 1.11 s → 1.43 s, longest 3.3 s → 5.7 s. The photo of 42 cards: 2.7 s → 5.2 s. 517 tests.

### 3.61 A cropped print's picture with margins of different shades (U127, #167), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = U126, after = this unit. Option off.

A real Polaroid 600 with 4 mm cropped off its top was sure at 0.80 with the picture's upper side 5 mm too low, on a bright line inside the picture. That scan is private; it was rebuilt from
its measured sizes and brightness with the public prints (114 files of 1000 px, 0.4 mm of paper left at the top, the other margins up to 35 levels darker, at random).

| | Before | After |
|---|---|---|
| Picture's box within 1 mm | 82 | 98 |
| Type right | 79 | 90 |
| Sure (0.80) with a wrong box | 1 | 0 |

Of 2240 cropped prints one differs: its right side is 22 px askew and it is now marked for a look (0.70). Of 745 other local files none differs. 519 tests.

### 3.62 One wrong outline among equal cards (U128, #145), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = U127, after = this unit. Perspective correction on.

Cards that look equally large in a photo get one type: how far each is from every type's layout is added up. An outline with a wrong side can have the shape of no Polaroid 600 at all, and that
one print ruled the type out for all others. A private photo of 13 prints was given 13 Instax Squares. An outline now counts at most 10 against a type (a right one: 1 to 3).

On the outlines of that photo, as the search gave them, 12 of the 13 prints become Polaroid 600 and the one with the wrong outline is of no card's size. Of 551 photos (made-up tables and the public
samples) 5 differ, none for the worse: in a photo of 50 cards 38 types are right instead of 35, and in two photos an Instax Square is sure (0.80) that was marked for a look. With the option off 40 photos of
tables are the same. 519 tests.

### 3.63 Cards beside clear ones, perspective correction off (U129, #115, #145), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = U128, after = this unit. All rows with the option off, unless said.

Two causes. When the picture of most cards on a table was not measured, the type of all stayed the one of the first guess: whole tables of Polaroid 600 were Instax Squares, some at 1.00.
And the search at any angle was not run when some cards were clear and the others only hints. "Right" below is a Polaroid 600 with every corner within 2 % of the card's width.

| Made-up table photos, cards turned by up to 9 degrees | Cards | Right before | Right after | Sure and wrong before | After |
|---|---|---|---|---|---|
| 48 photos of 4 to 12 cards, 1500 x 2000, six grounds, 19 real prints | 372 | 303 | 363 | 18 | 1 |
| 72 photos of 4 or 6 cards, 900 x 1200, four public prints | 360 | 149 | 313 | 43 | 3 |

(With the option on the first set had 366 right and 2 sure and wrong before this unit.) Most of the 47 cards still missed in the small photos keep about the right outline with the wrong type,
at 0.55. The one sure and wrong card of the first set is 2.2 % off.

Of 3704 other local files 63 differ: cards found that were hints or missing (also in cut scans without a tag), and wrong types that are right now or no longer sure. No outline got worse; one print
that was hidden under its neighbour goes from 0.80 to 0.70. 560 cropped single prints are the same, and so are 551 photos
with the option on.

Time: one more search in files with a hint or a doubt. 21 of the files that differ, one at a time: median 1.40 s -> 2.17 s, longest 7.9 s -> 10.3 s. 520 tests.

### 3.64 A margin on some sides only (U130, #131), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = U129, after = this unit. Option off, unless said.

An added margin was only measured when it was on all four sides. With white on one, two or three sides the whole file was the card.
285 made-up files: 19 crops of real Polaroid 600 prints, a margin of 1, 3, 8, 15 or 30 % on one to three sides, white to light grey, 900, 1600 or 2600 px.
"Right" is a Polaroid 600 with every side within 1.5 mm.

| 285 files | Right and sure | Right, unsure | Wrong, unsure | Wrong and sure | None |
|---|---|---|---|---|---|
| Before | 107 | 85 | 63 | 8 | 22 |
| After | 281 | 1 | 2 | 0 | 1 |
| After, option on | 279 | 2 | 2 | 1 | 1 |

The one that is wrong and sure with the option on is so before this unit too (its lower side is seen at an angle, 11 mm off).

About 19 800 other local files were measured for a margin. The answer changed for 637; 117 of these are read differently. 58 go from a wrong type or a doubt
to right and sure, 51 were right and sure and lose the margin from their box, 6 stay right with a box that was 12 to 19 px too large, at 0.70 instead of 0.80. None got worse. Of 400 files whose margin
is the same, 3 differ: in each, one print that was read as two halves is one again.

A first version also took steps of 1.5 levels inside the even paper of cropped prints for a margin and cut 1 to 2 mm off about 30 of them. So a side without a margin has to
differ from the margin by 3 levels. White paper within 3 levels of the margin is read as before.
And the end of such a margin has to run straight along the side: the ground around a print turned by half a degree was cut off with up to 5 px of its paper
(`Detection.SinglePrintLeavingTheScanIsContained`).

Time: one more reading in files with such a margin, 20 of them one at a time: median 0.24 s -> 0.41 s, longest 0.90 s -> 1.13 s. Looking for the margin takes about 1 ms. 520 tests.

### 3.65 A sure print beside its margin (U131, #131), cloud Linux VM
Machine as in §3.7, Release, measured on 2026-12-30. Before = U130, after = this unit. Perspective correction on, unless said.

A print that was already sure was not compared with the added margin. In the files below the margin was measured right each time, and the outline was
somewhere else: its lower side at an angle (up to 19 mm off), a side 3 to 4 mm out in the margin, or, once, the outline of an Instax Square with a wrong shape.

| Files | Right and sure before | After | Sure and wrong before | After |
|---|---|---|---|---|
| 600 from ten real prints (Polaroid 600, Instax Mini, Instax Square), margin of 3 to 30 % on one to four sides, 1000 and 2000 px, with and without a tag | 595 | 600 | 5 | 0 |
| 360 from the four public Polaroid 600, margin of 2 to 32 %, six colours, 800 to 1400 px | 344 | 348 | 5 | 0 |

"Right" is the right type with every corner within 2 mm. The other 12 of the 360 are not sure.

Of 1831 older files with a measurable margin (option off) 13 change, all from an outline 0.3 to 3 mm off to the card. A first version also took a reading of 0.70 from inside
the margin and cut the corners of six photos of a print that lies turned; such a reading now only counts beside an outline that is more than 4 % off its type's proportions.
330 of these files with the option on: 5 change, the same way.

Time: one more reading in the files that change, 16 of them: median 0.19 s -> 0.26 s, longest 0.50 s -> 2.47 s. Others only have their margin measured (about 1 ms). 521 tests.

### 3.66 Stability and speed of U122 to U131 together, cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Before = U121 (`3e19f26`), after = U131 (`3740036`). No code changed for this section.

Stability: 223 odd files (sides from 1 px, 40 000 x 101 px, one colour, noise, gradients, tiny and deep margins, 60 cards on a table, resolution tags of 1 and 65535, truncated and altered
JPEG, PNG, TIFF and WebP files) and 40 photos of the usual kinds, each with the option off and on, under AddressSanitizer and UndefinedBehaviorSanitizer: 526 runs, no finding, no crash, none
stopped by the time limit of 400 s. Files that cannot be read are refused with an error.

Speed, Release, two files at a time:

| Files | Total before | After | Median | Longest |
|---|---|---|---|---|
| 260 of the local files, option off | 198 s | 242 s | 0.50 s -> 0.55 s | 6.0 s -> 7.9 s |
| 110 of them, option on | 124 s | 128 s | 0.94 s -> 0.88 s | 4.1 s -> 4.5 s |

What got slower, option off: pictures without a card. A photo of tiles 0.8 s -> 4.1 s, a picture in an added margin 0.4 s -> 3.1 s: the part inside the margin (U125) and the
search at any angle (U126) are read before the answer "no print". Shape alone does not tell these from cropped cards, so they stay.

Large files, one at a time: three scans of 143 MP 0.6 to 1.8 s as before with the option off, 1.2 to 3.2 s with it on (at most 10 % more). A 20 MP print in an added margin on one side 0.5 s -> 1.0 s, a file of 81 MP with one 1.4 s -> 4.8 s.
Peak memory is the same, but for files with an added margin and the option off (81 MP: 516 -> 641 MB, which is what they need with the option on).

### 3.67 Wrong readings of cropped and small files (#167, U133), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Before = U131 (`3740036`), after = this commit. "Right" means the right type with every corner within 1.5 mm.

| Files | Before | After |
|---|---|---|
| 96 crops of four public Polaroid 600, 64 of them with a print of 7 to 14 mm width pasted into the picture: the small print is the reading, at 0.80 | 13 | 0 |
| 200 made-up photos of an Instax Wide, 1200 x 800, with public pictures, on an uneven ground, the picture about 1 mm lower on the card than in the type table: right at 0.80 | 169 | 196 |
| 200 others, another ground, the picture 0 to 1.8 mm lower: right at 0.80 | 174 | 179 |
| both: the picture taken for an Instax Mini | 23 | 1 |
| both: wrong at 0.80 (another side of the card missed) | 4 | 4 |

Of 290 cropped prints that are sure and fill their file, opposite sides of the picture's box differ by at most 2.5 %, and by at most 10 px where it is more than 2 %: none is doubted by
the new rule.

Older files, against U131: 503 table photos, white cards on cloth, phone photos and pictures without a print, 551 photos with the option on, and 2184 of the 3713 other local files
(934 taken at random, then 1100 of the smaller and 150 of the larger ones of the rest): none reads differently. That was measured with 0.4 mm less in the lower margin tried for the
Instax Wide; with the final number 361 of these files were read again, all the same.

### 3.68 Off-white margins around paper of the same brightness (#131, U134), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Before = U133 (`df17fe7`), after = this commit. Four public Polaroid 600, their paper made 240, 243, 245 and 247 bright, in a margin of 245
on one to four sides, 1000 and 2600 px, PNG and JPEG. "Right" means the right type with every corner within 0.6 mm.

| Files | Right at 0.80, before | After | Wrong at 0.80, before | After |
|---|---|---|---|---|
| 272 without a tag, option off (32 of them without a margin) | 183 | 246 | 28 | 7 |
| 91 of them, option on | 63 | 83 | 10 | 1 |
| 48 with their true tag, margin 1 and 3 %, option off | 36 | 43 | 9 | 2 |

Six of the 7 are 0.7 to 1.1 mm off, one 2.2 mm. The numbers of the first line are from the version before the last two changes, which concern only sure prints that lie turned or have a hint beside them; 68
of the files were read again with the final version, all the same.

Older files: 404 of 18 154 have a side of one value, all of them made by a program. 201 of these: 2 read differently, one better and one by 1 px. 580 others with a measurable margin (380 with the option off,
200 with it on): one differs, by 1 px. An Instax Mini of 30 MP in a white margin of 30 %, option on: an Instax Square 14 mm too short at 0.80 before, right now.

### 3.69 Wrong boxes in photos of prints at an angle or cut by the photo (#144, U136), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Before = U135 (`79e88f3`), after = this commit. The six public phone photos with 10, 22 and 35 % cut off each side, at full size and at
2000 px: 144 files with 104 whole prints and 96 whose picture is cut.

| Files | Before | After |
|---|---|---|
| Option off: boxes below 0.5 | 49 | 31 |
| Option off: boxes of 0.5 or more | 43 | 43 |
| Option on: whole prints found | 104 of 104 | 104 of 104 |
| Option on: prints with a cut picture that get a box | 4 of 96 | 4 of 96 |
| Option on: boxes on no print | 2 | 1 |

Each of the 18 boxes that are gone in the first line had a corner at least 21 % of the card's size away from the nearest print's.

Other files, against U135: 602 local files that held a box below 0.5 (option off): 43 lose such boxes (114, the highest 0.48). 195 made-up table photos and public phone photos: 64 lose
such boxes with the option off (191, the highest 0.48), none changes with it on. 183 further photos with the option on: none changes. No box was added or moved in any of them. (The files with
the option on were read before these things were moved behind the choice of the reading; the nine files that change with it on were read again.) `photo-cut-picture-2304` showed why they
are taken out last: without its hints another reading of it, with one print instead of three, was chosen.

Not covered: a single print cut by a third that fills the photo is read as one whole print with its picture only placed (five files, 0.32 to 0.60), and hints on prints that are
cut but seen nearly straight on (0.13 to 0.23, option off): the search at any angle finds no print there that would speak against them.

### 3.70 Cropped prints with the perspective correction on (#167, U137), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31, option on. Before = U135 (`79e88f3`) or U136 (`67de417`), after = this commit.

| Files | U135 | U136 | After |
|---|---|---|---|
| 60 made-up photos of one small print (1.2 to 5 % of the photo): found | 59 | 54 | 59 |
| of these at 0.80 or more | 40 | 40 | 40 |
| 96 crops of four public Polaroid 600, two thirds with a small card pasted into the picture: | | | |
| only a small box, 0.50 to 0.79 | | 6 | 0 |
| only a small box, below 0.50 | | 8 | 22 |
| only a small box, 0.80 or more | | 19 | 19 |
| the whole file as the print, any type | | 30 | 36 |
| no box | | 33 | 19 |
| 560 made-up Instax Wide on uneven ground: right at 0.80 | | 546 | 547 |
| the same: wrong at 0.80 | | 9 | 8 |

The 19 are pasted cards with their own picture and even margins, as a real small print has them. U136's rule for things below 1.5 % of a photo (§3.69) lost five of the 60 small prints and is gone; of the 192
pictures without a print, four have such a box at 0.45 now, and three are read as one print below 0.5, as with the option off.

195 table and phone photos and 183 other photos with prints: none reads differently. With the option off 195 table and phone photos read as with U136.

### 3.71 Types of small copies (#127, U138), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31, option off. 19 real scans of Polaroid 600 and 57 made-up Instax cards (their pictures, plain paper with grain), whole or with 0.2 to 1.6 mm cropped off every side,
240 to 1000 px on the long side, JPEG, without a tag and with their true one: 2128 files.

| Result | Files, before | After |
|---|---|---|
| right type at 0.80 or more | 1322 | 1322 |
| right type below 0.80 | 783 | 783 |
| wrong type below 0.80, with `film_type_uncertain` | 18 | 22 |
| wrong type below 0.80, without it | 4 | 0 |
| wrong type at 0.80 | 1 | 1 |

All 23 are a Polaroid 600 read as an Instax Square or the other way round. In the last one, a cropped Instax Square at 800 px, picture and margins fit a Polaroid 600 as well. 62 older files with
such a doubted picture: one gets the note, nothing else changes. "After" is counted from the files with a doubted picture, which were read again; the change does not touch the others.

### 3.72 Pale paper in an off-white margin (#131, U139), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Before = U138 (`efe871a`), after = this commit. A margin of 245 on one to four sides, 1 to 30 % wide, files of 500 to 2600 px, JPEG and PNG, no tag, option off.
"Right" means the right type with every corner within 0.5 mm.

| Files | Right at 0.80, before | After | Not right at 0.80, before | After |
|---|---|---|---|---|
| 210 of a public Instax Mini scan whose paper is 1 to 4 levels off the margin | 109 | 193 | 28 | 16 |
| 240 of four public Polaroid 600, paper of 232 to 247 with a rim of 243 to 246 | 161 | 186 | 46 | 22 |
| 272 of §3.68 | 243 | 247 | 14 | 10 |
| 53 of the first line, option on | 19 | 44 | 11 | 9 |

What is sure and not right has the right type and is at most 2.2 mm off. Most of it is a margin of 1 % in a JPEG in which no side has a row of one value, so that the whole file stays the box.
Older files: 201 with a side of one value: 7 read differently, by 1 to 4 px (one box from 819 to 793 px, unsure at 0.52 before and after). 360 with margins of six colours: right at 0.80 328 -> 332. 60 of the Instax Mini in light margins:
3 were 1 mm off or more, none is now; 9 instead of none are 0.5 to 1 mm off.

### 3.73 Scans cropped between their prints (#144, U140), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Before = U139 (`4f8459d`), after = this commit. The public mosaic scan of four prints and three made-up scans of the four public Polaroid 600 (white and black ground),
cropped to 40 to 60 % of their height, width or both, around the gaps: 180 files of up to 2000 px, no tag. No print is whole in any of them.

| | Before | After |
|---|---|---|
| files taken for one print (box over 80 % of the file), option on and off alike | 58 | 0 |
| of these at 0.50 or more | 22 | 0 |

Such a gap is in none of 900 cropped single prints and in 8 of 1100 other files (6 pictures without their print, 2 made-up tables), none of which shows a whole print over the file. 220 older files read again
(160 crops with the option off, 60 files with it on): all the same. The test runs only for a file with an unsure print over most of it.

### 3.74 A small thing in the place of the file, option on (#167, U141), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Before = U140 (`0d5ed03`), after = this commit. The case itself (a cropped scan that is not public) was not reproduced: 212 made-up Instax Square cards of 1200 dpi with
2 to 4.5 mm cropped, 128 of them with a faint small card in the picture, gave a box over the file (204) or none (8) and no small one before the change. The rule rests on the numbers reported for that scan and
on made-up items in the test. It must not cost real prints: 60 photos of one small print (59 found, 40 at 0.80 or more), 72 cut phone photos and 130 older files with the option on read the same as before.

### 3.75 Photos of a table that were read as one print (#144, U142), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Before = U141 (`f9e5c0a`), after = this commit, option off unless said otherwise.
| Set | Before | After |
|---|---|---|
| 192 cuts of the six public phone photos (15 to 50 % off one side, 1200 px): the whole file as one print | 18 (0.32 to 0.70) | 0 |
| 577 older files, 51 of them real cropped prints without a picture found | 4 whole files as one print in photos without any print | 0; no other file differs |
| 161 real cropped prints that are nearest to the limit or have no picture found | | none differs |
| option on: 158 older files (scans, crops, cuts of the phone photos) | 4 whole files as one print (0.32 to 0.60) | 0; no other file differs |
| 72 crops of prints with a patterned frame | | 2 differ: boxes of a wrong type at 0.22 and 0.36 are gone |

Share of the second most even side within 8 levels of its median: real prints 0.66 or more (430 files), photos 0.48 or less (18). A first version also asked this of every unsure print whose picture was found; it lost
14 crops with a patterned frame and was dropped.

### 3.76 Whole prints in cut photos, option on (#144, U143), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Before = U142 (`f6a0495`), after = this commit, the 192 cuts of §3.75 (1200 px, with the corners of the public phone photos).
| | Before | After |
|---|---|---|
| Whole prints found | 86 of 88 | 88 of 88 |
| Boxes of 0.80 on a cut picture | 1 | 0 |

How far two sure prints of one photo are from the sizes of their types on the best common plane: 4596 pairs in 132 photos (made-up tables and the public phone photos with cuts of them) 1.84 mm or less, the pairs
of real prints 0.72 mm or less; the wrong pair 2.93 mm. 288 older files with the option on: 4 differ, each has a print more.

### 3.77 Stability and speed of U133 to U143 together, cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Before = U131 (`3740036`; U132 holds documents only), after = U143 (`8d75ea2`). No code changed for this section.

Stability: the 223 odd files and 40 usual photos of §3.66, and 123 new ones for the rules since then (sides of 58 to 64 px, photos of a table cropped to a film type's shape, margins of one value from 0 to 200 px
beside pale paper, gaps through a file), each with the option off and on, under AddressSanitizer and UndefinedBehaviorSanitizer: 772 runs, no finding, no crash, none stopped by the time limit of 400 s.

Speed, Release, two files at a time:

| Files | Total before | After | Median | Longest |
|---|---|---|---|---|
| 130 of the local files, option off | 104 s | 105 s | 0.46 s -> 0.47 s | 4.3 s -> 4.6 s |
| 55 of them, option on | 62 s | 60 s | 0.89 s -> 0.89 s | 3.1 s -> 3.0 s |
| 81 files of the kinds that the units were about, option off | 76 s | 93 s | 0.58 s -> 0.66 s | 6.3 s -> 7.5 s |
| the same, option on | 90 s | 105 s | 0.74 s -> 0.85 s | 5.3 s -> 5.9 s |

What got slower: files without a sure print on a ground of exactly one value, such as a scan cropped between its prints (0.7 s -> 2.0 s). U135 asks the search at any angle for the notice (0.3 to 0.5 s), U139 reads the inside
of the margin once more (0.5 to 1.0 s).

Large files, one at a time (12 files, scans of 143 MP and phone photos): 0.1 to 2.5 s, at most 0.2 s more. Peak memory is the same: at most 389 MB, and 14 MB more in one phone photo.

### 3.78 Pale prints in an added white margin (#131, U145), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Before = U143 (`8d75ea2`), after = this commit. The pictures are those of four public prints (one of them in the first row). Right = Polaroid 600 with every side within 1 mm.

| Files, option on | Before | After |
|---|---|---|
| 72 made-up pale prints, 104 to 106 mm high, picture 77 to 79 mm wide, margin 4.5 to 5.5 % | 28 Instax Square at 0.80, the top side 4 to 5 mm out in the margin; 39 right (26 at 0.80) | none wrong at 0.80; 63 right (42 at 0.80), 9 Instax Square at 0.70 with the right box |
| 72 with the type's own sizes, margin 5 % | 72 right at 0.80 | 72 |
| 120 scans with their paper made paler (up to 253), margin 3 to 8 % | 89 right at 0.80 | 115 |
| 128 of the same kind, second set | 90 right at 0.80 | 115 |

In the last two rows the outline was mostly the whole file at 0.70 or less; 2 and 5 were 0.80 and more than 1 mm off, now 1 and 4. No reading differs in 225 older files with a margin (75 with the option on, 150
with it off), in 161 other real and made-up prints (off), in 53 photos of prints on a table (on), and in 128 prints whose own white frame looks like an added margin (pale pictures, cropped 0 or 1 mm, on).

### 3.79 Small copies in an added off-white margin (#131, U146), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. Files made from four public prints, their paper as it is or at 238, 243 and 247. Right = Polaroid 600 at 0.80 with every side within 1 mm.

| Files | Before U139 (`efe871a`) | U145 (`a5fbc1f`) | This commit |
|---|---|---|---|
| 128 of 500 px, margin 245: 30 % on all sides, 1 % at the bottom, 1 % at the right and bottom, 3 % at the bottom; option off | 91 | 82 | 97 |
| 128 larger ones in a white margin (second set of §3.78), option on | not measured | 115 | 120 |

More than 1 mm off at 0.80: 7, 13 and 2 of the first 128; 4 and 4 of the second. Older files with a margin, 225 with the option off: 1 differs, and is now right (1.3 mm of an Instax Mini's bottom were cut off).

### 3.80 A real print in an added margin of 1 % (#131, U147), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. 216 files made from `raf-7431-2k`: cropped at the card, or 2 px closer or wider, 500 to 600 px high, an off-white margin of 1 % on one to four sides.

| | Before U142 (`0d5ed03`) | U146 (`b8268c9`) | This commit |
|---|---|---|---|
| Print returned, option off | 216 | 212 | 216 |
| Print returned, option on | 216 | 216 | 216 |
| More than 1 mm off, option on | 15 | 26 | 15 |

A side has paper when 57 % of the strip from 0.6 to 3 % of the shorter side is within 8 levels of its median, or 70 % of the strip from 2.0 to 4.4 %. None of the 192 cut phone photos of §3.75 has two such sides; all 216 files have.
No reading differs in 161 real and made-up prints (option off), 75 files with a margin and 72 crops of prints with a pattern (off and on). The cut phone photos give 88 of 88 whole prints as before.

### 3.81 A turned card in a dark margin, and a wide margin on one side (#131, U148), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. All files are made from `raf-7431-2k`, whose card lies turned by about 0.3°.

| Files | U143 (`8d75ea2`) | U147 (`aa1191d`) | This commit |
|---|---|---|---|
| 84 cropped 6 px inside to 30 px outside the card, dark margin of 2, 5 or 8 % (32 of 255), option off: sure | 84 | 79 | 84 |
| 72 cropped 2 px inside to 8 px outside, white or off-white margin of 15 or 30 % at the top, the bottom or the left, option off: right type and within 1 mm | not measured | 33 | 48 |

The five of the first row had fallen from 1.00 to 0.70 with the right box. In the second row 15 files whose box was the whole file now have the print, at 0.36 or 0.60 as before; none got worse. The other 24 are still wrong: 22 give an unsure box (0.60 at most, 16 of the 24 with a margin of 15 %), 2 give nothing.
No reading differs in 541 older files with the option off: 128 crops at the print's own white frame, 161 real and made-up prints and 252 whole prints. A first version without the condition on the file's shape cut the white frame off 2 of the 128.

### 3.82 The same, with the outline a little out in the margin (#131, U149), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. 96 files from `raf-7431-2k`: the card turned by 0.5 to 0.95°, cropped 2 to 14 px outside it, a dark margin of 5 %, saved twice as JPEG, 1000 and 1400 px, upright and turned by 90°; option off.

| | U143 (`8d75ea2`) | U147 (`aa1191d`) | U148 (`a1edde4`) | This commit |
|---|---|---|---|---|
| 0.80 or more | 96 | 79 | 91 | 96 |
| More than 1 mm off | 3 | 11 | 5 | 3 |

The outline of such a card has corners 2 to 5 px outside the photo it was cropped with, which U148 did not allow. No reading differs from U148 in 161 older files with the option off and 203 with it on; the files of §3.78 with a white margin (120, 128 and 72) give the same counts.

### 3.83 The exact files of the turned card in a dark margin (#131, U150), cloud Linux VM
Machine as in §3.7, measured on 2026-12-31. The eight files are on the branch `testdata/issue-131-dark`: a card turned by about 0.6° whose photo has a ground nearly as dark as the added margin. Only the margin's end further in is measured there, so the conditions of U148 and U149 never applied.

| | U143 (`8d75ea2`) | U149 (`41014ed`) | This commit |
|---|---|---|---|
| Three of 1000 px, margin 2 % (one with a right tag) | 1.00 | 0.70 | 1.00 |
| Four of 1000 and 1400 px, margin 5 % | 0.80 | 0.70 | 0.80 |
| One of 1000 px, margin 8 % | 1.00 | 0.80 | 1.00 |

Now the middle of each side of the outline is compared with the margin's end, not its farthest corner; the conditions of U148 and U149 are gone. The 84 files of §3.81 and the 96 of §3.82 stay as good as before U145, and the white margins of §3.78 (120, 128 and 72 files) give the same counts.
No reading differs from U149 in 161 older files with the option off and 275 with it on.

### 3.84 A narrow strip of a cropped print's own paper (#167, U151), cloud Linux VM
Machine as in §3.7, measured on 2027-01-01. Since U148 an unsure reading of the inside may take the place of an unsure whole file. It did so too for a print cropped at two sides, 11 px of whose own paper (2 % of the file) looked like a margin. The margins of all sides together must now be at least 10 % of the longer side.

| Files | U150 (`ab2f182`) | This commit |
|---|---|---|
| 96 crops of `raf-7431-2k` with a strip of 2.5 or 4 % of the paper set to one value: strip cut off an unsure print | 4 | 0 |
| 72 files of §3.81 with a margin of 15 or 30 % on one side: right | 48 | 48 |
| The eight files of §3.83 and 30 copies of six of them with other tags | | none differs |

The case itself was seen on a Mac with a print that is not public; 1373 other crops made here did not show it.

### 3.85 Small scans on a light ground: types and lost prints (#201, #202, U152), cloud Linux VM
Machine as in §3.7, measured on 2027-01-01, perspective option off, no resolution tag. The scenes of #201 are drawn by the recipe of the Windows laptop (four prints a scan, each turned up to 2.5°, ground 228, white paper 244, some black frames, noise, one JPEG pass).

Since U129 a card found at any angle takes the place of an unsure print, and all prints then get their types from the place of their pictures, one by one. At 900 px a card's margin is 20 px wide, and a drawn Instax Square then looked like a Polaroid 600. `typesOfOneScale` asks first for the types by which prints of different sizes have one resolution.

| Files | build 229.1 (`a63faa1`) | 257 (`16de295`) | This commit |
|---|---|---|---|
| Eight scenes of #201 at 900, 1080, 1440 px, 96 prints: right type | 88 | 84 | 96 |
| of these at 0.80 or more | | 40 | 96 |
| wrong type at 0.80 or more | | 2 | 0 |
| time for the 24 files, four at once | 4 s | 19 s | 9 s |
| 20 random mixes at 900 and 1080 px, 160 prints: right type | 118 | 132 | 141 |
| of these at 0.80 or more | 18 | 56 | 121 |
| wrong type at 0.80 or more | 9 | 10 | 7 |
| time for the 40 files, four at once | 6 s | 37 s | 25 s |
| 324 light `fkfixture` scans at 900 to 1440 px, 1134 prints: right type | 959 | 1084 | 1085 |

The seven that are left are Instax Squares at 1080 px, six in scans with one size of print and one in a scan whose prints of other sizes were not found: in the drawing their margins are those measured on real Polaroid 600 cards (7.4, 6.9 and 20.5 % of the sides), so nothing in the file tells them apart.

The time falls because a file whose prints are all sure is not read again with a higher weak limit (U111). It is still two to four times that of 229.1 for such files: open, with the extra readings of U111 and the card search of U126 and U129.

#202: `photo-cut-picture-2304` had boxes for three of its five prints on 257, and has five again (0.40, 0.70 four times). The second reading of U111 was taken for its three prints more, although it had made one untyped thing of each of the two others. Older sets, 1040 files (cut phone photos, single real prints, prints with a pattern, photos on tables, added margins): 1 differs, a hint of 0.24 on a print of which nothing was shown.

### 3.86 Small light scans: less work for the same result (#201, U153), cloud Linux VM
Machine as in §3.7, measured on 2027-01-01, perspective option off. Before = U152 (§3.85).

| | U152 | This commit |
|---|---|---|
| Drawn mix `spsm`, 900 px, PNG, three readings (instructions, callgrind) | 38.2 G | 32.9 G |
| `fkfixture` scan, 1080 px, JPEG, three readings | 42.1 G | 33.8 G |
| `fkfixture` scan, 900 px, PNG, three readings | 26.0 G | 20.9 G |
| 24 scenes of #201, four at once | 8 s | 6 s |
| 40 random mixes | 23 s | 19 s |
| 324 light `fkfixture` scans | 225 s | 183 s |

1306 files gave the same result as before: the 388 drawn ones of the table, 144 drawn ones on a dark ground (JPEG quality 75) and 774 photos, scans and crops; 72 of these, prints with a pattern, also with the option on.

- **The search for a round picture** (`findCircleByStep`) took 20 to 40 %. The radii it tries are half a cell apart, so the place outside one circle is the place inside a later one: each is now looked at once, and its three channels are read together. Half the work.
- **A file read with a higher weak limit** (U111) had its smoothed copy and the Lab images of both copies made again for every limit. The limit changes none of them: a file of up to 1000 px keeps them (peak of the whole run 63 to 76 MB for one file, 50 to 63 MB for another).

Tried and left out, as they cost right prints: one search for cards at any angle for all three limits (1085 to 1083 right of 1134, a quarter faster); the same only where every print has a card (1083, less than a tenth faster); no third reading where the second did not help (no loss in 830 light files and photos, but 14 of 504 prints on a dark ground at JPEG quality 75).

### 3.87 A census of everyday files: sides in the ground, lost prints, shade (#145, U154), cloud Linux VM
Machine as in §3.7, measured on 2027-01-02, perspective option off. Before = U153 (§3.86). Two sets of 288 files with 696 prints each, made from 19 real Polaroid 600 and from Instax Square and Mini cards that hold their pictures: one to four prints on a white, off-white, dark or grey lid (turned up to 1.5 degrees; 1000, 1600, 2900 px) and on six tables (up to 10 degrees, a small keystone; 1400, 2900 px), JPEG quality 75 to 94. The second set was drawn after the rules were written. Right: the type and all four corners within 3 % of the print's width. Sure: 0.80 or more.

| | U153 | This commit |
|---|---|---|
| Set 1, no tag: right / sure and wrong / lost, of 696 | 595 / 18 / 34 | 645 / 7 / 14 |
| Set 2, no tag | 595 / 29 / 21 | 634 / 6 / 11 |
| The 144 scans of set 1 with a right tag, of 348 | 257 / 8 / 14 | 323 / 2 / 1 |
| A third set from four public prints, no tag, of 260 | 190 / 10 / 30 | 227 / 6 / 7 |
| Its 48 scans with a right tag, of 156 | 71 / 10 / 18 | 125 / 7 / 5 |
| Set 2, four files at once | 124 s | 119 s |
| The 144 tagged scans | 32 s | 49 s |

Older sets: all 372 prints of 48 photos of cards on tables are right; 530 prints of 129 older table photos: sure and wrong 14 to 4, right 113 to 110 (three in two photos taken at an angle); of 934 other photos, scans and crops 5 changed clearly (measured before the strip rule below; with it, two new unsure boxes of 0.6 on prints that the photo cuts are gone again).

- **A side in the ground.** A print's first rectangle was the smallest one around everything the mask joined to it. A patch of the table's grain 5 % of the side long put the whole side out to its far end, 3 to 12 % of the width, and the fit of the edges looks 20 px far: the side stayed there, at up to 1.00. `rectWithoutBumps` leaves out what sticks out of a side that is straight otherwise (at most a quarter of its length, and not both corners: those are the card's own). A side of which less than 60 % is straight stays as it is.
- **A strip at the scan's border.** In the mosaic scan at full size (1200 dpi) the fourth print lies 1 to 4 mm from the border, and the strip of shaded lid between them hangs on it in the mask. Taken off as a bump, it left the side 75 to 88 px (1.7 mm) out at 0.80. `trimBorderBand` takes such strips off: where an area reaches the scan's border and a side of its print lies within 4 mm of it, the rectangle stays whole. One cause is older: where the paper ends 2 mm inside the pass's side, a profile begins at the edge itself, holds the shade for paper and finds a step further out, and two such profiles side by side pushed the measured side out to them. They no longer count where most of the side's profiles agree (`beginsAtTheEdge`, up to 3 mm). Of 48 cuts of that scan around the fourth print (JPEG quality 72 and 80) its right side was more than 0.5 mm out at 0.6 or more in 5 with U153, in 7 after the first commit, and in 2 now (both 0.70, as before). The third print's lower side lies 0.5 mm closer to its paper. In 218 large files, all real scans at full size among them, no print that was found at 0.6 or more before has a side further out by more than 0.3 % of its width.
- **Lost prints.** The search for cards at any angle sees pale prints on a pale lid by their pictures and the shade. It was not asked when a print was found and others were reported as missing, when one unsure print filled the file, and never at a trusted resolution. There a card must have its film type's size within 6 %. Tagged scans that ask it take longer; scans with clear prints do not ask.
- **Shade.** A rise to the lid over half a millimetre or more is shade, but never less than 6 px: 1.5 mm at 100 dpi. Now 3 px.
- **A type from the outline alone** is not sure where another film type has the same shape and no print of the file shows its picture at that resolution.

Tried and left out: an edge search that ends inside the card's frame in small scans (22 to 13 unsure and wrong in the tagged scans, but sure and wrong 2 to 7, and 7 to 19 in set 1).

Left: in cuts of the mosaic scan saved at JPEG quality 76 to 82 the fourth print's lower side lies 1 to 3 mm out in its shade, at 0.80, before and after this commit (the scan itself does not show it). Prints on pale cloth at an angle need the perspective correction (the notice says so); a black card on a dark lid; 1 to 2 mm of shade around some prints in scans of 1000 px.

### 3.88 Sides in the wide shade of a full-size JPEG (#145, U155), cloud Linux VM
Machine as in §3.7, measured on 2027-01-02, perspective option off where nothing else is said. Before = U154 (§3.87). The eight prints of the two public mosaic scans (1200 and 800 dpi) have their paper's corners measured in the scans' pixels; every side of a box is compared with them. Cuts: 96 pieces of both scans saved at JPEG quality 72 to 82. Whole scans: 60 JPEG copies, quality 65 to 95, at full, half and quarter size.

| | U154 | This commit |
|---|---|---|
| 96 cuts: sure (0.80 or more) with a side more than 1 mm out | 55 | 1 |
| The same, 48 cuts, perspective option on | 32 | 0 |
| 96 cuts: wrong type / unsure and more than 1 mm out | 13 / 19 | 13 / 19 |
| Whole scan, 1200 dpi, JPEG quality 65 to 95: furthest side | 3.2 mm | 0.6 mm |
| One cut, 1200 dpi (best of three) | 0.48 s | 0.55 s |
| Whole scan, 1200 dpi, JPEG (best of three) | 0.71 s | 0.77 s |

Everyday files of §3.87 (without and with a tag, 2686 prints in all nine sets): one print less is right (an unsure one on an off-white lid at 403 dpi, one side 1 % of the width further in); 218 full-size scans and crops: one differs, not clearly; 82 of them with the option on and 544 older files: none differs.

- **Cause.** The shade beside a print on the lid is up to 3 mm wide at 1200 dpi and counts as a part of the print in the pass. The side starts at the shade's outer end, and the profiles that measure it reach 2 mm in: their inner end, which stands for the paper, lies in the shade. Some profiles find the paper's edge, the others the shade's own steps, and the side moves out to contain them all. The noise of the JPEG decides which; the TIFF was fine by luck.
- **Change.** Such a side (`lookAgainInsideTheShade`) is measured once more, from 2 mm inside the innermost steps seen to 3.5 mm outside, where the lid is clean. 4 mm is as good, 3 mm is worse. The new line counts only when it is the better measurement.

Left: whole scans saved at 200 to 400 dpi have sides 0.6 to 1.2 mm out (28 of 240 prints more than 1 mm); the line itself lies close to the paper there, and the shade and the containment move it out. One cut at 0.80 still has its lower side 2.2 mm out.

### 3.89 The dark line along the paper: sides at 200 to 400 dpi (#145, U156), cloud Linux VM
Machine as in §3.7, measured on 2027-01-02, perspective option off where nothing else is said. Before = U155 (§3.88), with the same scans and measured corners; everyday files as in §3.87.

| | U155 | This commit |
|---|---|---|
| 60 JPEG copies of the two mosaic scans, 240 prints: a side more than 1 mm out / more than 0.6 mm | 28 / 119 | 0 / 54 |
| The same, perspective option on | 27 / 118 | 0 / 54 |
| Everyday files without a tag, sets 1 and 2: right / sure and wrong, of 1392 | 1279 / 13 | 1286 / 10 |
| The scans with a right tag, of 348 | 323 / 2 | 328 / 2 |
| The set from four public prints, of 260 | 227 / 6 | 229 / 6 |
| 6848 sides of sets 1, 2 and the tagged scans: more than 1 % of the width out | 626 | 513 |
| The same: more than 0.5 % of the width inside the paper | 39 | 39 |

218 full-size scans and crops: six became 1.00 instead of 0.80, none worse; 82 with the option on: four likewise; 544 older files: none differs clearly.

- **Cause.** The fitted line lies within 0.1 to 0.3 mm of the paper, but the side is moved out until every point is inside. A thin dark line lies along the paper on a lighter lid, and most profiles end there. Where it is faint, a profile goes on to the shade 4 to 8 px further out, and 5 % of the points are enough to move the side. On some sides most of the points are such, and the line itself lies in the shade.
- **Change.** `endAtTheDarkLine` asks each point for a dark line just inside it, with a lower threshold than the first search, since the other points say where it has to be. A pencil line on the paper is none: behind it the paper keeps its lightness. The paper's end is taken beside the line, not where the paper begins to darken toward it: a first version without that limit, and without the condition that the points lie close together, moved four sides into the paper.

Left: 54 prints of 240 with a side 0.6 to 1 mm out, mostly at 200 dpi, on sides that the light comes from, which have no dark line. One print in a tagged file is unsure now (0.55 instead of 1.00, box 2 px larger, beside two unsure ones).

### 3.90 One print with a margin: no search for other prints (#145, U157), cloud Linux VM
Machine as in §3.7, measured on 2027-01-02, perspective option off where nothing else is said. 144 small files: 16 single prints with a white margin of 3 to 10 % on one, three or four sides, 1000 and 2000 px, with and without a right tag. Processor time of the command line tool, three files at once, against the state before U154 (§3.87).

| | U156 | This commit |
|---|---|---|
| Median | 1.08 | 1.06 |
| Files that take more than 1.5 times as long | 30 | 2 |
| Slowest | 2.9 | 1.6 |
| All files (249 s before U154) | 319 s | 260 s |
| Largest growth of one file's peak memory | 88 MB | 62 MB |

The results of the 144 files are those of U156. So are those of 218 full-size scans and crops, of 82 files with the option on, and the counts of the everyday files with a tag and of the sets from four public prints.

- **Cause.** Since U154 an unsure print that fills the file starts a search for whole cards at any angle, since prints that touch can be read as one. One print with a margin is read like that first, mostly once per weak limit, so the search ran twice and found nothing.
- **Change.** That search starts only when the print's picture is not where its type has it, and not when `onePictureCoversMost` finds one picture over 45 % of the file, on a copy of at most 400 px. Of 143 searches that U154 added in the everyday files, 129 changed the result; where an unsure print filled the file, all of these had its picture out of place.
- **Tried, worse.** The second condition for every unclear file: one right print on a white lid was lost, because the whole card was taken for a picture.

Left: the files above 1.5 need the search by U154's rule for prints left out or have a picture that is as light as its paper.

## 4. Time targets
Set after the phase-2 baseline; recorded here with the measurement that justified them.
