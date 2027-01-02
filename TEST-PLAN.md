# TEST-PLAN

## 1. Layers
| Layer | Tool | Location | Runs in |
| --- | --- | --- | --- |
| Unit (core) | GoogleTest | `tests/core/` | every CI job (Linux, macOS, Windows) |
| Sanitizers | the core tests built with `-DFK_SANITIZE=ON` (AddressSanitizer + UndefinedBehaviorSanitizer, GCC or Clang): a read or write outside a buffer, a use after free or undefined arithmetic fails the test that hits it; the damaged-file tests try 1500 damaged copies per sample there (`FK_MALFORMED_TRIALS`) instead of 120 | `.github/workflows/ci.yml`, job `sanitizers` | every CI run (Linux) |
| Contract | GoogleTest: compile-time API signatures and enum values, stable names (`ApiContract.*`); JSON via the `Project.*` / `ExportRecords.*` round trips | `tests/core/test_api_contract.cpp` (U027) | every CI job |
| Claims | `tools/check-claims.py`: tests, files, CI jobs and API names the specifications mention exist (or are marked planned) | — | CI docs job |
| C ABI | C11 test | not built (the C ABI is planned, ADR-0007) | every CI job |
| Integration | `fkcli` scripts | `tests/eval_corpus.cmake`, `tests/realeval_fixture.cmake` (CTest) | every CI job |
| Detection eval | `fkfixture` + `fkcli eval` | CTest label `eval` | every CI job (small corpus), nightly (large) |
| UI | `--self-test` (real controllers, injected input, offscreen; scenarios `relink`, `count`, `upright`, `miniswhite`, `memory`, `text`, `freeze`) | `app/src/SelfTest.cpp` (no Qt Quick Test suite is built) | Linux + macOS + Windows CI |
| Compatibility | GoogleTest on files written by earlier releases' own code, and a rollback round trip through the newest one (`Compat.*`, FK-014) | `tests/core/test_compat.cpp`, `tests/data/compat/` (`tools/compat/make-fixtures.sh`) | every CI job |
| Packages | the packages as the user receives them: contents, licences, BUILDINFO, version, on Windows the Visual C++ runtime's DLLs and not its installer (`tools/release/check-package.py`, U085); DMG mounted, app copied and run, upgrade/rollback by replacing it (`tools/release/test-macos-dmg.sh`); ZIP unpacked and run; installer install/upgrade from every published release/rollback/uninstall with the user's data checked (`tools/release/test-windows-install.sh`) | `tools/release/` | `release.yml` on every PR into `main` or a unit branch |
| Feature freeze regression | every entry of `docs/v1/FEATURE-FREEZE.md` mapped to its evidence (`tests/freeze-regression.json`): self-test checks (“FREEZE <ID> …” for those no other section covers), core tests, CI steps or a manual reason; `tools/freeze-regression.py` | `tools/freeze-regression.py` | CI docs job (mapping), after the app self-test on every platform (results) |
| Real windows | manual / computer-use capture | `docs/HUMAN-VERIFICATION.md` | before release |
| Performance | `fkcli perf` | `fkcli perf`, self-test `--scenario memory`, `tools/memory-summary.py` | nightly + before release |

CTest labels in use: `core`, `geometry`, `io`, `color`, `metadata`, `export`, `detection`, `composite`,
`relink`, `project`, `eval` (from `tests/CMakeLists.txt`; `cache`, `jobs`, `contract`, `app` and `perf` labels
are not built — the contract test runs under `core`, the app is tested by its self-test).

## 2. Gates
- While editing module X: `ctest -L X` (plus `contract` if an interface changed).
- Before merging to `main`: `tools/run-tests.sh` (all labels except `perf`) on Linux, and CI on all OSes.
- Bug fix: regression test committed red first (or shown red in the commit message with the command output), then fix.
- Outcomes are counted apart and nothing but a pass counts as a pass (FK-013): `tools/run-tests.sh`
  (`tools/test_report.py`) prints passed / failed / skipped / not started / blocked and exits non-zero on a
  failure, on a test CTest could not start (missing program, missing permission — the review environment's "4 not
  started for lack of permission" would fail here), and on any skip not listed in `tests/allowed-skips.txt`
  (empty by default; an entry whose reason says "blocked:" is reported as blocked, never as passed). The app
  self-test ends with "self-test results: N passed, N failed, N skipped, N known issues (N no longer reproduce),
  N not applicable" and writes the same `summary` into `report.json`.

## 3. Fixtures
- Tiny committed fixtures: none for images (planned: ≤ 64 KB each, hand-made edge cases); tests generate their
  images. Committed text fixtures: `tests/data/compat/` (FK-014) — projects, export records and templates written
  by releases 0.5.0 and 0.6.0-alpha.1 (synthetic content, invented paths, no pixels), regenerated only with
  `tools/compat/make-fixtures.sh`.
- Generated fixtures: `fkfixture` writes into a per-test temp dir; seeds fixed in tests; nothing generated is committed.
- Real scans: optional via `FK_PRIVATE_SCANS_DIR`, read-only; tests that need them are labelled `private`
  and never run in CI.
- Mask operations of detection: `CvMasks.*` keeps the code before U072 (erosion, dilation, component
  labelling, hole filling) as the oracle and requires the faster code to return the same bits, the same
  numbering and the same boundary corners. A change to these operations must keep this test or replace the
  oracle on purpose, with a detection sweep (`tools/qa/detect-report.py`) showing what moved. Since U079
  erosion and dilation work on bits, 64 pixels to a word:
  `CvMasks.ErodeAndDilateAcrossWordBoundariesAreTheEarlierOnes` adds sizes and radii around the word size,
  radii larger than the mask and set pixels of any value.
- The lines read along a print's sides (the search for the picture's edges, U081):
  `Detection.EdgeLinesAreTheOnesOfTheSampleGrid` keeps the earlier code (a grid of all samples) as the oracle
  and requires `detail::edgeLines` to return the same numbers bit for bit, at 12 angles, inside and partly
  outside the image, on all four sides.
- The Lab conversion of the proxy (tone values looked up, bands on the detection threads, U082):
  `Detection.LabOfTheProxyIsTheOneOfEachPixel` keeps the earlier formulas as the oracle and requires
  `detail::toLab` to return the same values bit for bit, for proxies of few and of all different values, an
  sRGB and a linear source, sizes around a band's, on 1 to 8 threads.
- The mask clean-up of a pass (thresholds once in stage A, weak areas filtered by their runs, U083):
  `Detection.ForegroundOfAPassIsTheOneOfTheEarlierSteps` keeps the earlier steps (thresholds in the pass,
  every weak component numbered) as the oracle and requires `detail::thresholdMasks` and
  `detail::foregroundOfPass` to return the same mask pixel for pixel; it counts the pictures in which the
  opening of the strong pixels and the filter decide. `CvMasks.ComponentsHoldingASeedAreKeptAsBefore` does
  the same for `cv::keepComponentsWith` on masks and seeds around 8, 16 and 64 pixels, and
  `Detection.DistanceFromTheBackgroundIsTheOneOfEachPixel` for the distances of stage A on 1 to 8 threads.
- JPEG with libjpeg-turbo's SIMD code (U084): `Jpeg.PixelsAndBytesAreTheSameOnEveryBuild` holds digests taken
  with the library's plain C code: the pixels of one small file per chroma layout (`tests/data/jpeg`: 4:2:0,
  4:2:2, 4:4:0, 4:1:1, restart markers, progressive, grey) and of a real phone picture, and the bytes and
  pixels of five pictures written as the exporter writes them. It must pass on every platform, whichever
  SIMD code the build and the processor have (SSE2, AVX2, NEON, none).
