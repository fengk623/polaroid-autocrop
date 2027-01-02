# Changelog

All notable changes. Versions follow `VERSION`; release notes with measurements and known limits live in
`docs/release-notes/`.

## Unreleased
- Whole pale prints on a white or off-white scanner lid are found more often, also in scans with a correct resolution:
  several were missed, or only their pictures were marked (#145).
- A photo of prints on a table: a patch of the table beside a print no longer moves that side of its box outward, and
  a print is no longer sure of its type when nothing but its outline speaks for it (#145).
- Small scans: the shade around a print on a white lid is no longer taken for part of the print.
- High-resolution scans: a print 1 to 2 mm from the scan's border no longer gets a side that lies out in its shade.
- Scans on a white or off-white lid, above all at 200 to 400 dpi: boxes lie closer to the paper (sides were up to 1 mm out).
- High-resolution scans saved as JPEG: a side of a print no longer lies 1 to 3 mm out in the wide shade beside it.
- Small scans on a light background: an Instax Square beside an Instax Mini is no longer taken for a Polaroid 600, more
  prints are sure, and these files take about half the time (#201).
- A cropped photo of several prints without the perspective correction: whole prints no longer lose their box when the
  file is read a second time (#202).
- A print that lies turned a little in an added dark margin is no longer marked for review for that reason; and an
  unsure small copy with a wide white margin on one side has its box at the print, not around the whole file (#131).
- Small copies of prints with an added off-white margin: the print's own dark edge is no longer cut off, and of two
  possible ends of the margin the one that shows the print more clearly is taken (#131).
- Pale prints with an added white margin: with the perspective correction on, a margin of 5 % could turn a Polaroid 600
  into an Instax Square; and where a side of the paper is as white as the margin, the box could be the whole file
  (#131).
- With the perspective correction on, a whole print is also found in a cropped photo that itself has the shape of an
  instant print, and of two prints on a table whose sizes do not fit together the smaller one is marked for review
  (#144).
- A photo that was cropped to about the shape of an instant print is no longer read as one print over the whole file
  (#144). When it shows prints at an angle, the notice that offers the perspective correction is given instead.
- With the perspective correction on, a small unsure box in the picture of a cropped print no longer takes the place of
  the print (#167).
- A scan of several prints that was cropped between them is no longer taken for one large print (#144).
- Prints with an added off-white margin that is nearly as bright as their paper: the box ends at the paper's side; it
  was 1 to 3 mm off where the picture or a darker middle of the paper lies near that side (#131).
- Photos of prints taken at an angle: boxes that were drawn over several prints, across one, or around a part of a
  print that runs out of the photo are gone when the perspective correction is off (all were marked as unsure).
  With it on, a window or a slip of paper in the picture of a cropped print is no longer taken for the print when the
  file itself looks like one, and small boxes that stand alone are marked as unsure (#144, #167).
- Small copies without a usable resolution: where the picture's box is in doubt, a Polaroid 600 or an Instax Square
  now says that the other type fits almost as well (#127).
- With the perspective correction on, the picture of an Instax Wide is no longer taken for an Instax Mini where the
  whole card was seen, too (#167).
- Photos of prints taken at an angle, with the perspective correction off: the app now says how many such prints
  it has seen and that "Correct perspective" finds them, instead of "No prints found" (#115).
- Languages (F18): Settings ▸ Language now offers 繁體中文 and 日本語 besides 简体中文 and English; System follows
  the system's first UI language (Traditional Chinese and Hong Kong / Taiwan → 繁體中文). The UI font uses the
  chosen language's CJK face. Wording pass of all four languages (US English spelling, no internal errors in
  the UI, reworded Chinese and Japanese).
- Color (F12): a working color space in Settings (Follow the scan, sRGB, Display P3, Adobe RGB, ProPhoto RGB);
  exports are converted to it once, when written. Scans without a profile are read as sRGB by default (shown as
  assumed, changeable in Settings and per scan).
- Import (F01): JPEG, PNG, WebP, HEIC and Linear DNG scans are accepted by Import Scans, drag and drop and
  Import Folder, with file names in any language. HEIC uses the system's decoder (on Windows: Microsoft's HEIF
  Image Extensions). Camera raw DNG is not supported yet.
- Detection (#95): a 72/96 dpi tag (phones, WeChat, many exports) or a missing one no longer decides the
  print size: the resolution is measured from the prints, so the same picture gets the same boxes.
- JPEG scans (#100, #101): a cut-off or damaged JPEG is refused instead of opening with a grey part; EXIF
  Orientation is applied (phone photos stand the right way up) and an EXIF-only resolution is read. Phone
  JPEGs with odd but harmless scan headers still open (#103).
- Damaged files (#123): a JPEG or PNG whose header claims a size the file cannot hold is refused at once, and a
  cut-off JPEG is refused at the first missing data. Before, a 3 kB JPEG with a damaged size field took 17 s
  and 10 GB of memory to refuse.
- A file that is no image at all is "Not a supported image file" instead of "Not a readable TIFF file" (#102).
- Import: camera raw files (Sony, Panasonic, Canon, Nikon, Fujifilm, Sigma, Leica, Olympus/OM, Phase One IIQ
  and mosaic DNG) open as scans through LibRaw 0.22.3 (LGPL-2.1, static; licence texts in `licenses/`),
  developed with the camera's white balance into 16-bit ProPhoto RGB.
- PNG export is several times faster (four prints of a 1200 dpi scan: 41 s → 6 s) and the files are up to 9 %
  smaller; the pixels are the same. 16-bit PNGs of scans that hold 8-bit data (saved as 16 bit by other
  software) are 8–20 % larger than before instead, at a third of the time.
- Detection speed: photos and exports without a usable resolution tag, and scans whose tag finds no certain
  print, are detected faster (a 4 MP PNG without a tag: 6.8 s → 4.6 s; a print cropped in the scanner, with a
  tag: 2.3 s → 1.3 s; a scan whose tag finds nothing certain: 9.2 s → 4.2 s). Pictures without any print and
  scans of touching prints are also faster (a film photo without prints: 3.7 s → 1.6 s). On a PC with three or
  more processor threads the search for the resolution of a file without a usable tag runs on up to three of
  them (a phone photo of one print: 3.1 s → 2.1 s, with about 100 MB more memory during the search). The mask
  clean-up of every guess works on 64 pixels at a time (that photo: 2.0 s → 1.7 s). The search for the
  picture's edges inside a print reads each sample once and in the order of the image's memory (that photo:
  1.5 s → 1.2 s; a print cropped in the scanner: 0.9 s → 0.7 s; 30 MB less memory at the peak). The colour
  conversion before the search looks up the few tone values an 8-bit picture holds and runs on the same
  threads (that photo: 1.1 s → 0.9 s; the cropped print: 0.7 s → 0.5 s). The mask clean-up of a guess no
  longer thresholds the picture again and keeps the faint areas that hold a strong pixel without numbering
  every area (that photo, timed on a slower day of the same machine: 1.1 s → 0.8 s; 17 MB less memory at the
  peak). The boxes are the same as before.
- JPEG speed: JPEG files are read and written with the processor's vector instructions (libjpeg-turbo's own
  SIMD code, which gives the same pixels and the same files as before). A 20 MP phone photo opens in 0.15 s
  instead of 0.24 s, and `fkcli export` of its print as a JPEG, detection included, takes 1.9 s instead of
  2.8 s (measured on Linux).
- Windows download size: the portable ZIP is 36 MB instead of 62 MB and the setup program 26 MB instead of
  50 MB. Both carried the installer of the Visual C++ runtime, which nothing ran; the runtime's files that
  the app needs are in the package as before.
- Camera raw, PNG, JPEG, WebP and HEIC scans: a job that opens a scan which is open already (snapping an
  edge, the composite preview, a new detection or an export while the scan is shown at 100 %) takes the
  decoded picture that is in memory instead of decoding the file again (a 26 MP camera raw file: 4 s each
  time) and holding a second copy.
- Camera raw (#124): files open about three times faster on a four-core PC (a 26 MP Fujifilm RAF: 12 s → 4 s),
  with the same pixels: LibRaw now uses all cores on Windows and Linux. On macOS, where the compiler has no
  OpenMP, the step that takes nearly all of the time for Fujifilm X-Trans files runs on up to eight cores
  (the same code measured on Linux: 12 s → 4 s on four cores, same pixels; not yet measured on a Mac).
- Detection (#98): a print cropped in the scanner whose scan has exactly one card's size at its tagged DPI keeps
  that DPI; the dark part of the picture no longer rescales it and becomes a small "Instax Mini".
- Detection (#107): a round picture's inner-circle guess on a single print no longer beats the whole-scan print.
- Canvas: the resize arrow follows the edge on screen (top and bottom edges show an up-down arrow; tilted
  prints the diagonal ones). The navigator can be collapsed to a button and floated anywhere on the canvas
  (title bar buttons, drag, or right-click); its state is remembered.
- Problem reports: a rolling log (warnings, errors, freezes of the window over 8 s, session start and end), a
  crash record (signal, unhandled exception or std::terminate, with a stack where the system offers one) and
  a session lock that tells the next start that the app did not close normally. Help ▸ Problem Report shows
  version, system, the last crash and the log's last lines to copy; after an abnormal end a notice offers it.
  Files live in <app data>/logs (with FK_SETTINGS_DIR, inside that folder).
- Review: the "Reviewed" box sits under Confidence on the right rail; the filmstrip menu marks or unmarks
  every selected print at once. About names LibRaw and libwebp (#113).
- Confidence: a single print cropped by the scanner (the scan is one card's size at a trusted DPI tag) is
  "High" (90 %) instead of "Check recommended" (80 %); re-photographed prints and scans without a usable DPI
  still ask for a check.
- Detection (#115): a photo of one print (camera or phone re-photograph on a desk, laptop or cloth) is found by
  its bright frame when the background is neither plain nor blurred; between two film types of the same card
  shape (Instax Square and Polaroid 600) the one whose picture area is found wins. `fkcli detect --dpi D`.
- Detection (#110): a scan made smaller in an editor that kept its scanner's DPI tag is read at its measured
  scale when the tag gives nothing sure, or only "the whole scan is one print" (then one quick A4/Letter guess).
- Detection (#122): the #98 guard applies to a tagged DPI only, so a single print with a thin margin is no longer
  split into two Instax Mini.
- Recovery dialog closes when its last entry is discarded (#117). Error messages keep a library's own text
  (JSON parser, libtiff) out of the UI and in the log; the backup hint is translated (#114). The project name
  is no longer cut to "Untitl…" at 150 % (#120).
- Detection (#112): a scan with a linear tone curve (Linear DNG, linear TIFF) is measured as if gamma-encoded,
  so it gets the same boxes and confidence as the same picture in a TIFF.
- Self-test: runs in English unless its settings name a language (#111); FK-011 prints every condition
  (#118). Japanese: a shorter "export with real frame" button for the 280 px rail (#109).
- Snap to edges repeats its search from its own result (at most 3 passes) until no corner moves more than half
  a pixel, so a corner pulled into the paper snaps to the same edge as the detected one (#119, #121).
  A side that snapping cannot measure (no edge found, e.g. in a dark shadow band) now stays where it is;
  before, each pass pushed it out by about 3 px (#119). With the detected outline known and the box still
  on that print, snapping also searches from the detected sides: an edge found near the detected side wins
  over one the user's side stopped on inside the paper, a side the user put on the true edge of a too-large
  detection stays, a box moved onto another print snaps to that print, and a side with no edge anywhere goes back
  to the detected side when it lies within 2 mm inside it (a side placed by hand further in stays) (#119,
  #128).
  On a print that lies at about 45° the sides of the box, of the detected outline and of the two searches
  are matched as sides of the print, not by corner number; before, snapping there could give a box hundreds
  of pixels off, or ignore the detected outline (#129).
- Detection (#127): one print with a little background in a file without a usable resolution is typed by
  the card it fits best (card shape and picture size), not by which card size is tried first: an Instax
  Square is no longer reported as a Polaroid 600 at the wrong resolution.
  A resolution tag near one of the candidates decides between them (a Polaroid scanned at 1200 dpi is not an
  Instax Square at 1538); when two film types fit about equally, the print is marked "check" with the reason
  "another film type fits almost as well" instead of being reported with full confidence (#127).
- Detection (#131): an Instax Square shown with a dark margin and no resolution tag is no longer boxed as
  the whole file: a film type whose picture area was found where the type has it now goes before one that
  only matches the card's shape (Scott's 0109 at 2, 5 and 8 % margins; marked "check" while Polaroid 600 fits
  the card's shape almost as well).
- Detection (#131): one print shown with a wide even margin (5-8 %) whose frame is only a little darker than
  the margin, such as a white card on white, is found inside the margin instead of being taken as the whole
  file; its box is marked "check" (low frame contrast).
- Refinement (#131): a few edge profiles cut by the scan border that end on printed lettering ("INSTAX") no
  longer push a side out to the border; an Instax Mini with a 2 % margin was boxed 18 px too high.
- Detection (#137): a first box a few % too large no longer settles resolution and film type (a colour Polaroid
  600 on a dark margin read as Instax Wide or Instax Square at any tag). When the refined single card has the
  shape of one card size and not of the type chosen, the pass at the resolution that card implies is run
  without rescaling and kept when it finds that card with as much confidence.
- Detection (#136): a black-frame Instax Wide whose picture is as dark as its frame is no longer typed Polaroid
  Round: frame-coloured picture corners count as a round picture area only when the picture's middle differs
  from the frame, or no other card fits clearly better (all 24 black Instax Wide test crops typed right).
  A black Polaroid 600 and Polaroid Round, which have the same card, are told apart by the shape, square or round,
  that separates the colours of picture and frame better (all 24 black Polaroid 600 test crops typed right, 5 before; no Round lost).
- Detection (#132): a black-frame print on a dark margin at a true tag is again boxed by its card's outline
  (as before d3d34b2) and not taken as the whole file or as one print of another card at a measured scale:
  the outline at the tag goes first when it is at least as sure as the single measured print.
- Detection (#134, #135): only a card the tag found with some confidence (not a 0.1-0.2 guess boxed outside the
  file) keeps the measured reading out, and a sliver of 1-4 px at the scanner's edge is no wide margin (a
  print filling the file had a side refined 217 px past it).
- Detection (#131): the wide-margin search also finds a white card whose frame is only 2-4 ΔE below a white
  margin, also when the file with its margin has a card's shape, and at a trusted tag where the card inside
  matches as it is (Windows white-margin set: 14 → 29 of 60 right; margins within 1-3 levels of the frame
  stay unsolved).
- Detection (#132): a single print in a margin, in a file whose resolution tag is right, keeps the card the
  tag found: "the whole file is one print" at a measured scale no longer replaces it, and a white card on
  white is looked for by its outline first (since #110 such files were boxed as the whole file).
- Detection (#133): a four-print scan tagged at twice its resolution is four prints again; the wide-margin
  search of #131 runs only at a measured resolution.
- Detection (#130): a picture of one print with a small margin whose file tags a resolution 4-5 % too high is
  no longer cut into two Instax Mini: in a card-sized scan the print itself may still correct the scale; only
  a smaller part of the picture may not (#98).
- Full-print and final exports keep the last print's scan open while the next print of the same scan opens,
  so a camera raw, PNG, JPEG, WebP or HEIC scan is decoded once for all its prints (U076).
- Problem reports (#125): "the last session did not end normally" no longer follows --version, --help, a bad
  option, a self-test or a second window; only a window that actually ran tracks its end (session.lock now
  holds the owner's process, so a running FrameKeeper is not taken for a crash).
- Self-test U036 A22 (#121): with macOS "Keyboard navigation" off, Tab reaching no buttons is the system's
  choice and no longer fails the check.
- Error messages (#114): a library's message that holds "; " itself no longer shows its tail ("last read: …",
  "expected string literal") in the UI; it goes to the log. Self-test FK-011 (#118): an untagged scan's proxy
  for another monitor may differ from the expectation by a rounding level.
- Japanese right rail (#109): the Geometry choice "切り抜きのみ" is now "切り抜き", so the row fits the 280 px
  rail (the shorter export button alone did not).
- Detection (#107): a Polaroid cropped to its card is no longer taken for an Instax Square or for part of its
  picture: the scale probe also tries each card at exactly the scan's size, and that guess wins over a single
  weaker print inside it whose picture area or edge was not found (a whole card with a margin keeps its own
  outline, #108).
- Detection (#97): prints with patterned frames shown on a blurred background (product shots, like the
  friend's samples) are found by their sharpness, outline snapped to the print's own edge rather than its drop
  shadow; round picture areas inside striped frames are found by their colour step.
- Release (#106): the macOS universal build compiles libwebp once per architecture and joins the slices with
  lipo; built for both at once, libwebp turned SSE2 off and the SDK's math.h failed on x86_64.
- Detection on real samples (#96, #99): single prints cropped to the card and tagged 72 dpi (WeChat, phone
  exports) are found again with their film type; photos without a print (trees, rooms, the sea) no longer get
  made-up low-confidence prints, so they show the "No prints found" triangle.
- Detection (#99): a scan of several prints without a resolution tag (WebP, PNG, phone exports) or tagged 72 dpi
  is no longer read as one print that fills the scan.
- Detection (#105): prints that touch each other are split the same way on Windows, macOS and Linux.
- Detection (#104): a scan whose prints touch each other is detected in about 3 s instead of up to 40 s; the
  results are the same.
- Detection (#96): photos without prints (a table, a book, a screen) no longer get fake low-confidence prints, so
  they show the "No prints found" triangle.
- A scan with no print found shows a yellow warning triangle on its thumbnail ("No prints found" on hover)
  instead of a toast.
- Photos of prints: **Correct perspective** (left rail ▸ Detection, and the menu) finds prints photographed at an
  angle, also several in one photo, and exports them with their true proportions, as if photographed from
  straight above. Settings ▸ "Correct perspective automatically" does so for every detection; it is off by
  default, and off means the same results as before. Each such print has its own check box in the right rail. A
  card that runs out of the photo gets only its image area boxed.
- With perspective correction on, the outline of a bent print (held in the hand, on an uneven surface) has its
  corners on the paper; they were up to 55 px beside it in a 12 MP photo (#150).
- With perspective correction on, more prints whose paper runs out of the photo but whose picture is complete are
  found (#154), and fewer cut-off pictures pass for a sure print of another film type (#144).
- With perspective correction on, a card that the photo's border cuts through its picture no longer leaves a box
  on something inside that picture: a window pane as an Instax Square at 0.45, a small "Instax Wide" at 0.55, or
  the dark half of the picture as a thing without a film type (#144).
- With perspective correction on, many small prints in one photo are found (#142): of 30 to 50 prints on a table in
  a 12 MP photo about nine in ten, before about four in ten. A print less than 290 px long is marked as having an
  uncertain film type, and so is a slightly longer one among them.
- With perspective correction on, a part of a print that was not found is no longer returned as a small print of its
  own on a straight scan (#142).
- PNG export works for photos with a few bytes behind their colour profile, as many phones write them; it stopped with
  "Incorrect data in iCCP" (#156). A damaged profile is left out, and the report says so (#160).
- Reduce glare changes a picture without a reflection about half as much as before (#157). It cannot tell a light sky
  from a weak reflection: compare before exporting.
- Reflections can be marked in the Edit panel (Mark reflections, RFC-0019): Reduce glare then works only there and
  takes away more than when it looks for them itself, also when the mark is larger than the reflection; a light subject
  under it keeps most of its own light. The export says when a marked place has no reflection (#157), and when a
  damaged color profile was left out of a PNG (#160). A strength slider
  decides how much of the haze found there goes; bright streaks stay. `fkcli export --glare-at` and
  `--glare-strength`, and `notes` in its report.
- With perspective correction on, prints on a flatbed scan whose resolution tag is a few percent off are no longer
  marked as having an uncertain film type (#158).
- A single print inside an even white margin is no longer boxed as the whole file when dark ground shows beside it, also
  when it is slightly tilted, nor (then unsure) with a black frame around a dark picture; without a usable resolution a
  Polaroid 600 is told from an Instax Square by where its picture sits (#131).
- Several Polaroid 600 prints in a file without a usable resolution are no longer called Instax Square: where the pictures
  sit decides, for all prints of the file together (#145). A print on a pale ground is no longer cut into two Instax Mini
  because the resolution was guessed a few percent too high.
- With perspective correction on, the half of a print that runs out of the photo is no longer boxed as an unsure Instax
  Mini (#144).
- With perspective correction on, a sheet of paper with text is no longer a sure print (#166).
- Small copies of a scan that kept the scanner's resolution tag show their prints again, and fewer prints are missed in
  files of up to 1000 px (#167).
- Small files with grain or sensor noise: when a print is unsure or none is found, the search runs again on smoothed
  pixels. Clearly visible prints were missed or boxed wrongly.
- Prints with a pale frame on white were lost in some JPEG copies of a scan: the JPEG's coarse colours made the frames
  count as ground (#138). Where the ground can be read in two ways and a print is unsure, both are tried (#170).
- JPEG copies of a scan of Polaroid 600 prints are no longer typed Instax Square: the choice also knows the margins
  measured on real prints (#167).
- 150 dpi JPEG scans keep their right resolution tag, and a print whose picture was not found is no longer a
  sure Polaroid 600 or Instax Wide, whose cards have the same size (#168).
- macOS: the FrameKeeper menu (About, Settings, Services, Hide, Quit) follows the language of the app (#169).
- The arrow keys move a focused slider instead of stepping to the next print; Home and End go to its ends.
- Library: several files can be selected in the scans view (Ctrl/⌘ or Shift + click, Select All), so the photo source
  of many files is set at once (#161). The Edit panel's source controls act on the files of all selected prints (#162),
  and files that differ say so instead of showing one file's values (#163).
- Choosing a file's photo source replaces prints that were only detected without asking about each file; it still asks
  when prints that are not found again carry anything of yours.
- Opening a library right after closing a project no longer asks about jobs that were already canceled (#165).
- A photo of a card with a grey or dark margin around it gives the card, not the whole file (#131).
- Snap Outer to Edges leaves the box where it is when the print fills the scan; its corners went outside the file,
  further with every snap (#140).
- A scan of four prints whose resolution tag is 2 to 2.7 times too high gives four prints, not one big one (#138).
- Detection of 16-bit scans at 300 dpi saved with compression (32 to 128 MB of pixels) is a third faster
  (0.89 s → 0.58 s for an A4 scan of three prints): the last step read the file a second time although the
  scan was in memory. A large TIFF photo of prints of several sizes is read once instead of once per size
  when perspective correction is on. The results are the same.
- Perspective correction finds the prints of a phone photo about a third faster (three prints in a 12 MP
  photo: 2.5 s → 1.7 s; 50 prints: 2.8 s → 1.7 s): the search for outlines and the reading of each print use
  all processor cores. The results are the same.
- With perspective correction on, a photo of many small prints is read faster (50 prints in a 12 MP photo:
  5.4 s → 3.8 s): the search for a round picture area in a patterned frame runs only for the reading of a
  print that is taken. The results are the same.
- With perspective correction on, prints are found faster again (three prints in a 12 MP photo: 1.9 s →
  1.7 s; 42 small prints: 3.5 s → 2.6 s): the straight lines of each outline are found with less work, and
  the pixels read for the exact edges are put in order by counting. The results are the same.
- With perspective correction on, a large flatbed scan needs less memory (four prints at 1200 dpi: 539 MB → 451 MB
  at the peak, and 5.7 s → 4.9 s): the last step kept 44 bytes for every pixel it reads along the edges of every outline it tries,
  and keeps 6 now. The results are the same.
- Files that are tried at several resolutions, or searched a second time because they are grainy, are searched
  faster (two such scans: 1.28 s → 1.07 s and 1.37 s → 1.24 s; a phone photo: 1.75 s → 1.57 s): the masks of a
  search stay packed, 64 pixels to a word, through all of its steps, and the lines read along a print's sides
  take less work a sample. The results are the same.
- A file that is searched a second time on smoothed pixels gets them faster (two such scans: 1.04 s → 0.86 s
  and 0.94 s → 0.77 s; a phone photo: 1.42 s → 1.15 s): the smoothing reads the picture once, row by row,
  where it went over it four times, twice down the columns. The results are the same.
- Opening a large scan or photo is a little faster (a 9692 × 11680 scan: 1.48 s → 1.40 s; a 20-megapixel JPEG: 0.98 s → 0.94 s): the small copy of the picture that the search
  works on is summed in whole numbers, without a division for every pixel. The results are the same.
- Opening a large JPEG, PNG, WebP, HEIC or camera raw file is a little faster (a 20-megapixel JPEG: opening it and making that copy takes 0.22 s → 0.19 s): the small copy of the
  picture that the search works on is made by several threads, as it already was for a compressed TIFF. The
  results are the same.
- A scan whose embedded color profile is damaged opens (read as sRGB) instead of staying on "Opening…" for ever (#182).
- Undo that comes just as a Detect Again ends without a change no longer takes back the step before (#176); Cancel in
  "Some prints were not found again" also takes the new photo source back (#171).
- Unsaved work of another FrameKeeper window that still runs is no longer offered for recovery.
- Keys such as Ctrl+Z, Ctrl+Y or G no longer act behind an open question or dialog on Windows (#184).
- Detect Again and Correct Perspective in the Print menu and the left rail take all selected scans, as the
  photo source does, and are one undo step for all of them (#185). All Scans is one undo step too.
- One Undo takes back everything a detection of several scans changed, also when the open scan is one it left
  as it was, and whatever was answered to "Some prints were not found again" (#187).
- A quick second Undo right after one that stopped a detection no longer takes back the step before (#176).
- A scan removed while it is detected comes back with Undo and is detected; it stayed on "Detecting…".
- "Some prints were not found again" names the scan its answer is for; when the result of another scan came
  while the question was open, it could name that one (#193).
- A canceled export tells what is on the disk: a print that was stopped is not counted as failed, and a cancel
  that comes after the last file is no cancel any more (#194). The message says how many prints were not exported.
- On a scan turned by 90°, 180° or 270°, the corner fields name and place the corners as they are on the screen;
  they followed the file (#196).
- Chinese and Japanese messages of several sentences have no space after the full stop.
- Screen readers get the name of each print and scan in the library grid.
- Undo (Ctrl+Z) also brings back a scan removed from the project, not only the button in the message (#189).
- Detect Again on a scan where no print had been found can be undone (#190).
- Counting prints automatically, and the number of prints per scan, are set for all selected scans and can be
  undone (#191).
- Library, scans view: while a filter hides every scan, Export, Detect Again and the others act on none; they took
  the scan that was current before (#192).
- Correct Perspective can be used again after its run was cancelled in the Jobs list (#186).
- Export, Exclude, Reviewed and Reset act on all selected prints, or all prints of the selected scans, and not
  on prints that a filter hides; a right click in the filmstrip keeps the selection. Applying a mask to other
  prints is one undo step.
- A changed "Read as" counts also while the scan is still being opened or detected.
- Export: a scan's infrared channel is left out, with a note, instead of being taken for transparency; round
  prints with transparency have their corners cut out; the resolution of a print turned by 90° is written the
  right way round when it differs between width and height; a canceled export leaves no file behind.
- Saving: a color profile or file whose name is no valid text no longer keeps a project from being saved, and a
  full disk no longer costs the earlier backup copy.
- Relink: a graded file with a very long version number in its name is skipped instead of stopping the search.
- Detection speed (#188): a photo with very many small things and a resolution that is far too low (50 cards on a
  table, tagged 96 dpi) is read about five times faster again (6.7 s → 1.2 s), with the same result.
- Detection (#180): with perspective correction on, a Polaroid 600 that the scan cuts off by a few millimetres is no longer
  called an Instax Square, and a scan of several pale prints is no longer taken for one print with a high confidence.
- Detection (#180): in a scan of pale prints with one side cut off, a second whole print is no longer missed; with
  perspective correction on, the box of a print near the scan's border no longer reaches out to that border.
- Detection (#167): an Instax Square with a few millimetres cropped off is far less often called a Polaroid 600 (and the
  other way round) when the file has no resolution, as after a messenger or a crop in an editor.
- Detection (#167): small JPEG copies of scans, as chat apps send them, keep their prints: clearly visible prints were
  missing or got the wrong film type at 900 to 2000 pixels.
- Detection (#180): in a scan with a side cut off that was saved as a JPEG of middle or low quality, whole prints
  with pale frames on the scanner's white lid could be missing or have no film type. They are found again.
- Detection (#183): with Correct Perspective off, the dark half of a picture could come out as a small print of
  its own (an Instax Mini in a Polaroid 600). When the whole print lies straight on, it is found instead. The
  box that marks a picture whose frame cannot be seen no longer reaches outside the scan.
- Correct Perspective (#144): a print whose picture runs out of the photo by a corner no longer gets a box, as
  other prints with a cut picture.
- Detection (#180): in a small scan without a usable resolution whose border cuts off a print, two whole
  Polaroid 600 could come out as Instax Square, marked sure: at the right resolution the picture's edge of the
  print at the border lay a fraction of a pixel beyond the range in which it was looked for.
- Detection (#180): a small copy of a scan that carries its true resolution below 150 dpi (a preview
  program divides the resolution when it makes a scan smaller) could still be measured a quarter off, and
  its Polaroid 600 prints came out as Instax Square or Instax Mini. Such a resolution, any but the 72 and 96
  that phones and exports write, now counts when the measurement has to choose between two readings, and a
  result far from it that rests on no whole print is marked for a check instead of being sure.
- Detection (#180): in a small scan (about 100 dpi, a file of 1000 pixels) a whole print lying a few
  millimetres from the scan's border could get the side next to that border pushed out to it: the outline
  came out 5 mm too wide, and the print at 0.55 with "picture off-center". The side now stays where it was
  measured.
- Detection (#180): in a scan without a usable resolution whose prints have pale frames on a pale ground, the
  whole file could come out as one print, or the pictures without their frames as things of no film type, at a
  resolution a quarter off. Such a scan is now read once more with the ground taken narrowly. And a print
  that had been split in two by guess no longer speaks against a reading that shows it whole: an Instax Wide
  or a Polaroid given as two Instax Mini comes out whole in more scans.
- Detection (#180): a print cut off by the scan's border could keep the whole prints beside it from getting
  their film type right: in a scan of Polaroid 600 with 40 mm cut off its left side, also with the right
  resolution in the file, the two whole prints came out as Instax Square at 1.00 and 0.80. Such a cut print,
  whose picture cannot be found, no longer counts when the prints of a scan show their type together, and it
  is itself never surer than 0.70 of a type ("film type uncertain"): a Polaroid 600 cut to an Instax Square's
  size had been given as one at 0.80.
- Detection (#180): Polaroid 600 prints in a scan without a usable resolution, with a side cut off, could come
  out as Instax Square, some of them "accepted automatically": real cards have a smaller picture than the
  published one, and no single print showed clearly where its picture sits. The prints of one scan now decide
  their film type together. A real four-print scan cut every 5 mm along each side (192 files): 11 prints
  with the wrong type at 0.80 or more became none, and no print got worse.
- Detection: an Instax Wide with a pale picture on a patterned ground is no longer split into two Instax Mini
  (five prints in 600 made-up scans).
- Detection is faster for scans that are read more than once (something left out, an unsure print): the
  color conversion and the model of the ground are made once a scan. A noisy four-print scan needs 14 %
  fewer instructions, a phone photo with perspective correction 9 % fewer; results and peak memory are the same.
- Detection (#167): a Polaroid 600 scan or photo with a few millimetres cropped off its top or bottom, without a
  resolution, is less often taken for an Instax Square.
- Detection (#145), with perspective correction on: in a photo of several prints, the prints whose film type is known give the
  size of the others. An Instax Square beside Polaroid 600 is no longer taken for one of them, or the other way round, and a
  white print on a white cloth of which only the picture was found gets its whole frame, marked for a look.
- Detection (#115, #145): in a photo of several prints on a table, prints that were only hinted at beside clear ones are now found without perspective correction, and prints that all got the wrong film type get the right one.
- Detection (#115): a photo of prints taken at an angle now says how many it holds when perspective correction is off, instead of only "no prints found".
- Detection (#131): an added off-white or grey margin is recognized also when the print's paper is just as bright; the whole file was the print before.
- Detection (#167): a photo of an Instax Wide is no longer taken for an Instax Mini the size of its image, something small in the image of a
  cropped print is no longer taken for the print, and a cropped print whose image box is not a rectangle is marked for a look.
- Detection (#131): a print in an added margin whose outline was sure but a few millimeters off now ends where the margin does.
- Detection (#131): a white or grey margin that was added on one, two or three sides of a scanned print is no longer part of the print; it was recognized on all four sides only.
- Detection (#145): in a photo of many equal prints, one badly seen print no longer gives all the others a wrong film type.
- Detection (#167): a cropped print whose image box does not have the shape of its film type's image is marked for a look
  instead of counted as sure, and the box more often ends at the paper when the margins are unevenly lit.
- Detection (#115, #116): with perspective correction off, a white print on a pale cloth, a print with a colored border and
  photos of many prints on a table are found where before only a picture, a wrong film type or nothing was. A photo in which
  nothing clear is found takes up to about twice as long.
- Detection (#131): a scan of one print with a white or pale margin added around it gets the print's own outline and film
  type, also where the paper is hardly told from the margin. Before, the whole file was often taken for the print, or the
  print was marked for a look.
- Detection (#167): the shape of the picture now helps to tell a Polaroid 600 (a little higher than wide) from an Instax
  Square (a square). Cropped Polaroid 600 without a resolution get the right type more often, and far fewer of them are
  marked for a look. An Instax Square whose picture is not a square is always marked for a look.
- Detection (#167): a cropped Instax Square without a resolution is less often called a Polaroid 600. A square picture in
  margins that are not a whole print's gives the type as which its sides are cropped more alike, marked for a look.
- Detection (#167): with a few millimetres cropped off, the picture's box also finds the edge of a pale sky that has nearly the
  paper's colour.
- Detection (#167): the picture's box of a print with a few millimetres cropped off one side goes up to the paper that is
  left there. Before, its side was often 2 to 5 mm inside the picture, and the print could be taken for another film type.
- Detection (#180): with perspective correction on, a whole print inside a scan of nearly a card's shape is no longer given
  up for a box around the whole file.
- Detection (#180): where the border of a scan cuts a print, that side of the box stays at the border. In some files it
  was slanted and cut up to 3.6 mm into the paper.
- Detection (#180): the box of a pale print no longer takes in a shade that is as light as the paper. Beside the
  border of a scan one side was up to 2 mm outside the print.
- Detection (#181): prints with a white or cream frame and a bright picture are found on a white ground also when
  a print with a dark frame lies in the same scan.
- Detection (#180): whole prints with pale frames on a pale ground are found again when the scan's border cuts
  through the prints beside them. For some cuts all prints were lost although the resolution was right.
- Detection (#179): on a dark, slightly noisy ground a scan without a resolution tag lost most of its prints:
  single noisy pixels joined them to one area, and no resolution gave a card. Of 30 made-up scans of four
  prints on such a ground (noise 1.5 to 4.3 levels of 255) all prints are found in 28 instead of 16.
- Detection (#178): in a scan without a usable resolution tag, a resolution that makes some prints sure no
  longer ends the measurement at once when a clean rectangle with a card's shape fits no card at it: a
  resolution that fits that rectangle too, with every print sure, is looked for and taken. A scan 245 mm
  long with two Instax Squares and an Instax Wide was read at 240 dpi instead of 300: the Instax Squares
  became Polaroid 600 (one of them "accepted automatically") and the Instax Wide lost its type. All three
  are right now, and such a scan takes 1.0 s instead of 3.2 s. Found with scans in which a print is cut
  off by the scan's border, which is what gave the scan that length. Where no resolution fits everything,
  the result is the one from before.
- Detection: a file that is one print and whose resolution tag is used as it is counts as confirmed by that
  tag ("accepted automatically", 0.90) only when the file is not larger than that card by more than the
  3.4 to 3.6 mm that detection allows a card. A larger file with no margin found in it holds something that
  is not the card, so its outline lies outside the card: it is marked "check recommended" (0.70,
  `film_type_uncertain`). A crop inside a Polaroid 600 with a tag 15 % too high is 74 × 90 mm, an Instax
  Square's shape but 2 and 5 mm larger than one, and was a sure Instax Square. Of the 20 sure wrong film
  types in the 1440 crops with tags from 10 % too low to 15 % too high, 9 are now marked; so are 57 crops
  with the right type whose file is as much larger than its card (50 with a tag 5 or 7 % too low, 7 with a
  margin that is not seen). A file smaller than its card, a print cropped inside its frame, stays as it
  was, and so do the 105 real scans.
- A scan of several prints is found a little faster (two scans of six prints: 0.77 s → 0.71 s and
  0.35 s → 0.31 s; four prints scanned at 1200 dpi: 1.31 s → 1.24 s): putting the outlines on the edges of
  the prints at full resolution takes a third of the time it took. An edge is looked at once instead of
  twice, the prints are done at the same time, and the check of a scan's resolution tag no longer refines
  the picture areas it does not look at. The results are the same.
- Detection is a little faster again (a scan without a print in it: 1.56 s → 1.42 s; a scan whose
  resolution has to be measured: 0.84 s → 0.76 s; a 12-megapixel phone photo: 1.78 s → 1.67 s): the first
  step, which tells the ground from what lies on it, no longer writes its two masks and a list of values
  that it only read once. The results are the same.
- Detection needs less memory at its peak (a 20-megapixel scan of one print: 310 MB → 280 MB; a 12-megapixel phone photo: 239 MB → 221 MB): a pass of the search no longer keeps a table of
  its areas that nothing read. A file that is one print on a ground of its own is found a little faster
  (a print photographed with a camera: 0.70 s → 0.65 s; a print in a dark margin: 0.84 s → 0.74 s): the search for a single card smooths its copy of the picture in the order of the image's
  memory, does not repeat a look that found nothing, and tries the possible sizes of the card at the same
  time. The results are the same.

## 1.0.0-rc.2 — F17 pro polish: a quieter, keyboard-first, faster interface, and the bugs found on the way
- Design (PRD/F17, spec docs/design/pro-polish-spec.md): theme tokens v2 with contrast checks; the workspace switch
  and one activity indicator always on screen; collapsible rail sections (solo, expand all, remembered);
  scrubbable number fields with double-click reset; icon-drawn stars, flags and colour labels, Shift + key = apply
  and next, an on-image HUD; one library bar with a `\` filter row and a size slider; empty states with a way out;
  the library single view as a loupe (Z / Space / I / chevrons) with a filmstrip under it; image surround choice;
  the new library grid cell (four states, the current ring with a gap, status badges, label bar and tint);
  platform-order dialog buttons; home page keys; Tab / Shift+Tab hide the panels.
- Speed (cloud Linux VM, PERFORMANCE-BUDGET.md §3.2–3.4): SHA-256 3.88 → 0.74 s for 954 MB; straightened export
  46.9 → 25.9 s, same pixels; canvas drag frame 58.6 → 8.1 ms at 2×; a 1000-scan library opens in 418 ms instead
  of 2525 ms; no thumbnail read on the UI thread; a mask change re-blends the composite preview in ≈ 0.21 s instead
  of 1.2–1.4 s, same pixels.
- Bugs: 94 rows in docs/v1/BUGLOG.md (10 high, 42 medium, 34 low, 8 other), 80 fixed, each with a check that failed
  first.
- Compatibility: rc.1 projects, libraries and lock files open unchanged; rc.2's files read back in rc.1
  (docs/v1/COMPAT-rc1.md). Notes: docs/release-notes/v1.0.0-rc.2.md.

## 1.0.0-rc.1 — release candidate: all 26 items in one version
- No code change from 0.8.0-alpha.5. The owner asked (2026-12-08) for all PRs in one version before the real-machine
  acceptance: #34 and #35 are merged into `main` and this version is published as a GitHub pre-release, so the test
  packages come from the Releases page instead of a PR's workflow artifacts.
- Notes: docs/release-notes/v1.0.0-rc.1.md (what changed since the last public release, v0.6.0-alpha.1).
- Chinese wording made consistent (translations only): "project" is 工程 everywhere (the menus said 项目 while the
  library's buttons and the user guide said 工程: 新建工程, 打开工程…, 关闭工程, …); the export geometry option is 拉正
  (was 拉直, while its description and the export notes said 拉正); the right panel's relink tab is 回导 (was 导回,
  while its button says 回导到这张相片…). Found while writing the owner's button-by-button acceptance guide.

## 0.8.0-alpha.5 — fix: quitting while thumbnails load no longer hangs
- Thumbnails that QML loads in the background (library home page, grid, single view) were read on the UI thread with
  a blocking call. At quit the UI thread waits for QML's image loader thread inside the engine's destructor, so a
  request in flight at that moment never returned and FrameKeeper hung (macOS CI on PR #34: 83 minutes after the
  self-test passed, until the job timed out). Requests are now queued and waited for in 50 ms steps, and give up
  once the app is quitting; the engine's provider is told to stop before the engine is destroyed.
- Test: self-test check "U020 a thumbnail request from the image loader thread gets the thumbnail, and gives up
  when the app quits" — failed before the fix (still waiting 3005 ms after stop), passes after it (10 ms). Notes:
  docs/release-notes/v0.8.0-alpha.5.md.

## 0.8.0-alpha.4 — U021 part 2: the two workspaces divide the work (UX-06)
- Edit Photos edits: its left rail keeps the name of what is open, Save and importing scans, and "Libraries…" goes
  back; opening projects moved to the Library workspace ("Open Project…", "New Project" in its Manage section).
  A project opened or created there opens in Edit Photos. Every command is still in the File menu.
- Switching workspaces is a change of view: zoom, position, selection, unsaved changes and running jobs stay.
- With U018–U020 all 26 items of the v1.0 requirements are built and verified automatically
  (`docs/v1/COMPLETION.md`); real-machine acceptance (HV-01…HV-10) is next.
- Tests: three "U021 …" self-test checks (the A1 flow from a new library to an edited print and back; state kept
  across workspaces; management in the Library workspace). Notes: docs/release-notes/v0.8.0-alpha.4.md.

## 0.8.0-alpha.3 — U020: inside a library — grid and single view, sorting, filters, ratings and labels (UX-05)
- Entering a library shows its prints; "All Libraries" goes back to the home page. A grid (only the cells on screen
  exist and ask for thumbnails) or one print at a time (E, ← / →); lists of prints and of scans with their counts;
  double-click a scan for its prints; the library's folders on the left (references), Import / Export at the bottom.
- Sort by capture time, added order, edit time and count, rating, pick, text and colour label, file name, pixel
  size, extension, file type, aspect ratio or manual order, either way; values missing last in both directions,
  equal values in their order; the sort of each list is kept in the library. Filter by rating, pick, colour, text.
- Ratings (0–5), colour labels (6–9), pick / reject / unflag (P / X / U), text labels on the right; manual order from
  the cell's menu; all kept in the catalog.
- Information: file name, library, copyright, author, capture time (only the file's EXIF capture time — the scan
  date is shown apart as "Scanned"), pixel size, file size, DPI; unknown values say "Unknown"; with the privacy
  preset that removes identity, the author is marked as not written to exports.
- A library opens without decoding its scans: thumbnails are kept in its cache, named by what they show; only the
  selected scan is read. Edits in Edit Photos record the print's edit time and count. Double-click a print to edit
  it; G returns to the grid with the same print selected.
- Tests: `LibraryView.*` (5), ten "U020 …" self-test checks with real clicks and keys. Notes:
  docs/release-notes/v0.8.0-alpha.3.md.

## 0.8.0-alpha.2 — U019: the Library workspace and its home page (UX-05)
- Two workspaces at the top left, where "Project" was: **Library** and **Edit Photos** (keys G and D). A fresh start
  opens the Library; the last workspace is remembered. Editing keys (V, H, O, I, 1–4, Z, X, arrows, Shift tap) act
  only in Edit Photos.
- Home page: one card per library opened before — cover (the cover print's thumbnail, kept in the library's cache
  when it is saved), name, scan and print counts (recorded in `library.json` at each save, so a card never reads
  the catalog), last opened and modified; marks for open, read-only, in use elsewhere and missing. New, Open, Import
  project; double-click enters (Edit Photos until the library grid of U020); Rename (the name only — the folder
  keeps its name; refused while another instance writes the library), Show in Finder / Explorer, Remove from List
  (the folder stays).
- Tests: `Library.TheHomePageReadsCountsAndTimesWithoutTheCatalog`, `Library.RenamingKeepsTheFolderAndWaitsFor…`;
  seven "U019 …" self-test checks with real mouse clicks and keys; the home page in the FK-009 text checks. Notes:
  docs/release-notes/v0.8.0-alpha.2.md.

## 0.8.0-alpha.1 — U018: libraries — storage, history, restore, two instances, old projects imported as a copy (UX-05)
- RFC-0018 accepted by the owner (2026-11-12, Q1–Q4 as proposed). A library is a normal folder
  `<Name>.fklibrary/`: `catalog.fkproj` (the same project format), `library.json` (name, cover, folders, sort),
  `catalog.fkproj.bak`, an hourly history in `backups/` (ten kept), a `library.lock` while an app writes it, and a
  deletable `cache/`. Scans and graded files stay where they are.
- File menu: New Library… (Documents unless another folder is chosen), Open Library…, Import Project into New
  Library… — all through the unsaved-changes question. A library folder dropped on the window opens it.
- Import of an old project is a copy: checked first (damaged, later version, name taken, disk space, missing
  scans counted), written into a temporary folder, read back and compared, then moved into place; any failure
  leaves nothing; the project file and its `.bak` are only read and still open. Exports keep relinking.
- A second FrameKeeper opens a library read-only and says which computer and user have it; a lock not renewed for
  3 minutes (or left by an ended process on the same computer) is taken over only after asking; a library taken
  over elsewhere turns read-only here (Save As keeps the work as a project file).
- A damaged catalog is restored from the most recently saved readable copy (`.bak` or `backups/`) after asking; the
  damaged file is kept. A damaged `library.json` falls back to its `.bak` or is rebuilt from the catalog.
- Prints and scans carry library data (rating, pick, colour and text labels, manual order, added date) — written
  only when set; earlier versions keep it. Projects now write relative paths with `/` (Windows paths of earlier
  versions still resolve on every system).
- Recovery snapshots of a library are keyed by the library and reopen it.
- Tests: `Library.*` 22 (core), `ApiContract` (library API), self-test ten "U018 …" checks (also `--scenario
  library`). Notes: docs/release-notes/v0.8.0-alpha.1.md.

## Owner decisions of 2026-11-12 (no version change; released with the next version)
- Licence: GPL-3.0-only (`LICENSE` is the FSF text; README, About, the Windows file properties and `licenses/`
  say so; ADR-0011). Versions up to 0.7.0-alpha.16 were MIT; copies obtained under MIT keep it.
- Graded Linear DNGs stay not read back (confirmed); the message now names every format that is:
  "export a 16-bit TIFF, or a JPEG or PNG, from the editor and use that" (`TiffRead.LinearDngIsRefusedWithGuidance`
  red first, then green).
- Code signing and notarisation: at the final release.
- RFC-0018 (libraries) questions Q1–Q4 answered as proposed; the library is built from U018 on.

## 0.7.0-alpha.16 — U029: user guide completed, 26-item summary, full regression of the existing features (UX-12)
- Full regression of the feature freeze list: every one of its 81 entries is mapped to its evidence
  (`tests/freeze-regression.json`) and `tools/freeze-regression.py` checks, in CI, that the mapping is complete and
  that the mapped self-test checks passed on each platform. 28 entries had no automated check at all; a new self-test
  section (`--scenario freeze`, checks named "FREEZE <ID> …") covers them through the user's own entry points:
  folder import, relocating a moved scan, removing a scan, templates, reset and snap, reviewed-and-next, exclude,
  select all, print/scan navigation, view keys, zoom, overlays, compare, full screen, Settings, About, the info
  chips, batch counts, recent projects, no single-key shortcuts while typing.
- Fixed (found by the regression): clicking into a corner coordinate field and leaving it without typing
  committed the field's rounded text — the corner moved by up to 0.05 px and the boundary was marked edited.
  Number fields now commit only when their text was changed.
- User guide completed: every shortcut the app defines is in it (`tools/check-guide.py`, CI) — close project, quit,
  arrow-key nudges, number fields and edge strips were missing; a closing section lists what is not built or not
  verified yet. `docs/v1/COMPLETION.md`: the 26 items with status and evidence (23 done with automated
  verification, 2 partly, the library blocked on the owner's decision). The freeze list no longer claims a
  "migration copy" that never existed. Version 0.7.0-alpha.16, not 1.0.0-rc.1: the library is not built.
  Notes: docs/release-notes/v0.7.0-alpha.16.md.

## 0.7.0-alpha.15 — U028: packages checked as the user gets them; upgrade, rollback, uninstall; licence texts (FK-014)
- Licences: the packages now carry the full licence texts (`licenses/`): libtiff, LittleCMS, libpng,
  libjpeg-turbo, zlib, nlohmann/json, Qt's LGPL-3.0 (with the GPL-3.0 it builds on, the Qt source link and how to
  replace the Qt libraries) and the notices of the components inside Qt (generated from Qt's attribution files).
  Until now `THIRD-PARTY-LICENSES.md` said so while the packages held only that file and `LICENSE`.
- Release workflow: the DMG is mounted, checked (contents, licences, BUILDINFO, Info.plist version, signature) and
  its app copied out and run (arm64 and x86_64); the ZIP is unpacked, checked and run; the installer is installed,
  run and uninstalled on the clean runner, upgraded from every published release, rolled back to the newest one and
  upgraded again, with the user's settings, templates, recovery files and a project checked byte for byte after
  every step and after uninstalling; checksums are verified. It now also runs on pull requests into unit branches.
  Upgrades replace Qt's plugin and QML folders whole (no stale plugins).
- Projects: what a later version adds is kept at every level when a project is opened and saved here (until now
  only top-level keys were), so a rollback to this version loses nothing; the app says when a later version last
  saved the project. Files written by 0.5.0 and 0.6.0-alpha.1 are kept as test fixtures and open with all their
  content; what a rollback to 0.6.0-alpha.1 keeps and loses is measured and documented.
- Corrected documents: the user guide promised a "migrate to a new copy" prompt that never existed; the release
  checklist described a draft-release step the workflow no longer has. (Five PRDs naming 14 tests that do not
  exist were found during this unit and corrected in U027.) Notes: docs/release-notes/v0.7.0-alpha.15.md.

## 0.7.0-alpha.14 — U027: specifications name only what exists; outcomes counted apart (FK-013)
- `tools/check-claims.py` (CI docs job): tests, test programs, self-test sections, scenarios, files and CI jobs
  named in the PRDs, RFCs, test plan, acceptance matrix and traceability exist, and every name the API spec declares
  exists in the core; what is not built says so on the same line. First run: 89 claims without code — tests that
  never existed (`test_dng`, `test_roundtrip`, `test_export_*`, `test_templates`, `test_jobs`, `tests/app/*`, …), a
  C ABI, disk cache, job queue, capability profiles and a `core-mobile-lite` CI job that were never built, an
  architecture page saying the Qt app did not exist, seven API signatures that differed from the headers. All
  corrected or marked planned; the acceptance matrix now names real tests with honest status. A second pass
  (references written as `test_program.Name`) found 14 more in PRDs F06/F07/F11/F12/F13.
- `tests/core/test_api_contract.cpp`: the spec's enum values, constants and function signatures are checked at
  compile time, stable names at run time.
- Test reports: CTest outcomes passed / failed / skipped / not started / blocked (not started and unlisted skips
  fail the report); the app self-test prints passed / failed / skipped / known issues / not applicable and writes
  it to `report.json`. Notes: docs/release-notes/v0.7.0-alpha.14.md.

## 0.7.0-alpha.13 — U024: text and layout checks; right rail no longer wider than itself (FK-009)
- Self-test `runTextLayout` (also `--scenario text`): every visible text has glyphs (no boxes), stays inside its box,
  the window and its panel's sides; labels, titles and button texts are never shortened; key controls are not
  covered. Dark and light, three window sizes, rails shown and folded, the three right-rail tabs, Settings, About
  and Export dialogs; CI runs it in English (1×, 1.5×) and Chinese (1×, 2×) on all three platforms.
- Found and fixed: the Return tab was wider than the right rail (two buttons in one row), cutting texts and buttons
  at its right edge — the buttons now wrap and the final-output frame choice sits under its label; a field label
  in Settings was shortened — long field labels wrap; the 8-bit refusal ended with a note for programmers
  ("set allowDepthReduction …") — confirmation details go to the log, not to the message.
- The historical boxes in Windows offscreen self-test snapshots: Qt's offscreen platform on Windows found no fonts
  (it reads QT_QPA_FONTDIR or Qt's own lib/fonts) and drew every character as a box as wide as the font size; the
  self-test now points it at the system fonts, and the glyph check recognises that box engine. CI Linux installs
  a CJK font for the Chinese checks. Real windows (Direct3D, Metal, 150/200 %, Retina) stay human verification.
  Notes: docs/release-notes/v0.7.0-alpha.13.md.
- Found on the owner's scan polaroid_92: long values in the Boundaries tab (film type, confidence) kept their own
  width and widened the right rail by 7 px at 1100×700 — value texts now fill the row and wrap; the overflow report
  names the row that widens a rail. Windows offscreen self-test: Chinese font collections (.ttc) are loaded and the
  fallback families set (the offscreen font database reads neither .ttc files nor falls back).

## 0.7.0-alpha.12 — U021 part 1: view switch between the eye and the zoom; the top bar fits narrow windows; workflow steps (UX-06)
- The Scan · Print · Image · Composite switch sits between the overlays button and the zoom field (keys 1–4 and the
  View menu unchanged). In a narrow centre column the top bar gives up the file buttons, then shows the view switch
  as a menu button, then drops − / +, always keeping eye → view → zoom and staying inside its column; the rails
  narrow (not below their minimums, stored widths kept) so the canvas stays at least 480 px wide. Fixes the
  overflow at 1100×700 found in U022 (known issue → regular check).
- The right rail shows the current print's five workflow steps (import, detect / review, export image area, relink,
  composite / final output): done, next, not done; a click goes to the step. Self-test `runToolbar`.
- Part 2 (the Library / Edit workspaces) follows the library units. Notes: docs/release-notes/v0.7.0-alpha.12.md.

## 0.7.0-alpha.11 — U022: edge strips fold the panels; the filmstrip spans the window (UX-10)
- The left rail, the right rail and the filmstrip each fold and unfold with an 8 px strip on the window edge outside
  them; the strip stays put when folded, its chevron shows where the panel goes, it takes keyboard focus and its hit
  area reaches 6 px over an empty neighbouring inset (never over a scroll bar). The filmstrip now spans the whole
  window under both rails. The ◧ / ◨ buttons left the top bar; View menu items and Ctrl+Alt+1/2/3/0 (⌥⌘ on macOS)
  stay; Reset Layout also shows every panel. Self-test `runLayout` (14 checks). Notes:
  docs/release-notes/v0.7.0-alpha.11.md.

## 0.7.0-alpha.10 — U026: Linear DNG decoded independently; DNG given back refused with guidance (FK-012)
- CI (Core, linux) decodes our Linear DNG export with LibRaw (rawpy, test-only, in a venv): its camera-space data
  equals the linearised 16-bit TIFF export of the same image area within 1 LSB (measured ≈ 0.3 LSB, gain
  1.0000–1.0001) and the camera-to-sRGB matrix it derives from our ColorMatrix1 is the expected one (2.5e-6);
  LibRaw's own sRGB rendering is reported only (it treats the D50 matrix as D65). `tools/dng-interop.py`, results as
  CI notices. PRD F05 A5 named a `test_dng` that never existed — now points at this check.
- Relinking or dropping a Linear DNG (ours or any LinearRaw file) is refused with "export a 16-bit TIFF from the
  editor and use that" instead of a generic unsupported-format error, and is never imported as a scan. Keeping DNG
  relink unsupported for v1.0 is a proposal for the owner. Notes: docs/release-notes/v0.7.0-alpha.10.md.

## 0.7.0-alpha.9 — U023: simpler app icon (UX-11)
- The sun is gone from the icon; the print, its frame and the corner brackets stay (same colours, no rebranding).
  Every ICO / ICNS size is drawn on its own with strokes kept visible at 16–32 px, and the ICNS now has the 1×
  16 / 32 / 64 px entries too. `tools/check-icons.py` checks the shipped icons in CI. Notes:
  docs/release-notes/v0.7.0-alpha.9.md.

## 0.7.0-alpha.8 — U025: display colour follows the window's monitor; MinIsWhite full resolution fixed (FK-011)
- Windows: the canvas converts to the ICC profile of the monitor the window is on, read again when the window
  moves to another screen, screens are added or removed, or the monitor's profile changes (5 s poll); the proxy,
  the 100 % patch, the composite preview and the thumbnails follow, and nothing converted for the previous profile
  is shown. MinIsWhite scans are no longer shown as negatives at full resolution. The About dialog names the
  display profile. Outputs never depend on the display. Notes: docs/release-notes/v0.7.0-alpha.8.md.

## 0.7.0-alpha.7 — U017: one memory budget for the caches (FK-005)
- Scan proxies, decoded strips of the full-resolution view and composite previews share one byte budget sized
  by the device's RAM (8 GB → 512 MB, 16 GB → 1 GB); what is not on screen is given back least recently used
  first and rebuilt from the files when shown again; thumbnails and canvas images are counted. Jobs reserve
  their estimated working memory before they start; OS memory pressure drops every rebuildable cache (output
  unchanged). Before, every scan visited kept its decoded strips (up to 96 MB each) and every composite preview
  stayed for the whole session. Notes: docs/release-notes/v0.7.0-alpha.7.md.

## 0.7.0-alpha.6 — U016: drag to adjust, double-click to type (UX-09)
- The mask width can be adjusted by dragging left/right on the value (past a 4 px threshold; Shift ×10, Alt ×0.1)
  and typed after a double-click (Enter / focus loss commits, Esc cancels, invalid characters refused); one drag is
  one undo step; at most one composite preview per print runs while dragging. Also fixed: on 2× displays the canvas
  showed the preview proxy at 100 %. Notes: docs/release-notes/v0.7.0-alpha.6.md.

## 0.7.0-alpha.5 — U015: natural-blend mask by default, saved per print (UX-08)
- New prints composite with a natural blend: a 0.05 mm feather inside the image area (converted with the scan's
  DPI; px without one), chosen with the new `fkcli maskeval` on real scans (worst-case seam at 50 %: 6.61 → 3.64
  ΔE00). Preserve edge 0.02 mm and hard edge 0 px (archival exact) remain. The mask is saved per print; applying it
  to other prints is explicit; older projects keep their setting. Unchanged graded files stay bit-exact; preview and
  final use the same mask; strong edge changes are flagged. Notes: docs/release-notes/v0.7.0-alpha.5.md.

## 0.7.0-alpha.4 — U014: rotate the whole scan (UX-04)
- Print ▸ Rotate Whole Scan 90° Counterclockwise / Clockwise (also in the left rail and the scan list menu): every
  print, its boundaries, the canvas, scan thumbnails, hits and edits follow; the scan file is never rewritten (a
  view saved with the project). One undo restores the whole scan; four turns are the start. Exports keep each
  print's own upright (never doubled) or, with uprights off, follow the turned view losslessly; files exported
  before a turn relink bit-exact after it. The per-print command is now "Turn This Print Upright". Notes:
  docs/release-notes/v0.7.0-alpha.4.md.

## 0.7.0-alpha.3 — U013: Shift switches Outer/Inner, constrained rectangle and circle editing (UX-03)
- A lone Shift tap switches the edited boundary (Outer ↔ Inner); the canvas always says which one is edited.
  Holding Shift constrains a drag instead: rectangle corners keep right angles, side ratio and rotation about the
  opposite corner; moves lock to an axis; circles always stay circles. Shift+click / arrows / wheel / letters,
  typing, dialogs, menus and focus loss never switch; tool buttons, O / I and the Print menu do the same. One drag
  = one undo step; an interrupted drag changes nothing. Also fixed: with a handle selected, Shift+← / → stepped
  scans instead of nudging; an arrow nudge on a circle's radius turned it into an ellipse. Notes:
  docs/release-notes/v0.7.0-alpha.3.md.

## 0.7.0-alpha.2 — U012: outer edges from the paper side, exact straightening, real-scan GT tools (UX-02)
- The outer edge is found from the paper side: on a white lid the shadow band is no longer included (owner's
  scan: 0.9–1.9 mm → 0.1–0.5 mm), a single-print scan's side that leaves the scan becomes the scan border instead of
  cutting paper; "straightened" maps a quad image area exactly onto the output (no frame slivers from scanner
  shear). New `fkcli realeval` and `tools/gt/draft-gt.py`. Notes: docs/release-notes/v0.7.0-alpha.2.md.

## 0.7.0-alpha.1 — U011: automatic print count (UX-01)
- Scans are counted automatically by default (no count warning made from a default number); each scan can switch to
  a manual expected count, kept while automatic; the count warning follows the setting at once, without detecting
  again. Automatic mode still reports low confidence, possibly missed prints (`possible_missed`), blank scans
  (`no_prints_found`) and the 12-object limit. Also: a new project clears the canvas; stored settings keep their
  types. Notes: docs/release-notes/v0.7.0-alpha.1.md.

## 0.6.0-alpha.10 — U010: export output plan, labelled straightening, round image areas (UX-02 export, FK-010)
- Every export prompt is worded from the core's plan of the real output (no "bit-identical" for 16 → 8 bits);
  16 → 8 bits needs an explicit yes; image areas are straightened by default and say so; round image areas are
  transparent (PNG/TIFF) or filled white (JPEG). Notes: docs/release-notes/v0.6.0-alpha.10.md.

## 0.6.0-alpha.9 — U009: privacy presets on every channel (FK-004)
- "Remove location and identity" no longer lets the source XMP creator through; one filter feeds every writer
  (TIFF/DNG tags, XMP in TIFF/PNG/JPEG/DNG); the Export tab states exactly which fields an export carries.
  Notes: docs/release-notes/v0.6.0-alpha.9.md.

## 0.6.0-alpha.8 — U008: data protection (FK-001, FK-008)
- Every way of replacing the open project asks Save / Don't save / Cancel (also for dropped project files and with
  running tasks); a failed save keeps everything. Recovery snapshots of unsaved work (never the project file),
  restore of a damaged project from its backup (the damaged file is kept), a damaged file never replaces a good
  backup, output parameters saved with the project. Manual save stays (RFC-0017).
  Notes: docs/release-notes/v0.6.0-alpha.8.md.

## 0.6.0-alpha.7 — U007: source identity (FK-007)
- Scans are hashed whole at import and verified (streamed, off the UI thread) before every preview, detection and
  output; a replaced or edited scan is refused with the reason and can be relocated by content; outputs made while a
  file changed are discarded; a graded file saved over is used only if size, picture and profile are unchanged.
  Notes: docs/release-notes/v0.6.0-alpha.7.md.

## 0.6.0-alpha.6 — U006: graded files without a usable colour profile (FK-003)
- A missing or unreadable profile is never guessed: the export's profile (identified by hash), the scan's, sRGB,
  Adobe RGB or a profile file is chosen and confirmed when relinking, stored with the project (`iccProfiles`) and
  converted once when compositing. Notes: docs/release-notes/v0.6.0-alpha.6.md.

## 0.6.0-alpha.5 — U005: confirmed relink transform (FK-002)
- The turn a graded file was given in the editor is limited by its size, decided by the picture or chosen by the
  user, confirmed by ticking, stored with the relink and used as stored by preview and output (fixes 180° files
  composited upside down). Notes: docs/release-notes/v0.6.0-alpha.5.md.

## 0.6.0-alpha.4 — U004: target-first relink, evidence model (UX-07)
- Relink weighs file hash, embedded IDs, file name and picture together; conflicts and ambiguities are shown, never
  resolved silently; "Relink to this print…" (target first); "Assign to …" re-checks a file against a chosen print.
- New alignment for prints without an export in this project (`origin: "manual_alignment"` record); `_n` editor
  suffix; window drop sends graded TIFFs to relink. Notes: docs/release-notes/v0.6.0-alpha.4.md.

## 0.6.0-alpha.3 — U003: export records in the project, portable sidecar optional (UX-07)
- docs/release-notes/v0.6.0-alpha.3.md

## 0.6.0-alpha.2 — U002: background task safety (FK-006)
- docs/release-notes/v0.6.0-alpha.2.md

## 0.6.0-alpha.1 — U001: traceable builds, reproductions, known-issue tests (UX-12, FK-013, FK-014)
- docs/release-notes/v0.6.0-alpha.1.md

## 0.5.0 — first public build (pre-release)

- Detection of instant prints in flatbed TIFF scans (Polaroid 600 / i-Type / SX-70, Polaroid round frame,
  Instax Mini / Square / Wide), with confidence classes and review flags.
- Boundary editing, templates, undo/redo, review queue.
- Image-area export (TIFF, PNG, JPEG, Linear DNG), relink of graded files, compositing into the real scanned
  frame, synthetic frames.
- Projects, colour management (ICC keep/convert), metadata privacy, English and Simplified Chinese UI.
- macOS universal DMG, Windows installer and portable ZIP (unsigned).
