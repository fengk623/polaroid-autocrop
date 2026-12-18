# F01 — Import, scan inspection, damaged files

RFC: `rfc/0003-image-io.md`, `rfc/0009-project.md` · Tests: `tests/core/test_tiff_io.cpp`, `tests/core/test_export.cpp` (`Export.SourceFileUntouched`), `tests/core/test_composite.cpp` (`Composite.NeverOverwritesAndSourceUntouched`)

## Problem
Scans are huge, varied TIFFs. The user must be able to bring in one file, many files or a folder, and
see immediately what each file is (size, depth, ICC, DPI, compression) without the app ever writing to it.

## Scope
- Import: file dialog (multi-select), drag and drop, folder (non-recursive by default, recursive option), recent projects.
- Supported: TIFF / BigTIFF; 8- or 16-bit unsigned; RGB, RGBA (alpha preserved, ignored for detection),
  grey (MinIsBlack, MinIsWhite); uncompressed, LZW, Deflate/ZIP (incl. predictor 2), PackBits, JPEG-in-TIFF;
  strips or tiles; contiguous or separate planes; with or without ICC.
- U067 (owner, 2026-12-18): JPEG (.jpg, .jpeg) and PNG (8/16-bit, grey/RGB/RGBA) scans are accepted by the
  same three ways in, recognised by content (`openScan`), decoded whole into memory (counted in the cache
  budget). Phone and flatbed "scans" of patterned-border prints are often JPEG. Graded files (`_EDIT_`,
  `_FINAL_`) in a folder are still not taken as scans.
- U067 (owner's choice, 2026-12-18: "common formats + linear DNG"): WebP (still, 8-bit, ICC and XMP read through
  libwebp's demuxer), HEIC/HEIF through the system decoder (macOS ImageIO; Windows WIC with Microsoft's HEIF and
  HEVC extensions, else a message naming them; other systems: a clear refusal; no HEVC decoder is shipped) and
  Linear DNG (main image also from a SubIFD behind a preview; BlackLevel/WhiteLevel applied; ColorMatrix1 and
  AsShotNeutral become a linear camera profile, Bradford-adapted so the neutral is D50 white). Camera raw
  (mosaic/CFA) DNG, linearization tables and black level patterns are refused with an explanation. Graded files
  still never read a DNG (relinking keeps its explanation).
- Owner, 2026-12-18: a scan where detection found no print shows a yellow warning triangle with "!" on its
  thumbnail in the scan list ("No prints found" / 未识别到相纸 on hover) instead of a toast.
- Rejected with a clear message: palette, CIELab, 32-bit float, 1-bit, CMYK, multi-page TIFF beyond page 1
  (page 1 is used; user is told).
- Integrity check at import: header and IFD readable, strip/tile offsets inside the file, byte counts
  sane, first and last row decode. Damaged files are listed with the reason and skipped; other files continue.
- Files are opened read-only; the app never requests write access to a source file.
- Relocation: if a referenced scan is missing, the user picks a folder; files are matched by name + fingerprint.

## Non-goals
Scanner control; camera raw (mosaic) files; PDF.

## Acceptance
- A1 Importing 8/16-bit RGB and grey TIFFs with each compression above succeeds and shows correct size/depth/ICC/DPI/compression. (`test_tiff_io`)
- A2 BigTIFF imports. (`test_tiff_io (TiffRead.BigTiff)`)
- A3 A truncated TIFF is reported as damaged with a reason and does not stop a batch. (`TiffRead.TruncatedFileIsReportedDamaged`; self-test `runTaskSafety` TS4: a failing job ends as failed and is reported — that the rest of a batch completes is not tested separately, not built)
- A4 Source file SHA-256 is identical before and after import, detection, export, composite and project save. (`Export.SourceFileUntouched`, `Composite.NeverOverwritesAndSourceUntouched`; project save and detection read only — a single end-to-end hash test over every step is not built)
- A5 Unsupported photometrics give an explicit error code, never a crash. (`test_tiff_io (TiffRead.UnsupportedAndMissing)`)
- A6 Paths with Chinese, Japanese, spaces and emoji work on Windows (wide-char API) and macOS. (`test_tiff_io` TiffRead.UnicodePaths)
- A7 (U067) JPEG and PNG scans named in Chinese, Japanese, Traditional Chinese, English and with emoji open by content, any extension case; Import Scans, a drop and Import Folder take them with no error and detection finds as many prints as in the same scan as TIFF. (`OpenScan.PngAndJpegScansWithUnicodeNames`; self-test "F01 U067 …")
- A8 (U067) WebP scans with an ICC profile and XMP open losslessly (`OpenScan.WebpScanWithProfileAndUnicodeName`); HEIC goes through the system decoder or is refused with a reason, never a crash (`OpenScan.HeicGoesThroughTheSystemDecoder`); Linear DNG scans open with levels applied and a camera profile, the app's own Linear DNG round-trips exactly, camera raw DNG is refused (`DngScan.*`); a scan with no print shows the warning triangle (self-test "U067 no prints …").
- A9 (#100) A cut-off or damaged JPEG is refused as damaged (`damaged_file`, "The JPEG file is cut off or damaged"), never opened with a grey part; odd SOS parameters that libjpeg decodes in full (some phone cameras, #103) still open. (`Jpeg.CutOffFileIsRefusedAsDamaged`, `Jpeg.OddSosParametersStillOpen`)
- A10 (#101) A JPEG is shown the way its EXIF Orientation says, as in every photo viewer (all 8 values; pixels match Pillow's `exif_transpose`), and a resolution that is only in EXIF is read. TIFF scans keep their stored pixel order (the Orientation tag of flatbed scans is unreliable). (`Jpeg.ExifOrientationAndResolutionAreApplied`)
- A12 (Scott 2026-12-18) Camera raw files open as scans through LibRaw: Sony ARW/SRF/SR2, Panasonic RW2/RAW, Canon CR2/CR3/CRW, Nikon NEF/NRW, Fujifilm RAF, Sigma X3F (and DNG), Leica RWL/DNG, Olympus/OM ORF, Phase One IIQ and any camera's mosaic DNG. Developed once with the camera's white balance and colour matrix, AHD demosaicing, brightened as LibRaw's default rendering (0.1 % may clip), 16-bit ProPhoto RGB with the profile embedded; file names in any script. A damaged raw is refused as damaged, a file that is no raw as not supported. (`DngScan.CameraMosaicDngIsDeveloped`, `DngScan.CameraRawThatIsNotOneIsRefused`; real cameras checked by hand: Canon 40D sRAW and 5D Mark II CR2, Nikon NEF, Sigma SD9 X3F)
- A11 (#102) A file that is no image at all, with a picture name, is refused as "Not a supported image file" listing the formats, never as "Not a readable TIFF file". (`OpenScan.NonImageFilesAreNotCalledTiff`)