- Refinement reading (a scan held in memory is read from memory, prints of several sizes in one pass, U086):
  `Detection.RefinementWithAResolutionPerPrintIsTheOneOfEachPrintAlone` requires `detail::refineItems` with
  a resolution per print to give each print, bit for bit, the result of a call for that print alone (five
  variants, among them outlines along the edge points);
  `Detection.PrintsOfSeveralSizesShareOnePassUnlessTheSourceHoldsThePicture` counts the passes of
  `detail::refineBySize` over a source (one per size group from memory, one in all from a file) and requires
  the same results both ways; `Detection.RefinementOfAScanHeldInMemoryOpensNoFurtherReader` and
  `ParallelDecode.ASourceHoldingItsWholePictureIsReadByOneWorker` require that a scan in its source's cache
  is read by one worker (`detail::holdsWholePicture`, `detail::siblingReadersOpened`) with the outlines of
  the read with several.
- Prints at an angle on the detection threads (U087):
  `Detection.OutlinesOfAPhotoAreTheSameOnAnyNumberOfThreads` requires `detail::cardOutlines` to give the
  same outlines and pictures, in the same order, on 1, 2, 4 and 8 threads for three real photos, and
  `Detection.PrintsAtAnAngleOnSeveralThreadsGiveTheSameResult` the same prints from `detectPrints` with the
  option on. Both are among the tests CI runs under TSan.
- Round picture areas searched only where needed (U088): `Detection.ACardReadInTwoStepsIsTheCardReadAtOnce`
  requires `detail::readCardStart` followed by `detail::readCardRound` to give what `detail::readCard` gives,
  for six real and made cards seen from each of their four sides and with both steps of the search;
  `Detection.RoundSearchOnlyWhereNeededGivesTheSame` requires the same prints from a photo with the search
  run for every reading as before U088 (`detail::setRoundSearchWhenNeeded(false)`: the earlier code, kept
  as the reference) and with it run only where needed, from `detectPrints` and from `detail::detectTilted`
  alone on photos it makes of a round picture in a patterned frame, and bounds the number of searches.
- Lines of an outline, medians and the order of the refinement's pixels (U089), each against the code
  before the unit, kept in the test word for word: `CvLines.RobustLineFitIsTheEarlierOneBitForBit` (the line
  and the weights of `cv::fitLineRobust` for 0 to 4000 points with up to 80 % of them elsewhere, one point
  40 times, a staircase and a corner), `CvLines.MedianInPlaceIsTheMedian`, `CvLines.CountNearALineEndsOnlyWhenItCannotBeTheMost`
  (`cv::countNearLine` gives the full count whenever that is more than the number to beat, and a point at
  the distance itself does not count), `Detection.TheLineOfASideIsTheOneTheFullCountsGave`
  (`detail::lineThroughMost` for outlines along up to three nearly equal lines). The fifth, of the order of
  the refinement's pixels, went with that list in U090.
- The pixels of the refinement's profile lines (U090): `Detection.TheSamplesOfALineAreTheOnesTheEarlierPassStored`
  (`detail::readSpans` and `detail::samplesOfSpan` against the earlier pass, kept in the test word for word
  with every pixel read by itself: 410 spans inside, across the border of and outside 8-bit and 16-bit RGB
  and grey scans and scans with a linear tone curve, every sample equal bit for bit),
  `Detection.SpansReadByOneReaderOrSeveralAreTheSame` and
  `Detection.RefinementOfALinearScanFindsTheEdgesOfTheEncodedOne` (a dim print stored with a linear tone
  curve is refined as the same picture stored sRGB-encoded, #112).
- The masks of a pass as bits (U091), against the code before U072 on bytes, kept in `test_cv_masks.cpp`
  word for word, for 17 sizes with widths below, at and above a multiple of 64 and eight kinds of mask:
  `CvMasks.BitsAndBytesHoldTheSameMask` (`cv::toBits`, `cv::toMask`, every pixel, no bit set beyond a row's
  end), `CvMasks.OpeningAndClosingOnBitsAreTheEarlierOnes` (13 radii from none to wider than the mask),
  `CvMasks.HolesAreFilledOnBitsAsBefore` (rings closed, open by an edge and open only by a corner),
  `CvMasks.ComponentsHoldingASeedAreKeptOnBitsAsBefore` (also single seed pixels and a seed of another
  size) and `CvMasks.TheStepsOfAPassOnBitsAreTheEarlierOnes` (the whole order of a pass on masks the size
  of a proxy). `Detection.ForegroundOfAPassIsTheOneOfTheEarlierSteps` now hands `detail::foregroundOfPass`
  the bits. `Detection.AFaintPatchWithoutAStrongPixelIsNoPrint` holds what no test held before: a patch of
  a print's size between the weak and the strong threshold is no print (with the weak pixels handed to the
  passes as the strong ones it came back as a third print at 0.20, and the whole suite passed). The lines
  along a print's side, which take one term of a sample's position once a run now, stay under
  `Detection.EdgeLinesAreTheOnesOfTheSampleGrid` (U081).
- The smoothing and the grain measure before a second search (U092), against the code of 3f6d3df, kept in
  the tests word for word: `CvAverages.TwoAveragingsInOnePassAreTheFourEarlierPasses` (`cv::average3x3Twice`
  bit for bit, 10 widths × 10 heights from one pixel on, 1 to 4 values a pixel, values of a proxy, 8-bit
  levels and values of very different sizes and signs, also into the image itself),
  `CvAverages.OneBrightPixelIsSpreadOverFiveByFive` (what the averaging is, without the earlier code),
  `Detection.ASmoothedProxyIsTheEarlierOne` (`detail::smoothed`: the pixels bit for bit, the proxy's other
  fields, its bytes in the memory budget) and `Detection.GrainIsWhatTheMedianOfTheStepsSaid`
  (`detail::grainy`: exactly half of the pairs rough, one more and one fewer, for 1 to 9 pairs; steps at the
  limit and one float beside it; noise from none to strong on sizes whose last row and pixel are and are
  not looked at; nothing to look at).
- The proxy's box sums (U093), against the loop of f9902c0, kept in the test word for word:
  `Proxy.BoxSumsAreTheOnesAddedSampleBySample` (`detail::addRowToBoxSums`: 8 and 16 bits, 1 to 4 channels,
  widths from one pixel on, scales from 1 to beyond the width; the sums keep what they held and nothing is
  written behind them; a 16-bit row of 70 000 white pixels in one proxy pixel) and
  `Proxy.AProxyIsTheOneAddedSampleBySample` (`buildProxy` on a source in memory, bit for bit: the same
  formats, six sizes with scales 1 to 33, one and three readers).
  `ParallelDecode.ProxyMatchesThePreChangeGoldenHash` holds the 16-bit proxy of ce7c157 as before.
