# Test data of the retest of 282690e and da2e775

Made-up scans; the truth is in the `.json` files. Results are without `--perspective`.

## margin-72dpi (film type, from 4b906f3 on)

Four files of the margin set of #131: one white Instax Square print on a white ground with a margin around
it, tagged 72 dpi, so the tag is not used. `index.json` holds the type and the box of each.

| File | 3f6d3df | 4b906f3, 282690e, da2e775 |
| --- | --- | --- |
| `instax_square_white_white_u.jpg` | Instax Square 0.80, measured 374 dpi | Polaroid 600 0.80, no reason, measured 298 dpi |
| `instax_square_white_white_e5.jpg` | Instax Square 0.80, measured 381 dpi | Polaroid 600 0.80, no reason, measured 303 dpi |
| `instax_square_white_white_e8.jpg` | Instax Square 0.80 | Polaroid 600 0.80, no reason |
| `instax_square_white_white_e18.jpg` | Instax Square 0.80, measured 309 dpi | Polaroid 600 0.80, no reason, measured 245 dpi |

The outlines are the same on all four heads. In `…_u.jpg` the card is 1062 x 1261 px and the picture
905 x 906 px: margins of 0.074, 0.085, 0.074 and 0.197 of the card (left, top, right, bottom). The two
layouts in `perspective.cpp` are 0.074, 0.069, 0.074, 0.205 (Polaroid 600) and 0.076, 0.096, 0.077, 0.186
(Instax Square): the top margin is a little nearer to the Instax Square, the bottom one a little nearer to
the Polaroid 600. The same prints on a cream, grey or dark ground keep their type.

## pale-vignette (two prints lost, from 4b906f3 on)

`fkfixture --dpi 150 --bits 8 --seed 14 --count 4 --frames all --types all --background 0.92 --bg-gradient 0
--noise 0.004 --tilt-max 4`, then the whole scan darkened towards the corners by 12 levels of 255
(`vignette2`) or 48 (`vignette8`); PNG, tagged 150 dpi. Four prints: Polaroid 600, Instax Wide, Instax Wide,
Polaroid 600.

| File | 3f6d3df | 4b906f3, 282690e, da2e775 |
| --- | --- | --- |
| `l92_s14__vignette2.png` | Polaroid 600 0.75, Instax Wide 1.00, Polaroid 600 0.30 (all three in place) | one item without a type 0.17, Polaroid 600 0.60 (7 mm off); `dpi_rescaled: tagged 150, measured 146` |
| `l92_s14__vignette8.png` | Polaroid 600 0.75, Instax Wide 1.00, Polaroid 600 0.30 (all three in place) | two items without a type, 0.17 and 0.06 |

## scan-0001-copies (lost on 538af80, back on 6312d1d)

Three of the 70 copies of `testdata/real-scans-0001/img20260702_0001-mosaic.tif` (four Polaroid 600 prints,
1200 dpi): the scan made smaller to a long side of 1800 or 3000 px and saved as a JPEG of quality 30. `tag`
copies carry the right density (185 and 308 dpi), `none` copies carry no density. All ten quality-30 copies
(long sides 1200, 1800, 2400, 3000, 4500 px, with and without the tag) behaved like these three.

| File | da2e775 | 538af80 | 6312d1d |
| --- | --- | --- | --- |
| `m1800_tag_q30.jpg` | four Polaroid 600 (1.00, 1.00, 0.80, 0.80) | four items without a type, 0.16 to 0.18 | as da2e775 |
| `m3000_tag_q30.jpg` | four Polaroid 600 (1.00, 1.00, 0.70, 0.80) | four items without a type, 0.06 to 0.18 | as da2e775 |
| `m3000_none_q30.jpg` | four Polaroid 600 (1.00, 1.00, 1.00, 0.80), measured 314 dpi | one Polaroid 600 0.80 over the whole scan (`print_fills_scan`), measured 712 dpi | as da2e775 |

## two-tone-ground (one print split, from 538af80 on; one back on 6312d1d)

`fkfixture --dpi 150 --bits 8 --seed 11 --count 4 --frames all --types all --background 0.92 --bg-gradient 0
--noise 0.004 --tilt-max 4`, then the ground changed; tagged 150 dpi. Four prints: Instax Square, Instax
Square, Instax Square, Polaroid 600. `twotone8`: a sheet under the prints that ends at 62 % of the width, a step of 16 levels of 255 (PNG).
`ramp8`: light falling off across the scan, 80 levels from one corner to the opposite one (JPEG, quality 85).

| File | da2e775 | 538af80 | 6312d1d |
| --- | --- | --- | --- |
| `l92_s11__twotone8.png` | Instax Square 1.00 three times, Polaroid 600 0.75 | Instax Square 1.00, Instax Square 0.24 (`touching_split`, `inner_prior_fallback`), Instax Square 1.00 | as da2e775 |
| `l92_s11__ramp8.jpg` | Instax Square 1.00 three times, Polaroid 600 0.75 | Instax Square 1.00 three times; the Polaroid 600 comes as two Instax mini of 0.30 (`touching_split`, `inner_prior_fallback`) | as 538af80 |
