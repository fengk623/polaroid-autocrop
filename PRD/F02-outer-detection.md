# F02 — Outer (paper) detection

RFC: `rfc/0004-detection.md`, `rfc/0002-geometry.md` · Tests: `tests/core/test_detection.cpp`, `fkcli eval`

## Problem
Find every print in a scan and its outermost physical edge — frame, wide bottom border, texture,
ageing, stains, handwriting, paper edge — never just the picture.

## Rules (priority order)
1. Never cut into the paper (hard constraint).
2. Subject to 1, fit the real edge as tightly as possible so the default export contains almost no
   scanner background.
3. When unsure, expand outward; flag low confidence.

## Scope
- Expected count 1–12 (default 4); actual count reported; mismatch is a warning, never forced.
- Mixed film types in one scan (Polaroid 600/SX-70/i-Type, round frame, Instax Mini/Square/Wide, white,
  cream, gold, black and coloured frames).
- Two stages: proxy detection (long side ≈3000 px) then full-resolution refinement of each edge in narrow
  bands read directly from the TIFF.
- Output per print: quad in full-resolution scan coordinates, corner radius (Instax), film-type guess,
  confidence 0–1, reasons, refinement offsets.
- Ordering: reading order (top-left → top-right → bottom-left → bottom-right) with tolerance for tilt; user can reorder.
- Low-contrast case (black frame on black background): low confidence + advice to rescan on a light background.

- #99 (backend test, 2026-12-18): "the whole scan is one print" (`print_fills_scan`) is what every card-sized guess
  falls back to, so it counts for nothing in the scale probe and never ends the search early: an A4 scan of several
  prints is no longer read as one print at 2.7× the resolution. When the best guess rests only on prints in which
  no picture area was found (`inner_prior_fallback`), the full pass at the A4 estimate is run too and the result
  whose prints fit film types better wins (a tie keeps the measured guess).
- #96 (Windows test, 2026-12-18): a candidate whose edge has no contrast at full resolution (`low_contrast`) and in
  which no picture area was found (`inner_prior_fallback`) is dropped: it is an object of a card's size, not a print.
  A print with an invisible frame keeps its box because its picture area is found (`frame_not_visible`).
- #95 (Windows test, 2026-12-18): a resolution tag below 150 dpi, or one that makes the scan longer than
  450 mm (an A3 flatbed), or no tag at all, is not trusted: stage A is tried at scan sizes from a small card
  to A3 (card sizes first when the image has a card's shape; the resolution-independent part is computed once)
  and the size whose prints are found best wins; warning `dpi_untrusted: tagged X, measured Y` /
  `dpi_measured: Y`. Without any such print the A4 estimate stays (`dpi_unknown`).

## Acceptance
- A1 Synthetic corpus (≥ 200 prints, 300–1600 DPI, all film types and frame colours, ±5° tilt, dust,
  scratches, glare, shadows, uneven background): `inner_cut_violations == 0`. (`fkcli eval`, CTest label `eval`, run by every CI core job)
- A2 Same corpus: outward slack median ≤ 3 px and P95 ≤ 8 px at full resolution (threshold fixed after first measurement; see TEST-PLAN.md).
- A3 Count accuracy ≥ 99 % on the corpus; every miscount is flagged in warnings.
- A4 Black-frame-on-black fixture yields confidence < 0.6 and the rescan advice.
- A6 (#95) The same pixels give the same boxes with a true, a 72 dpi and no resolution tag. (`Detection.UntrustedDpiTagGivesTheSameBoxes`)
- A10 (#97) A print photographed on a blurred copy of itself (product shots, patterned or round-frame prints) is found by its sharpness: one print of the right film type, round picture areas in patterned frames included. Scans and photos with sharp detail at their edges are not affected. (`detect_real_samples`, patterned-*)
- A9 (#96/#99, real samples) Scott's single prints cropped to the card and tagged 72 dpi give one print with a film type; his photos without a print give none. (`detect_real_samples`)
- A8 (#99) The 4-print A4 fixture gives the same 4 prints at 300 dpi with a 300, a 72 or no resolution tag. (`detect_untagged_a4`, which also covers two touching Polaroids without a tag)
- A7 (#96) A phone photo of a table with print-sized objects but no print gives no prints and `no_prints_found`, with or without a resolution tag. (`Detection.PhonePhotoWithoutPrintsGetsNoPrints`)
- A5 Detection of a 1600 DPI A4 16-bit scan runs with peak memory < 1 GB. (`PERFORMANCE-BUDGET.md`)
- A6 Real Epson V750 scans: pending human verification (`docs/HUMAN-VERIFICATION.md`).
