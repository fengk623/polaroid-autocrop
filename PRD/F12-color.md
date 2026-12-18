# F12 — Colour management

RFC: `rfc/0012-color.md`, ADR-0003, `docs/color-pipeline.md` · Tests: `tests/core/test_color.cpp`

## Rules
- Read the input ICC. *Assign* (tag without changing numbers) and *convert* (change numbers) are separate
  operations in API, UI and logs.
- No ICC: user chooses "assign profile X" or "keep untagged"; nothing is guessed.
- Working space = the scan's own space; frame pixels are never converted by default.
- A graded file in another space is converted once (LittleCMS, relative colorimetric + BPC by default,
  16-bit or float path) into the scan's space before compositing.
- Optional output conversion to a chosen space happens exactly once, at write; UI says frame pixels are then no longer bit-identical.
- 16 → 8 bit only with explicit consent.
- Display: canvas pixels converted from image space to the display profile (macOS: sRGB, the window is
  colour-managed by the OS; Windows: the ICC of the window's monitor, sRGB fallback); updated when the
  window moves to another screen, screens change, or the monitor's ICC changes (FK-011, U025).

## Working color space and untagged scans (U066, owner's decision 2026-12-18)
- Settings ▸ Working color space: Follow the scan (default: no conversion, frame pixels as scanned), sRGB, Display
  P3, Adobe RGB (1998), ProPhoto RGB. A fixed space converts every export (image areas, full prints, final
  outputs) once, when the file is written; the scan is never changed. The right rail's export Color choice
  defaults to "Working color space (…)" and can keep the scan's profile, convert to any of the four, or write no
  profile.
- Settings ▸ No profile: read as: sRGB (default), Display P3, Adobe RGB, ProPhoto RGB, or No profile. An untagged
  RGB scan is read (display, conversions, composites) with that profile and the UI says "Read as sRGB (assumed)";
  each scan can choose its own (right rail, Read colors as; stored as `colorReadAs`). With Keep, the assumed
  profile is written into the output. This replaces "nothing is guessed" for scans, with the owner's consent:
  the assumption is a visible, changeable setting, never silent.
- The display profile is never used to decide a photo's space; it is applied automatically (see Display).
- Warnings in the export plan: converting to a smaller space ("colors outside it are pulled in"); 8-bit ProPhoto
  RGB (banding).

## Acceptance
- A1 Known Lab/RGB values convert correctly between sRGB, Adobe RGB, ProPhoto and a scanner-style profile (ΔE00 < 0.5). (`Color.KnownValuesSrgbToAdobe`, `Color.SrgbToLabWhiteAndBlack`; ProPhoto and a scanner-style profile: not tested yet, planned)
- A2 Assign vs convert produce the documented different results. (`Export.IccPoliciesKeepAssignConvertUntagged`)
- A3 16-bit path keeps 16-bit precision (no 8-bit intermediate). (`Color.IdentityTransformIsExactAt16Bit`, `Color.Sixteen_bit_precision_survives_roundtrip_conversion`)
- A4 Composite with a graded file in another space leaves frame pixels unchanged. (`GradedProfile.*` for how the graded file is read; frame pixels: `Composite.GradedPixelsOnlyInsideTheImageArea` with a graded file in the scan's space — a composite test with a graded file in another space is not built yet, planned)
- A5 (FK-011) MinIsWhite 8/16-bit: Preview and Full show the same brightness. (scenario `miniswhite`, CI)
- A7 (U066) Display P3 known values (`Color.KnownValuesSrgbToDisplayP3`); standard space ids
  (`Color.StandardProfileIds`); an untagged scan exports with its assumed profile, converts from it, and a tagged
  scan ignores it (`Export.UntaggedScanUsesAssumedProfile`); a scan's reading is kept with the project
  (`Project.ColorReadAsRoundTripsAndIsAbsentByDefault`); the working space sets the export's profile and the 8-bit
  ProPhoto note (self-test "F12 U066 …"). Real files in Photoshop / Lightroom: HV.
- A6 (FK-011) Another display profile: the proxy is converted again exactly, Preview and Full agree, the 100 %
  patch and the composite preview are made again, thumbnails follow, a result made for the previous profile is
  never shown, outputs are unchanged. (self-test `runDisplayProfile`; a real second monitor: HV)