- Further readers of a scan decoded whole (U094): `DecodedShare.AFurtherReaderOfADecodedScanReadsItsPixelsWithoutADecodeOrACopy`
  (a 16-bit PNG and a JPEG with a Japanese name: three readers, no decode, no open counted as shared, the
  accounted image memory unchanged; all rows and a part with a wider stride equal the source's; rows beyond
  the end refused; the readers keep the pixels after the source has gone and free them at the end; none for
  a TIFF) and `DecodedShare.TheProxyAndARegionOfADecodedScanAreTheSameFromOneReaderOrSeveral` (`buildProxy`
  of a 16-bit PNG, a JPEG and a grey PNG at four long sides with 1, 2, 3 and 4 workers, and `loadRegion`
  with 1 and 3: bit for bit the one reader's, and as many further readers opened as workers asked for).
- Damaged color profile (#182): `Color.FromIccRefusesDamagedTables`; self-test `scanformats` "#182 a JPEG with a
  damaged color profile is opened once and shown" (import, and opening the saved project again).
- No key acts behind an open question (#184), Detect Again on several scans is one undo step (#185): self-test `source`.
- Which prints and scans a command takes, a scan removed while it is detected, one Undo for several scans, for a removed scan, a scan without prints and the count (#176, #186, #187, #189 to #192), the question about prints not found again for two scans (#193), an export canceled at 13 moments (#194), the corner fields of a turned scan (#196): self-test `chosen`.
- Undo just after a run without a change (#176): self-test `perspective`; Cancel of a new source (#171): `source`;
  recovery beside a running copy (FK-008): the full self-test.
- What lies in the picture of a card cut by the photo (U105, #144):
  `Detection.WhatLiesInThePictureOfACardCutByThePhotoGetsNoBox` reads `phone-wood-3p-a-right22-2500` (the
  public photo of three Polaroid 600 with the right 22 % cut away, 2500 px: the third card's picture is
  cut) with the option on and wants the two whole prints alone, without the "Instax Square" at 0.45 and the
  "Instax Wide" at 0.55 that stood in the cut picture.
  `Detection.APartOfACutPictureInWhichNoPictureIsFoundGetsNoBox` reads `phone-bed-2p-close-right22-1200`
  (two cards on a white cloth, both pictures cut): nothing with the option on, the thing of no film type at
  0.30 as before with it off. `Detection.ThingsWithoutAPictureAndThingsFarTooSmall` asks the two rules
  with made-up items: which things go where no picture was found (not a typed print, the file as one
  thing, a picture without its frame, a reading at an angle, a thing elsewhere), and how many sure prints
  beside it make a thing far too small.
- Sure and wrong results in cut scans (U112, #180): `Detection.ACardTheFileCutsOffIsNoLargerThanItsFilmType` reads
  `mosaic-0001-right8-2000-tag205` with the option on and wants four Polaroid 600, two of them cut; made-up cards ask
  when the type changes. `Detection.AFileWhosePictureIsNoRectangleIsNoSurePrint` reads
  `synthetic-shape-no-rectangle-1000` (a dark shape on white, no print) and allows 0.7 at most.
- One print beside others, and ground beside a print (U113, #180): `Detection.OnePrintInAPartOfTheFileAsksForTheOthers`
  reads `mosaic-0001-right55-1000-q90` and wants both whole prints at 0.80 or more.
  `Detection.TheGroundBesideASurePrintIsNoPartOfItsCard` reads `mosaic-0001-bottom115-1000-q90` with the option on and
  wants the right print's upper edge where the reading without it has it; made-up cards ask when a card is left out.
- Cropped single prints without a resolution (U114, #167): `Detection.ACroppedPrintKeepsItsFilmType` reads
  `synthetic-instax-square-cropped-500` and `synthetic-polaroid-600-cropped-1000` and wants their types at 0.80 or more;
  `synthetic-instax-square-cropped-uneven-500` and `synthetic-polaroid-600-cropped-800` (a square picture of 79 × 79 mm)
  keep theirs below 0.80 (U122);
  `synthetic-polaroid-round-pale-500` stays a round print.
  `Detection.AMarginWiderThanTheTypesSaysAnotherType` asks made-up prints for the margin rule itself.
  `Detection.APictureFoundWithDoubtDoesNotSpeakAgainstItsMargins` (U115) reads `synthetic-instax-square-black-320`, a
  black picture in a black frame, and wants Instax Square below 0.80.
  `Detection.APrintCroppedAtOneSideKeepsItsFilmType` (U117) reads one print of the mosaic scan with 4 mm cropped off its
  top (`mosaic-0001-print-top4-1000-q88`) or its bottom (`mosaic-0001-print-bottom4-1000-q88`) and wants Polaroid 600.
  `Detection.ThePictureOfAPrintCroppedAtTheTopEndsAtThePaper` (U119) reads the same print with 4 and 5 mm cropped off its top
  (`mosaic-0001-print-top5-1000-q88`) and wants the upper side of the picture within 4 px of the edge read off the files.
  `Detection.APaleSkyEndsWhereThePaperBegins` (U123) reads `synthetic-polaroid-600-sky-top4-1000`, whose sky has the paper's
  colour 3 mm below its edge, and wants the picture's upper side within 2.5 px.
  `Detection.PrintsOnOneTableGiveEachOthersSize` (U124) projects made-up cards on a table seen at an angle and wants the size of
  one with the wrong type, of a picture whose card was not seen (and that card within 1 mm), and none for an outline that ends too early
  or beside one print only. `Detection.PhotosOfSeveralPrintsTellTheirFilmTypes` reads `synthetic-table-mixed-1536` (six cards of
  four types; the Instax Square was a Polaroid 600) and `synthetic-table-white-nine-1815` (nine white cards on white; one frame was
  the picture's edge) and wants the right types and nine whole cards.
  `Detection.ThePicturesShapeTellsAPolaroidFromAnInstaxSquare` (U120) asks made-up prints for the rule of the picture's
  shape: 76.8 × 78.9 mm is a Polaroid 600 with three sides cropped too, upright and upside down; a square, a picture wider
  than high and one in margins too wide for a Polaroid give no answer; an Instax Square more than 2 % off a square is at 0.70.
  `Detection.ASquarePictureInCroppedMarginsIsAnInstaxSquares` (U122) asks made-up prints for the rule of the square picture:
  not for a whole Polaroid 600 or an evenly
  cropped one, a picture higher than wide, or a margin wider than an Instax Square's.
- One wrong outline among equal cards (U128, #145): `Detection.EquallyLargePrintsAgreeOnOneFilmType` adds to three Polaroid 600, two of them
  called Instax Squares, a print whose outline is nearly a square, and wants the three as Polaroid 600 (before: three Instax Squares).
- A cropped print's picture (U127, #167): `Detection.ThePictureEndsAtThePaperAlsoWithMarginsOfThreeShades` reads
  `made-top-cropped-shades-1000` (made from a public print without people: 0.4 mm of paper left at the top, a bright line across the
  picture, margins of three shades; before: an Instax Square with the upper side 4.6 mm too low) and wants the picture within 4 px.
  `Detection.APictureOfAnotherShapeThanItsTypesIsNotSure` asks the rule with made-up items.
- Whole cards with the perspective correction off (U126, #115, #116):
  `Detection.AWholeCardSeenStraightOnTakesThePlaceOfAnUnclearReading` reads `made-white-card-on-cloth-1500` (before: the picture alone,
  no type, 0.30) and `made-coloured-card-1600` (before: Instax Square, 0.70) with the option off and on and wants a Polaroid 600 with its
  corners within 10 px. `Detection.ManyCardsOnATableAreFoundWithoutThePerspectiveOption` reads `made-table-12-cards-2000` (before: no
  card) and wants all twelve at 0.80 within 6 px. All three are made from public prints that show no people.
  `Detection.PartsOfPicturesAndHintsPastTheScan` has the rules with made-up items.
- Cards beside clear ones (U129, #115): `Detection.CardsBesideClearOnesAreFoundWithoutThePerspectiveOption` reads three photos of four or six
  cards (`made-table-4-cards-wood-1200`: two were hints of 0.05; `made-table-6-cards-dark-1200`: all were Instax Squares, three at 1.00;
  `made-table-4-cards-red-1200`: one outline lay on the shadow at 0.80) and wants every card as a Polaroid 600 within 6 px and the
  resolution that fits them. Made from public prints that show no people.
  `Detection.ACardShapedRectangleThatFitsNoCardKeepsTheResolutionOpen` holds the other side: things of another size than the sure print stay out.
- Everyday files (U154, #145), made from public prints that show no people, every print with its type and corners within 3 % of its width:
  `Detection.APatchOfTheTableDoesNotMoveAPrintsSide` (`made-table-3-cards-grey-1400`), `Detection.PrintsThatMayBeMissingAreLookedForAsCards`
  (`made-lid-4-squares-1000`: one of four was found), `Detection.PalePrintsInATaggedScanAreLookedForAsCards` (`made-lid-2-prints-tagged-1600`: two
  hints of 0.06), `Detection.AShadeInASmallScanIsNotPartOfThePrint` (`made-lid-3-prints-shade-1000`).
  A print 1 to 4 mm from the border at 1200 dpi: `Detection.AShadedStripAtTheBorderDoesNotMoveThePrintsSide` (two full-size cuts of the mosaic scan,
  `mosaic-0001-beside-the-border-1200dpi` and `-2`; its right side within 0.5 mm of the paper).
  `Detection.AWideShadeIsNotPartOfThePrintInAJpeg` (U155) holds all four sides of the print in the same two cuts between 0.1 mm inside
  and 0.6 mm outside the paper (the lower one lay 2 to 3 mm out in the shade).
  `Detection.AFaintDarkLineAlongThePaperKeepsTheSideAtThePaper` (U156, `mosaic-0001-300dpi`, the whole mosaic scan at 300 dpi) holds the
  16 sides of its four prints between 0.1 mm inside and 0.75 mm outside the paper (up to 1 mm before);
  `Detection.ThePaperEndsAtTheDarkLineBeforeTheShade` holds the rule by itself (shade, pencil line, no line, dark lid, rolled edge).
  `DetectCv.ARectangleWithoutWhatSticksOutOfAStraightSide` and `Detection.CardsThatWereLeftOutAndTypesWithoutAPicture` hold the rules by themselves.
  `Detection.OnePictureThatCoversTheFileAsksForNoOtherPrints` (U157, `polaroid-73-right-margin-1000`) counts the searches in a file with one print and a
  margin; `Detection.OnePictureCoversMostOfThePhoto` holds the rule for one picture, a light one, a small one and four.
- Compositing (`test_composite`): an enlarged graded file is averaged, not picked, in the final output and the preview; a
  changed assumed profile or perspective needs a new preview.
- Self-test `rotation` #203 (a composite view drawn small shows no false pattern) and #204 (the navigator in the views of one print);
  `chosen` #192 also covers Exclude, the boundary commands and the right panel's stars, flags, color and text labels.
- Self-test `perspective` #198 (Detect Again after Correct Perspective), `chosen` #192 and #197 (hidden scans and prints),
  `menukeys` #199 (press through the accessibility interface) and #200 (jobs list, suggested file name).
- Menus and keys (self-test `menukeys`, #195): arrow keys, Up as the first key and single keys change nothing behind an
  open menu; Alt+P opens the Photo menu in both workspaces.
- Saving and finding work again (`test_project`, `test_library`, `test_tiff_malformed`): moved scans are found past a
  folder that cannot be read (needs a user that is not root) and in one search; a failed read is no short text; NaN
  and infinity never make a project unreadable; a lock with values of another kind counts as damaged; a resolution
  that is no number is none.
- Damaged files (`test_tiff_malformed`, `test_geometry`, `test_project`, `test_png_jpeg`): a TIFF row too long for the memory is
  an error and no crash; a part that was never written is an error and not black; corners beyond every scan give no export
  size; a project's scans have no size below zero; a resolution in one direction only or beyond any picture is none,
  and such a picture can be exported to every format.
- XMP packets other programs rewrote (`test_metadata`, `test_png_jpeg`): single quotes, elements, a missing closing quote, and a PNG's packet behind the picture.
- macOS: a HEIC photo with an orientation is turned (`OpenScan.AHeicPhotoIsTurnedAsItsOrientationSays`, skipped where the system writes no HEIC).
- Command line, `cli_allow_8bit`: a 16-bit scan exported as JPEG is refused without `--allow-8bit`, the message names that option, and with it the file is written.
- Prints at an angle with the option off (U135, #115): `Detection.PrintsAtAnAngleAreAnnouncedWithoutThePerspectiveOption` wants `prints_at_an_angle: 3` for a phone
  photo that returns no print (`phone-wood-3p-a-2k`), and nothing with the option on or for a card seen straight on.
  In the app, scenario `text`: `#115 prints at an angle are told with their number and the button that finds them`, in the language of the run, and `no_prints_found` is not shown beside it.
- Wrong hints in photos (U136, #144): `Detection.APhotoOfPrintsAtAnAngleHasNoWrongHints` reads `phone-glass-1p-top22-1000` and `phone-wood-3p-a-top10-1000` (public phone photos, cut
  at the top) and wants no box but the warning with the option off, and the one and three whole prints at 0.80 with it on.
  `photo-cut-picture-2304` keeps its three prints of 0.70 with the option off: the hints go after the reading is chosen.
  `Detection.ASmallThingInAPhotoWithoutAPrintIsNoCard` wants no small box in `photo-kitchen-no-print-1600`, a picture without its print and without people, in which a slip of paper was an Instax Wide of 0.55;
  the whole file as a print stays below 0.5, as without the correction.
- U133's rules with the option on (U137, #167): `Detection.AnUnsureSmallCardAloneIsAHintWithThePerspectiveOption` reads `cropped-polaroid-600-small-card-1646` (a small card pasted into the picture of
  a public print, cropped at the top: the file is the print, below 0.5; it was the small card at 0.55) and `made-one-small-print-2000` (one public print on 1.2 % of a photo: found, below 0.5).
  `Detection.ThePictureOfAnInstaxWideGivesWayToItsCard` has the merge of both searches with made-up items.
- Small copies (U138, #127): `Detection.ASmallCopyWithADoubtedPictureHasAnUncertainType` reads `made-instax-square-cropped-320` (a made-up card with a public picture, cropped on all sides): the right type, or `film_type_uncertain`.
- Prints in cut photos, option on (U143, #144): `Detection.APrintInAPhotoTakenForOnePrintIsFound` (the whole print in `phone-bed-2p-close-bottom35-700`) and
  `Detection.OfTwoPrintsOnATableThatDoNotFitTheSmallerIsInDoubt` (`phone-wood-3p-b-bottom38-1000`: a window in a cut picture was an Instax Mini at 0.80; and made-up cards).
- A photo of a table read as one print (U142, #144): `Detection.APhotoOfATableIsNotOnePrint` reads `phone-bed-2p-close-bottom35-700` and `-q80` (0.70 and 0.55 over the whole file before) and
  `phone-wood-3p-a-bottom15-800` (0.52 before; now the notice for prints at an angle), option off and on; `cropped-polaroid-600-top6-600` (a real print, 6 mm off its top) stays.
- A small thing in the place of the file (U141, #167): `Detection.ASmallThingIsNotLeftInThePlaceOfTheFile`, with made-up items; the scan it was seen on is not public.
- A scan cropped between its prints (U140, #144): `Detection.AScanCroppedBetweenItsPrintsIsNotOnePrint` reads `cut-between-four-prints-1000` (made from four public prints) and `mosaic-0001-between-1000`,
  option off and on: no box over most of the file (0.48 and 0.55 before); a single print cropped at the bottom stays.
- A real print in a thin added margin (U147, #131): `Detection.APrintInAThinAddedMarginIsNoPhotoOfATable` reads `margin-thin-off-white-instax-square-520` (1 % on four sides; not returned before with the option off) and
  `-500` (on three sides; 1 mm off before with the option on), both made from `raf-7431-2k`.
- A narrow strip of a cropped print's own paper (U151, #167): `Detection.ANarrowStripOfAnUnsurePrintsPaperIsNoMargin` reads `cropped-instax-square-washed-top-500` (made from `raf-7431-2k`; the box began 20 px too low before).
- Prints of two sizes on a light ground (U152, #201): `Detection.PrintsOfTwoSizesKeepTheTypesOfOneResolution` reads `made-light-ground-square-mini-900` and `-1080` (drawn by code) and wants every print with its type, sure, within 4 px, and the resolution within 1.5 % (Instax Squares were Polaroid 600 before).
- Prints that the second reading loses (U152, #202): `Detection.APrintThatTheSecondReadingLosesStays` wants a box of a film type, unsure, on all five prints of `photo-cut-picture-2304` (three before).
- A small file read with three weak limits (U153, #201): `Detection.AFileReadWithThreeWeakLimitsKeepsItsColors` counts the Lab images made for `synthetic-instax-square-three-1000-tag86` (two; seven before).
- A card turned further in a dark margin (U149, U150, #131): `Detection.ACardTurnedALittleMoreInADarkMarginStaysSure` reads `margin-dark-instax-square-1009` (made from `raf-7431-2k`) and `-m2-1000` and `-m5-1009` (from `testdata/issue-131-dark`; 0.70 before), option off and on.
- A turned card in a dark margin (U148, #131): `Detection.ACardTurnedALittleInADarkMarginStaysSure` reads `margin-dark-instax-square-1000` (0.70 before), option off and on; `Detection.AWideMarginOnOneSideIsNoPartOfAnUnsurePrint`
  reads `margin-top-white-instax-square-500` and `margin-left-off-white-instax-square-1000` (30 %; the whole file before). All made from `raf-7431-2k`.
- Small copies in an off-white margin (U146, #131): `Detection.ASmallCopyInAnOffWhiteMarginKeepsItsEdge` reads `margin-off-white-polaroid-600-500-bottom` (1 % at the bottom; 1.3 mm of the print's top were cut off
  before) and `-wide` (30 % on all sides; an Instax Square at 0.70 before), made from public prints without people.
- Pale paper in a white margin of 5 % (U145, #131): `Detection.APalePrintInAWhiteMarginEndsWhereItsPaperDoes` reads `margin-white-pale-print-1100` and `-1100-b` (an Instax Square at 0.80 with the option on before) and `-1000` (the whole
  file at 0.80 before), both made from public prints without people; `Detection.AnEvenMarginEndsWhereThePaperBegins` has the side that is as wide as the one across from it.
- Pale paper in such a margin (U139, #131): `Detection.PaperAsPaleAsItsMarginBeginsAtItsOwnSide` reads five files made from public prints without people (`margin-off-white-instax-mini-500`, `-1000`, `-1000-b`:
  paper 1 to 4 levels off the margin, 1.5 to 2.7 mm off before; `margin-off-white-polaroid-600-1300-rim`, `-500-rim`: a pale rim, 1.1 and 1.3 mm off): right type, 0.80, every side within 0.5 mm.
- A margin as bright as the paper (U134, #131): `Detection.AMarginOfOneValueEndsWhereTheGrainBegins` draws paper with a grain in margins of one value (paper darker,
  equal, brighter; no margin, a lid with grain, blown-out white and half a file give none). `Detection.APrintAsBrightAsItsAddedMarginIsFound` reads three files
  made from public prints whose paper was made as bright as the margin (`margin-off-white-polaroid-600-1000`: an Instax Mini at 0.80 before; `-b`: nothing;
  `-c`: the whole file at 0.80, now 0.70 at most), the first two with the option off and on. Not covered: a sure print with a hint beside it (seen on a
  30 MP file only, too large for a sample).
- Wrong readings of cropped and small files (U133, #167): `Detection.ASmallPrintInAPictureIsNotTheReadingOfTheFile` reads a public print, cropped at
  the top and bottom, with a small print pasted into its picture (`cropped-polaroid-600-small-print-1702`; an Instax Mini at 0.80 before).
  `Detection.AnInstaxWideIsFoundAroundItsPicture` reads a made-up Instax Wide with a public picture on an uneven ground
  (`made-instax-wide-uneven-ground-1200`), option off and on. `Detection.PartsOfPicturesAndHintsPastTheScan` and
  `Detection.APictureOfAnotherShapeThanItsTypesIsNotSure` hold the two rules with made-up items.
- A sure print beside its margin (U131, #131): `Detection.ASurePrintEndsWhereItsMarginDoes` reads three files made from public prints
  (`margin-all-polaroid-600-800`: lower side 19 mm off with the option on; `-b`: an Instax Square before; `-c`: a side 4 mm out in the margin),
  option off and on. It also wants the turned outline of `raf-7435-margin-grey-1000`, a photo of a turned print in a margin, to stay.
- A margin on some sides only (U130, #131): the same two tests as below, with a margin at the top and in a corner of the made-up paper (3 levels away is needed), and
  with three files made from the public samples of the next point (`margin-top-polaroid-600-1000`: 30 % at the top, before an Instax Mini
  at 0.55; `margin-corner-polaroid-600-1000`: 8 % on two sides, before an Instax Square at 0.70; `margin-right-instax-mini-1000`: 30 % at
  the right, before a thing of no print's size), option off and on.
- A margin added around a print (U125, #131): `Detection.AnEvenMarginEndsWhereThePaperBegins` makes paper two levels away from a
  margin of 245, with noise, and wants all four widths within 1 px, both answers when one side's paper has the margin's colour, and no
  margin on a file without one or with a ground that changes. `Detection.APrintInAnEvenMarginIsFoundWithoutIt` reads
  `margin-245-polaroid-600-1400` and `margin-245-instax-mini-1400` (public samples of the issue; before: the whole file as an
  Instax Square, and a Polaroid Round) with the option off and on and wants the type at 0.80 and the card within 2 px.
- The whole file taken for a card (U121, #180): `Detection.TheWholeFileAsACardDoesNotMakeAPrintItsPicture` has the boxes of a
  real scan (12 mm of ground around the print, perspective correction on). The sure print is not the picture of the unsure card; it is
  when the card is surer, known to be the whole file or lies inside it, or the print is unsure or has no picture of its own.
- A shade as light as the paper (U116, #180): `Detection.AShadeAsLightAsThePaperIsNoPartOfThePrint` reads
  `mosaic-0001-3300-q90-tag1200` and wants the lower right corner of its lower right print within 1.2 mm of the corner read
  off the picture, and not inside it. `Detection.TheHueSaysWhereAShadeBegins` asks made-up profiles: a grey shade ends the
  paper, also with stray pixels in it; a yellowed edge and a dark lid do not.
- A side that the scan's border cuts (U118, #180): `Detection.ASideTheBorderCutsStaysAtTheBorder` reads
  `mosaic-0001-right10-1000-q90` and `mosaic-0001-left15-1000-q90` and wants that side of the upper cut print at the file's border.
- Small JPEG copies without a resolution (U111, #167): `Detection.SmallJpegCopiesAreReadAgainWithAHigherWeakLimit`
  reads three made-up scans at 1080 and 1440 px, quality 75 (`synthetic-polaroid-round-blue-1080-notag`,
  `synthetic-instax-wide-three-1440-notag`, `synthetic-gold-four-1080-notag`) and wants the prints that were lost or
  mistyped at 0.8 or more, their corners within 8 px. `Detection.AReadingAgainThatLosesAPrintIsNotTaken` keeps all
  five prints of `synthetic-instax-five-2000-notag`, two of them halves of a touching pair.
  `Detection.WhatAReadingAgainMustShowToBeTaken` asks the comparison with made-up items.
- Pale paper on a white lid in a JPEG (U110, #180): `Detection.PalePaperOnAWhiteLidInAJpegOfMiddleQualityIsNoGround`
  reads three cuts of the public mosaic scan (`mosaic-0001-bottom20-1600-q50`, `-bottom25-1200-q70`,
  `-bottom50-2000-q75`) and wants the two whole prints as Polaroid 600 at 0.8 or more, their corners within 6 px of
  those of a copy of quality 95. `Detection.OnePrintOfTheFilesSizeIsNotReadAgainOnASettledGround` counts one
  reading for a made-up Instax Wide with a black margin.
- More things than prints (U109, #188): `Detection.MoreThingsThanPrintsDoNotAskForTheNarrowGround` reads
  `table-50-cards-tag36` (a made-up photo of 50 cards whose pictures are coarse colour fields) and counts three
  readings, one of the file's proxy, one of the smoothed one and one at any angle (U126), without the three of the narrow ground each.
- Half a picture taken for a print, with the option off (U108, #183):
  `Detection.HalfAPictureInAPhotoIsNoPrintWithoutThePerspectiveOption` reads `phone-bed-2p-close-1200` (the public
  photo of two cards on a white cloth) and wants the upper card and the lower card's picture where they were
  measured by hand, both Polaroid 600. `Detection.PartsOfPicturesAndHintsPastTheScan` asks the two rules with
  made-up items (what counts as a half, what stays), and that no hint box of `synthetic-six-black-mini-200dpi`
  reaches outside the file.
- A picture with a corner outside the photo (U107, #144):
  `Detection.ACardWhosePictureHasACornerOutsideThePhotoGetsNoBox` reads `phone-wood-3p-a-left10-1200` and
  `phone-wood-3p-b-left10-1200` (the public photos of three Polaroid 600 with the left 10 % cut away) with the
  option on: only the print at the right, with its picture inside the photo; the lower left one was there at 0.80.
- A picture's edge a fraction of a pixel beyond its margin's window (U106, #180):
  `Detection.APicturesEdgeOnePixelBeyondTheMarginsWindowCounts` reads `mosaic-0001-left65-1000-notag` (two sure
  Instax Squares at 132 dpi before; now two sure Polaroid 600 at 106 dpi) and `mosaic-0001-top35-1000-tag120`
  (the print at the border was 0.70 with its type in doubt since U104). Both are in the samples list too.
  `Detection.TheNextPixelCountsOnlyWhereTheResolutionIsAGuess` asks the condition: no trusted tag, two things or
  more. `Detection.ACutPrintDoesNotKeepTheOthersFromShowingTheirTypeTogether` (U101) now pins its rule with made-up
  prints, for no public file needs it any more, and `Detection.PrintsOfOneScanShowTheirFilmTypeTogether` (U100)
  reads `mosaic-0001-2400-q30-tag247` for a print that is unsure of the others' type.
- A tag below 150 dpi that still says something (U104, #180):
  `Detection.AGuessNearATellingTagGoesBeforeOneAwayFromIt` reads `synthetic-instax-square-three-1000-tag86`
  (three fixture Instax Squares, a 200 dpi scan made 1000 px high, tagged with its true 86 dpi; read at 75 dpi
  as a Polaroid 600 and halves before) and wants the resolution within 8 %, at least two sure Instax Squares
  and no other film type. `Detection.ATellingTagKeepsTheGuessNearIt` reads the Mac round's public cuts with
  their true tag: `mosaic-0001-left65-1000-tag103` (two Instax Squares at 0.80 at 132 dpi before; now 106 dpi
  and two sure Polaroid 600; also in the samples list) and `mosaic-0001-left40-1000-tag103` (106 dpi, the two
  whole Polaroid 600 sure, both cut prints things of no film type);
  `Detection.ACutPrintDoesNotKeepTheOthersFromShowingTheirTypeTogether` (U101) reads
  the same file with the tag taken off (`mosaic-0001-left40-1000-notag`), where the guess at 132 dpi is still
  taken first. `Detection.ATellingTagBetweenTwoGuesses` asks the two functions with made-up numbers (which
  tags count: not 72, 96, a trusted one or one that makes the file no flatbed's size; the guesses of the Mac
  round's cuts in both orders, a guess with one more print, a guess near the tag without a whole print) and
  `Detection.TypesReadFarFromATellingTagAreNotSure` the limit of 0.7 (a file as one print at 297 dpi against
  a tag of 107; prints that the border cuts; not with a sure whole print, within 20 %, or without a tag;
  and in a reading, `synthetic-instax-mini-file-tag110`, a fixture Instax Mini filling its file).
  The original cuts are private and are read by the Mac round.
- One thing of no film type does not ask for the narrow ground (U103):
  `Detection.OneThingOfNoFilmTypeDoesNotAskForTheNarrowGround` reads `mosaic-0001-bottom130-1000-q90` (the
  scan of `mosaic-0001-*` with 130 mm cut off the bottom, 1000 px: every print is cut, the first reading
  shows one thing of no film type, as it does for a private phone photo of one print that the Mac round
  found three times slower since U101) and counts the work: three stage A (one of them at any angle, U126) and 32 guesses of the resolution
  (before: eight and 128), one item of no film type below 0.5 as before. The cuts with several pictures
  alone keep their reserve (`Detection.PicturesAloneAndAFileReadAsOnePrintAskForTheNarrowGround`).
- A side beside the scan's border in a small file (U102, #180):
  `Detection.AProfileCutOffByTheBorderDoesNotMoveASideThatThePassSawInsideTheScan` reads
  `mosaic-0001-left45-1000-q90` and `-left40-1000-q90` (the scan of `mosaic-0001-*` with 45 and 40 mm cut
  off the left, 1000 px, 105 dpi; before: the upper right print at 0.55 with `inner_asymmetric`, its right
  side at the scan's border, 93 mm wide): that print is a Polaroid 600 at 0.8 or more, 88 mm wide to
  2.5 mm, its right side at least 2 mm inside the border. And `mosaic-0001-top10-1000-q90`, whose second
  print the border does cut: its outline still reaches the border. A print that fills its scan keeps its
  outline when snapped (`Detection.SnapKeepsThePrintThatFillsTheScan`, which a first version of the rule
  failed).
- When the narrow ground is asked for, and what counts when its reading is compared (U101, #180):
  `Detection.PicturesAloneAndAFileReadAsOnePrintAskForTheNarrowGround` reads three more cuts of the scan of
  `mosaic-0001-*` without a resolution: `-bottom25-1000-` (before: three things of no film type at
  85.5 dpi), `-left50-1000-` (before: the whole file as one Instax Mini at 295 dpi) and `-left55-1500-q88`
  (one Instax Mini at 443 dpi; it misses no margin, only its picture's size tells); each gives its two whole
  Polaroid 600 at 0.8 or more, at the scan's resolution to 3 %, and nothing that fills the file.
  `Detection.TheHalvesOfASplitPrintAreNoEvidenceForTheirReading` reads `synthetic-wood-ground-wide-150dpi`
  (fixture prints on a dark wood ground; before: an Instax Wide as two Instax Mini at 0.3): two Instax Wide and
  two Polaroid 600 at 0.8 or more, none split.
  `Detection.HalvesOfASplitPrintCountUnlessTheOtherReadingShowsThePrintWhole` asks `detail::evidenceAgainst`
  with made-up readings: halves under one print of the other reading are taken off; under a print that
  covers one of them, beside it, under a split item, a thing of no type, an unseen frame or the whole file
  they count; a print that is no half always counts.
  `Detection.ACutPrintDoesNotKeepTheOthersFromShowingTheirTypeTogether` reads `mosaic-0001-left40-1000-tag103`
  (the Mac round's cut, 40 mm off the left, its tag right; before: Instax Square at 1.00 and 0.80, an Instax
  Mini at 0.60, 132 dpi): every print with a type is a Polaroid 600, two at 0.8 or more, the cut one at 0.7
  at most with `film_type_uncertain`, 106 dpi to 3 %.
  `Detection.ACutPrintWithoutAPictureIsNotSureOfItsType` reads `mosaic-0001-bottom40-5600-q55` (40 mm off
  the bottom; before: the cut print an Instax Square at 0.80): it is at 0.7 at most with
  `film_type_uncertain`, the two whole prints are Polaroid 600 at 0.8 or more. The six samples are also
  cases of `detect_real_samples`.
- Film types that the prints of a scan show together, the narrow ground for a split print, and what the
  readings of a scan share (U100, #180): `Detection.PrintsOfOneScanShowTheirFilmTypeTogether` reads three cuts
  of the scan of `mosaic-0001-*`, scaled to 1000 px, without a resolution (`-bottom5-`, `-right95-` and
  `-top10-1000-q90`): 4, 2 and 4 Polaroid 600 at the scan's resolution to 3 % (before: Instax Square, three of
  them at 1.00, at a resolution 23 to 24 % too high). In `-right95-` the print that does not show the layout by
  itself is at 0.7 with `film_type_uncertain`. `mosaic-0001-1200-q50` and `-3200-q50` keep all four pictures
  found (a reading as the other type still counts when its own prints turn it back), and
  `synthetic-instax-square-black-margin-1800`, one print, stays an Instax Square.
  `Detection.APrintSplitByGuessAsksForTheNarrowGround`: `synthetic-striped-ground-wide-150dpi` gives two
  Polaroid 600 and two Instax Wide at 0.8 or more (before: five items, an Instax Wide as two Instax Mini at
  0.2 and 0.3). `Detection.TheReadingsOfAScanShareItsLabImageAndGround` runs eleven real samples (cut scans,
  pale frames on white, a small file, coarse JPEG colours, a phone photo and a table photo with perspective
  correction, one print that fills its file, the striped ground, a print whose picture was not found) once
  with everything made again for each reading on one thread and once shared on three: the results are equal
  field for field; shared, a file needs three Lab images and six ground models at most, fewer than before in
  six files or more, and the checks at the outlines' scale make fewer stage A's. The six samples are also in
  `detect_real_samples` (`mosaic-0001-left95-1000-q90` is there for the shared stage A of those checks).
- Pale prints beside a dark frame (#181): `Detection.PalePrintsBesideADarkFrameAreFound` writes a black-framed and
  three cream Instax Squares with bright pictures on white ground: four prints at 0.7 or more (before: one).
- Whole prints beside cut-off ones (#180): the samples `mosaic-0001-right-1000-q88`, `-bottom-1200-q88` and
  `-lower-1000-q96` (the scan of `mosaic-0001-*` cut along three sides) give 2, 4 and 2 Polaroid 600; before: no
  print with a type, one Instax Square of the file's size, and no print with a type.
- Single noisy pixels of the ground (#179): `CvMasks.LonePixelsHaveNoSetNeighbour` compares `cv::lonePixels`
  and `cv::countSet` with a count of the eight neighbours, for all sizes of the bit tests at four densities.
  `Detection.NoisyPixelsOfADarkGroundDoNotJoinThePrints` writes three Instax Squares and an Instax Mini on dark
  ground with normally distributed noise (σ 1.6 and 2.6 levels), 300 dpi without a tag: four prints with their
  types at 0.8 or more (before: one print, or a resolution 13 dpi off).
- A resolution that leaves a card-shaped rectangle unexplained (U099, #178):
  `Detection.ACardShapedRectangleThatFitsNoCardKeepsTheResolutionOpen` writes two Instax Squares and an
  Instax Wide on dark ground, 216 × 245 mm at 300 dpi without a tag: the resolution is 300 to 6 dpi and the
  three types are right at 0.8 or more (before: the Instax Wide without a type at 0.4). Then the same prints
  on 216 × 297 mm at 150 dpi, where the first guess of a scan's size is right, with the guesses counted
  (`detail::guessesTaken`): a clean rectangle of an Instax Wide's shape that is no card (65 × 52 mm) makes
  the search take more guesses; the same rectangle as a U (0.6 filled), a clean strip a third off a card's
  shape, and the rectangle cut by the scan's border take exactly as many as the scan without them; the
  prints are right in all five. Last, an Instax Square with two prints of no known format (Instax Wides at
  three quarters of their size): at 0.75 of the resolution those two are Instax Wides and the Instax
  Square is no card; neither resolution explains all three, so the scan stays at its resolution with the
  Instax Square, as before this unit. The same with two blank cards of an Instax Mini's shape at 0.8 of
  its size: at 0.8 of the resolution everything is a card and the score is higher, but no print is sure,
  and the scan stays. 19 of 21 seeded errors turn it red (PERFORMANCE-BUDGET §3.34 lists them); two change
  no result.
- A file that is one print and larger than its card (U098): `Detection.AFileLargerThanItsCardIsNotConfirmedByItsTag`
  writes a crop 1.5 % inside a Polaroid 600 with its true tag, and the whole card with a tag 4 % too high
  (84.6 × 102.9 mm, smaller than the card): the type stays confirmed (0.8 or more, no `film_type_uncertain`).
  The crop with tags 15 % too high and 7 % too low (74 × 90 mm, an Instax Square's shape, and 92 × 112 mm)
  gives 0.7 at most with `film_type_uncertain`; both gave 0.9 before. Then a white Instax mini and a white
  Instax Wide on a white lid: 2 mm of lid on every side stay confirmed, 4 or 5 mm more on the short side
  alone or on the long side alone do not. 17 seeded errors turn it red (the rule returning at once, a
  smaller file counted too, only a smaller file counted, one side enough, either side left out, twice or
  half the tolerance, the size at 300 dpi, the confidence left at 0.8, no reason, the conditions inverted,
  the sides of the card or of the outline not sorted, the width taken twice).
- The refinement of the outlines (U097): `Detection.AnOutlineIsRefinedTheSameWithEveryLineAnalysedTwice`
  refines four scenes the earlier way, kept as a path of its own behind a switch for tests (each side's
  lines found by the earlier filter over all lines, every outer line analysed twice, one print after the
  other), and the new way on three threads and on one: three sizes of prints inside the scan; prints
  with a sliver of ground at the left border, over the top border at an angle and beyond the right border,
  and a whole one with a dark label on an edge; a print that fills the scan; a print with 1.2 mm of
  ground around it and a pale label on an edge. Five variants each (proxy scales 4 and 2, the reach given
  or not, unmeasured sides kept, a locked side, outlines on the edge points). Outlines, offsets and
  statistics are the same bit for bit; as many outer lines are analysed, the earlier way analyses each
  twice, the new way none again inside the scan and in the narrow margin and fewer than a quarter where
  the border cuts prints; the labels cost lines (valid fraction between 0.80 and 0.97, 0.90 and 0.97 in
  the margin); whole prints are contained and their corners within 6 px.
  `Detection.AnOutlineRefinedAloneIsTheOneRefinedWithItsPicture`: the outlines alone, as the tag check
  asks for them, are the ones refined together with the picture areas, with the same offsets and
  statistics, and the picture areas stay untouched (a quad and an ellipse, around the edges and on them).
  Reading a span's part of a band is covered by the tests of U091 (`Detection.SpansReadByOneReaderOrSeveralAreTheSame`,
  `Detection.TheSamplesOfALineAreTheOnesTheEarlierPassStored`), which 13 seeded errors in the new search turn red.
- The serial parts of stage A (U096), each against the earlier code kept word for word:
  `Detection.StageAsMasksAsBitsAreTheBitsOfTheThresholdMasks` (widths around the 64 pixels of a word,
  values at a limit and a float above and below it, limits that no float holds, that lie past the floats
  and that are no number; every bit also against the rule itself, and no bit past the right edge),
  `Detection.StageAsOtsuIsTheOneOfTheCopiedValues` (five kinds of values on eleven sizes, the uncounted
  pixels holding other values, other numbers of bins), `CvFit.ThreeSurfacesAtOnceAreTheThreeFittedAlone`
  (ordinary points, few, one line, one point, the diagonal near and far out: bit for bit) and
  `Detection.TheBackgroundModelIsTheOneFittedFromLists` (calm, uneven and noisy grounds with cards, three
  gates, images too small for a fit; a fitted surface follows a ground of known slope).
  `Detection.PaleCardsAreFoundAtTheScansOwnThreshold` shows that stage A uses Otsu's threshold: two prints
  that differ from the ground by less than its upper limit are found whole.
- The search for one card (U095): `Detection.ABlurIsTheOneMadeLineByLine` keeps the earlier blur loop and
  compares the new one bit for bit (sizes from 1 × 1 to 850 × 1169, six widths from below one pixel to wider
  than the image, three kinds of values, an empty image). `Detection.TheSearchForOneCardLooksOnceAndFindsTheSame`
  runs eight real samples (one print that fills the file, a tag that finds nothing, a page of text, a dark
  margin, a re-photographed print, two prints on a blurred copy of themselves, a phone photo) once with
  every finder looking every time on one thread and once as shipped on three: the results are equal field
  for field, no pass is left out, finders are (the sharp one in two files or more, the bright one in
  three), and the files hold cards of both kinds and cards with several guesses.
- Split search of touching prints: `SplitSearch.*` compares the sweep that detection uses with the earlier
  search kept in the library as its reference (`detail::splitCoarseCutsForTest`); the cuts must be equal bit
  for bit.
- Resolution guesses on several threads (U075): `Detection.GuessBatchesAreTakenInOrderAndEndWhereTheLoopEnds`
  (the batching: results taken in the order of the guesses, the search ends where the plain loop ends) and
  `Detection.GuessesOnSeveralThreadsGiveTheSameResult` (every field equal on 1 and on 2–4 threads). A data
  race does not have to change the boxes, so CI's job "Core sanitizers" also builds the tests that run several
  threads with ThreadSanitizer and runs them (`ParallelDecode.*`, `ParallelFor.*`, `Detection.Guess*`,
  `Detection.ParallelDecodingGivesIdenticalDetection`, `DecodedShare.*`). Locally: configure with
  `-DCMAKE_C_FLAGS=-fsanitize=thread -DCMAKE_CXX_FLAGS=-fsanitize=thread -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread`
  and run `ctest -R 'ParallelDecode\.|ParallelFor\.|Detection\.Guess|Detection\.ParallelDecoding|DecodedShare\.'`
  (3 min). New code that runs on several threads adds its test to that list.
- Camera raw on several threads (#124, U071, U078): `CameraRaw.SamePixelsOnOneThreadAndOnMany` develops an
  X-Trans mosaic DNG of 2 × 5 demosaic tiles on one thread and on four or more: the same bytes, and no sample
  near 0 (a tile left out keeps the mosaic). It uses OpenMP where LibRaw was built with it (Windows, Linux) and
  LibRaw's tile threads where not (macOS; there also `CameraRaw.TileThreads*`: every tile once, a thread number
  never on two threads, the thread count). To run the macOS path on Linux: build the dependencies with
  `-DFK_LIBRAW_THREADS=ON` into another prefix and the core against it. A LibRaw update: the configuration
  stops if the four replaced lines of `xtrans_demosaic.cpp` changed; after adapting them compare the pixels of
  a RAF file between that build and the OpenMP build (§3.14 of PERFORMANCE-BUDGET.md).
- Sources of one whole-file image (U076): `DecodedShare.*` — a second source of an open PNG, JPEG or camera
  raw file takes the first one's pixels (same rows, one copy accounted, nothing kept after the last source), a
  changed file is decoded again, opens at the same time decode once, a failed decode is not shared.
- Damaged files: `TiffMalformed.*` (TIFF) and `ImageMalformed.*` (PNG, JPEG, WebP, Linear DNG, and a mosaic DNG
  read by LibRaw) cut a small valid file at about 60 offsets, damage random bytes of it with a fixed seed and
  put absurd sizes into its header. Each case must end as a picture or an error with a message, without a
  crash and without reserving memory the file cannot fill (#123). The tests write their samples; no damaged
  file is committed.
- Tests copy any input they might touch into `fk::test::TempDir`; settings live in a temp `FK_SETTINGS_DIR`.
- Manual detection sweeps (not in CI; `tools/qa/`, Pillow needed for the two generators):
  `single-print-crops.py` makes 360 pictures of one print cropped to its card (72-dpi JPEG, untagged PNG, four
  crop margins); `scaled-copies.py` makes 72-dpi scaled copies of real pictures; `detect-report.py` runs
  `fkcli detect` on many files, counts the right ones against an index and lists what differs from an earlier
  report (same results before and after a change). Used for #104, #105, #107, #108.

## 4. Detection thresholds (CTest `eval_corpus`, label `eval`; seed-1 corpus of 12 scans, RFC-0016)
| Metric | Threshold | Measured (24-scan corpus, 2026-10-28) |
| --- | --- | --- |
| cuts_on_detected (any confidence) | 0 | 0 |
| missed_visible | 0 | 0 (10 low-visibility prints missed, all with `count_mismatch`) |
| outer slack median / P95 / max (visible) | ≤ 3 px / ≤ 8 px / ≤ 20 px | 1.18 / 1.77 / 8.0 px |
| inner error median / P95 (visible) | ≤ 3 px / ≤ 10 px | 0.08 / 0.45 px |
| count accuracy (scans with only visible prints) | 100 % | 100 % |
| orientation accuracy (visible) | ≥ 99 % | 100 % (film type 100 %) |
| low-confidence recall | ≥ 90 % | 100 % |
| detection time per 300–400 DPI A4 scan (median, 2 cores) | informational | 1.1 s |

Low visibility = frame within ΔE 4 of the background (black on black). Such prints must never be cut when
detected (conservative expansion, flagged); missing them is allowed only with the scan-level count warning.
Thresholds change only in a commit that explains the measured numbers.

## 5. Round-trip thresholds
| Case | Requirement |
| --- | --- |
| Pixel crop, same ICC/depth | bit-identical |
| Straightened (Lanczos-3), unmodified edit re-imported | frame bit-identical; inner region max abs error ≤ 1 LSB at the output depth (no resampling of the edit back: the composite samples the edit at the exact inverse) — measured value recorded |
| Standard size (scaled) | inner PSNR ≥ 45 dB vs. straightened reference |

## 6. Coverage map
`docs/acceptance-matrix.md` maps every PRD acceptance item to its test.
