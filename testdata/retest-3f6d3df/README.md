# Test data of the retest of 3f6d3df

Made-up scans come from `fkfixture` (truth in the `.json` beside them); the copies of the real scan come from
`img20260702_0001-mosaic.tif` (branch `testdata/real-scans-0001`).

## two-tone-ground (#138, narrow fit of the ground)

`fkfixture --dpi 150 --bits 8 --seed 14|11 --count 4 --frames all --types all --background 0.08|0.92 --bg-gradient 0
--noise 0.004 --tilt-max 4`; right of 62 % of the width the ground is 16 levels (of 255) lighter, as where a sheet
under the prints ends; saved as JPEG, quality 85, tagged 150 dpi.

| File | e7f5982 | 3f6d3df |
| --- | --- | --- |
| `l08_s14__twotone8.jpg` | 4 prints, all 1.00, right types | 2 prints; the lighter strip is one item (0.09); the two prints on it are gone |
| `l92_s11__twotone8.jpg` | 4 prints, right types (1.00, 1.00, 1.00, 0.75) | 2 typed prints (1.00, 0.80) and 2 items without a type (0.05) |

## scan-0001-copies (type of the four Polaroid 600 prints)

| File | e7f5982 | 3f6d3df |
| --- | --- | --- |
| `m1800_none_q30.jpg` (1800 px, quality 30, no tag) | 1 item, Polaroid 600 0.80 | 4 items, Instax Square 1.00, 1.00, 1.00, 0.80, no reason |
| `m1200_none_q50.jpg` (1200 px, quality 50, no tag) | 1 item, Polaroid 600 0.80 | 4 items, Instax Square 1.00, 1.00, 1.00, 0.80, no reason |
| `m1200_none_png.png` (1200 px, lossless, no tag) | 4 items, Instax Square 1.00, 1.00, 1.00, 0.80 | the same |

The boxes are right in all of them; `dpi_measured: 157` where the true value is 123.

## jpeg-150dpi (older than 3f6d3df)

`fkfixture --dpi 150 --bits 8 --seed 14|11 --count 4 --frames all --types all --background 0.5 --bg-gradient 0
--noise 0.004 --tilt-max 4` as TIFF, and the same pixels as JPEG, quality 85, tagged 150 dpi.

| File | Result (the same on d2c1fa2, 26d2f60, e7f5982, 3f6d3df) |
| --- | --- |
| `l50_s14.tif` | Polaroid 600, Instax Wide, Instax Wide, Polaroid 600, all 1.00 |
| `l50_s14__plain0.jpg` | the third print (Instax Wide, gold frame) is Polaroid 600 0.80, `inner_prior_fallback` |
| `l50_s11.tif` | Instax Square × 3, Polaroid 600, all 1.00 |
| `l50_s11__plain0.jpg` | `dpi_rescaled: tagged 150, measured 157`; 0.90, 0.90 (`inner_asymmetric`), 0.80 (`inner_prior_fallback`), 1.00 |
