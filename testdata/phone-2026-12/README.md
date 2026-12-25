# Phone photos of Polaroid prints, taken at an angle (for perspective correction)

Two phone photos of the same three Polaroid 600 prints lying on an oak table, shot at an angle,
so each card appears as a tilted, keystoned quadrilateral rather than a rectangle. No people are shown.

| file | size | prints | notes |
|---|---|---|---|
| phone-wood-3p-a.jpg | 3072 x 4096 | 3 whole | strong perspective, top edges at about -6, -50 and -32 deg |
| phone-wood-3p-b.jpg | 3072 x 4096 | 3 (2 with a corner outside the photo) | same cards, another angle (about -7, -52, -33 deg) |

**Expected:** 3 prints in each photo, type polaroid_600, each box following the card's four corners (not an
upright rectangle). After perspective correction each card should come out as an upright 88 x 107 mm print.

**Measured corners:** `corners.csv` gives the card and the picture area of every card in original pixels
(origin top-left, x right, y down), clockwise from the print's own top-left (the thick margin is the
bottom). They were found by fitting straight lines to the card edges (residual under 1 px on most edges)
and checked by eye; corners marked "estimated" lie outside the photo or on a weak edge.

**Build a1201b9 (178.1):** `fkcli detect --expected 0` finds 0 prints in both (`no_prints_found`).

The files are the camera JPEGs with metadata removed without re-encoding: Exif, the multi-picture (MPF)
second image, vendor APP4/APP6 blocks and comments were dropped; the Display P3 ICC profile and the
compressed picture data are unchanged (decoded pixels identical to the camera file). `labels.csv` has
per-file labels, `SHA256SUMS` the checksums.
