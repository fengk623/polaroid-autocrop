# #180: 1000 px copy of a left-40-mm cut of the public mosaic scan

`mosaic0001-lft040-1000-true103.jpg` (668 x 1000, JPEG baseline, 8-bit RGB, 4:2:0, JFIF 103 dpi, no other metadata, no ICC profile)
is made on macOS 26.6.2 with `sips-316` from `testdata/real-scans-0001/img20260702_0001-mosaic.tif`
(9692 x 11680, 1200 dpi; picture areas replaced by mosaic, so nobody can be recognised):

1. cut 40 mm (8 steps of 236 px) off the left edge, as JPEG quality 92:
   `sips -s format jpeg -s formatOptions 92 --cropOffset 0 1888 -c 11680 7804 img20260702_0001-mosaic.tif --out cut.jpg`
2. scale the long side to 1000 px (sips default resampling and default JPEG quality):
   `sips -Z 1000 cut.jpg --out small.jpg`
3. rewrite the JFIF density to the true 1200 x 668 / 7804 = 103 dpi (units 1) and drop APP1, APP13 and COM segments (there were none).

The two right-hand prints (Polaroid 600) are whole; the two left-hand ones are cut through.

On build 219.1 (commit 8d7516d), `fkcli detect mosaic0001-lft040-1000-true103.jpg --expected 0 --json out.json`:

- dpi measured 132 (true 103): `dpi_untrusted: tagged 103, measured 132`
- upper right whole print: `instax_square` 1.00, outer x 276-655, y 17-475
- lower right whole print: `instax_square` 0.80, touches_scan_edge, outer x 285-667, y 511-966
- left cut print: `instax_mini` 0.60, touches_scan_edge, inner_prior_fallback

Expected: both whole prints as polaroid_600, nothing sure on the cut ones. With `--perspective` the same build gives
polaroid_600 0.80 for both whole prints. The cut of the original scan (not public) gives the same result without
`--perspective` (instax_square 1.00 / 0.80 at 132 dpi).

Builds 220.1 (5372549) and 222.1 (db007b3) read this 40 mm file correctly: 106 dpi, both whole prints polaroid_600.

## Left 65 mm

`mosaic0001-lft065-1000-true103.jpg` (567 x 1000, same format and metadata as above) is made from the same mosaic scan with
the same three steps, cutting 65 mm (13 steps of 236 px) off the left edge:

1. `sips -s format jpeg -s formatOptions 92 --cropOffset 0 3068 -c 11680 6624 img20260702_0001-mosaic.tif --out cut.jpg`
2. `sips -Z 1000 cut.jpg --out small.jpg`
3. JFIF density 1200 x 567 / 6624 = 103 dpi (units 1); no APP1, APP13 or COM segments.

The two right-hand prints (Polaroid 600) are whole; the two left-hand ones are cut off except for a thin strip.

On build 222.1 (commit db007b3), `fkcli detect mosaic0001-lft065-1000-true103.jpg --expected 0 --json out.json`:

- dpi measured 132 (true 103): `dpi_untrusted: tagged 103, measured 132`
- upper right whole print: `instax_square` 0.80, outer x 177-585, y 16-470 (right edge about 8 mm too far right)
- lower right whole print: `instax_square` 0.80, touches_scan_edge, outer x 184-566, y 511-967

With `--perspective`: polaroid_600 0.80 (x 177-553, y 18-470) and polaroid_600 0.80 (touches_scan_edge, frame_cut_off, x 184-566, y 511-967).

Expected: about 103 dpi, both whole prints as polaroid_600, the upper right box ending near x 553, nothing sure on the cut ones.
The cut of the original scan (not public) fails the same way without `--perspective` (instax_square 0.80 ×2 at 132 dpi).
