# Test data: perspective correction at 52211fd (backend retest, 2026-12-26)

Made-up photos and scans that show the findings of the retest of `fkcli detect --perspective`
(unit/U067-formats at 52211fd). Run each with `fkcli detect FILE --expected 0` and again with `--perspective`.

| file | what it is | 52211fd, perspective on |
|---|---|---|
| touching-instax-square-300dpi.jpg | flatbed scan, true 300 dpi tag, 3 Instax Square, two of them touching | the touching pair becomes one box `instax_mini` 0.80 (off: two right boxes at 0.24) |
| instax_wide_black_q1_p5_1000.jpg | one black Instax Wide, straight | the picture area is returned as an `instax_mini` card 0.76 (off: `instax_wide` 0.72) |
| instax_mini_colour_q1_m0_1800.jpg | one Instax Mini that fills the file | the picture area is returned as a `polaroid_round` card 0.45 (off: `instax_mini` 0.24) |
| small-cards-16.jpg (+ .json) | 16 Polaroid 600 on wood, straight down, each card 1.07 % of the photo | 9 of 16 found (off: 0) |
| striped-table-9.jpg (+ .json) | 9 Polaroid 600 on a striped cloth, tilted camera | one box around all nine, `instax_square` 0.80 |
| untagged-3-polaroid-600.jpg (+ .json) | 3 Polaroid 600 on wood, straight down, no resolution tag | all three `instax_square` at 1.00 / 0.94 / 1.00, on and off, and in every build back to 026 |
| cut-picture-8-percent.jpg | crop of a 4-card photo; the bottom border cuts 8 % of one picture | that card is returned as `instax_square` 0.80 `perspective` |
| cut-picture-19-percent.jpg | crop of a 4-card photo; the left border cuts 19 % of one picture | that card is returned as `instax_mini` 0.60 `touches_scan_edge` |
| empty-checked-cloth.jpg | an empty red and white checked cloth (25 mm squares), tilted camera | 52211fd: 1 item `instax_square` 0.20; a11bcb6: 33 items `instax_square` 0.20 |
| slow-96x128.jpg | a 96 x 128 px photo | 0 items after 0.87 s (off: 0.01 s) |
| border-two-whole-prints.jpg | 46c67c7 retest: four Polaroid 600 on grey, the photo's lower border runs through the pictures of the lower two; the upper two are whole | a11bcb6: the two whole prints `polaroid_600` 0.80; 46c67c7: no `polaroid_600`, five `instax_mini` 0.24 to 0.30 (`touching_split`) |
| border-nine-prints.jpg | 46c67c7 retest: nine Polaroid 600 on black, the lower border runs through the paper margin of the lowest row | a11bcb6: six `polaroid_600` 0.75 to 0.80; 46c67c7: three `polaroid_600` and four `instax_mini` 0.30 (two whole prints as two halves each) |
| border-complete-picture.jpg | 46c67c7 retest: the upper border cuts the paper margin of two Polaroid 600 on wood, both pictures are complete | a11bcb6: both `polaroid_600` 0.80 (the left one with `frame_cut_off`); 46c67c7: the left one only |
| cut-picture-sure-0.80.jpg | a0ad220 retest: nine Polaroid 600 on black, the lower border cuts 15 % off the pictures of the lowest row (six whole prints above) | the right one of the cut pictures is returned as `instax_wide`: 46c67c7 0.48 with `refine_residual`, a0ad220 0.80 without it |
| cut-picture-sure-0.80-b.jpg | ef89e1d retest: the photo of cut-picture-sure-0.80.jpg cropped 52 px lower, so that only 3 % of the right picture of the lowest row is cut | ef89e1d: that picture is still `instax_wide` 0.80 with `perspective` only (the crop of cut-picture-sure-0.80.jpg gives 0.45 with `film_type_uncertain` now) |
| cut-picture-sure-0.80-c.jpg | ef89e1d retest: a Polaroid 600 on wood, tilted camera, the upper border cuts 9 % off its picture | `instax_wide` 0.80 with `perspective` only; the same since 46c67c7 |
| patterned-491-1400.jpg | ba776c1 retest (#150): `tests/data/real/patterned-491-2k.jpg` at 1288 x 1400, tagged 72 dpi; a straight scan of a patterned border, run with `--perspective` | ef89e1d: outer box 163,108 to 1132,1281, no reason. ba776c1 and 51ed3eb: `perspective`, lower left corner at 199,1275, 36 px inside the card (the last part of the left side follows the pattern) |
| small-cards-50.jpg (+ .json) | f0b2958 retest (#142): 50 Polaroid 600 cards of 0.5 % of the photo each, camera straight above | f0b2958: 47 items; the card at 344,347 (285 px long) is returned as `instax_square` 0.80 with `perspective` only: its outline is 314 px long, so the rule for prints under 290 px does not apply |

The `.json` next to a photo has the true card corners in photo px (TL TR BR BL of the upright card).

The cards in the photos are Scott's Polaroid scans from `testdata/real-2026-12` (already public) and
synthetic prints; the scan is a synthetic fixture.

`tools/` holds the scripts that made and checked the photos (`make_photo.py`, `make_sets.sh`,
`check_photos.py`, `cut_at_border.py`). `paper_edge.py` measures, on the public phone photos (branch
`testdata/phone-2026-12`, with `corners.csv`), where the paper's edge is along each side and how far a build's
outline is from it. They were run in the tester's container and name its folders:
`CROPS` (single-print pictures where the print fills the file) and `/tmp/p1/cards` (the Polaroid scans resized
to 1480 x 1800) have to point at your own copies.
