# Test data for issue #137

`polaroid_600_colour_dark_e18.jpg`: a synthetic fixture print (no photograph, nobody's data): a Polaroid 600
card with a coloured frame on a dark background, 18 % margin, 1217 × 1400 px, tagged with its true resolution
(244 dpi). The card's true box is x 185.5 to 1031.8, y 185.6 to 1214.8 px (88.1 × 107.1 mm at the tag).

    fkcli detect polaroid_600_colour_dark_e18.jpg --expected 0

gives `instax_wide`, confidence 0.80, `inner_prior_fallback`, `dpi_rescaled: tagged 244, measured 258`.
Expected: `polaroid_600` at 244 dpi.
