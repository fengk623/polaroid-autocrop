# Test data for issue #136 (retest of b4d96e4)

`instax_wide_black_dark_u.jpg`: a made-up scan, 1400 x 1135 px, tagged 72 dpi (the true resolution is about
292 dpi). One black-frame Instax Wide with a dark picture on a dark margin (margins 6 % top, 3 % right, 6 % bottom,
10 % left of the long side). The card is the one of the repository's synthetic `instax_wide_black_q0` scene.

True box of the card (x0, y0, x1, y1): 123.9, 74.3, 1362.8, 1061.0.

| head | result of `fkcli detect instax_wide_black_dark_u.jpg --expected 0` |
|---|---|
| 4b0eb0a | `instax_wide` 0.45 `inner_prior_fallback`, box 3.9 px off, measured 292 dpi |
| 6872076 (b4d96e4) | `polaroid_600` 0.80 `print_fills_scan`, box 124 px off (the whole file), measured 332 dpi |
