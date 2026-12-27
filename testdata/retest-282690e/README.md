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
