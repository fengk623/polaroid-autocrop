# Test data for #132

Single prints in a margin, tagged with their true resolution. Made from the fixture generator's renders
(`fkfixture --count 1 --dpi 600 --tilt-max 0`, one print per film type and frame): the card is cut out along
its outline, pasted on a plain margin, scaled to 1400 px on the long side, 1.2 levels of noise added, saved
as JPEG (quality 92). No real photographs.

Name: `<film type>_<frame>_<margin colour>_<margin>.jpg`; `e5` = 5 % of the card's long side on every side,
`u` = 6 % top, 3 % right, 6 % bottom, 10 % left. The box is the card's edge in the file (x0, y0, x1, y1, px).
"px off" = the largest distance of a side of the detected outer box from that edge.

| File | Card | True tag (dpi) | Size | Card box | 7f183db | ddf4113 |
| --- | --- | --- | --- | --- | --- | --- |
| `polaroid_round_black_grey_e5.jpg` | polaroid_round | 302 | 1174 × 1400 | 63.9, 63.5, 1110.9, 1336.4 | `polaroid_round` 0.45, 1.6 px off | `instax_square` 0.80, 63.9 px off (tag overruled) |
| `instax_wide_black_cream_e12.jpg` | instax_wide | 266 | 1400 × 1170 | 135.5, 135.5, 1264.7, 1034.8 | `polaroid_round` 0.45, 1.4 px off | `instax_square` 0.52, 135.5 px off (tag overruled) |
| `instax_wide_white_white_e8.jpg` | instax_wide | 284 | 1400 × 1154 | 96.7, 96.9, 1303.7, 1058.1 | `instax_wide` 0.80, 5.9 px off | `instax_square` 0.80, 96.9 px off (tag overruled) |
| `polaroid_600_black_white_u.jpg` | polaroid_600 | 297 | 1190 × 1400 | 125.1, 75.6, 1152.4, 1325.1 | `polaroid_600` 0.56, 3.6 px off | `instax_square` 0.80, 125.1 px off (tag overruled) |
| `polaroid_600_black_white_e8.jpg` | polaroid_600 | 286 | 1186 × 1400 | 96.5, 96.9, 1089.4, 1303.8 | `polaroid_600` 0.55, 1.5 px off | `polaroid_600` 0.55, 1.5 px off |
| `instax_square_black_white_e8.jpg` | instax_square | 356 | 1208 × 1400 | 97.1, 97.0, 1111.7, 1303.7 | `instax_square` 0.55, 1.5 px off | `instax_square` 0.55, 1.5 px off |

The last two are controls that both builds get right.

## After 068be0f (retest of the fix)

Black frames on the dark margin (`dark`) that 7f183db got right and 068be0f does not, and one whose box is
right but whose true tag is reported as untrusted (last row).

| File | Card | True tag (dpi) | Size | Card box | 7f183db | 068be0f |
| --- | --- | --- | --- | --- | --- | --- |
| `polaroid_round_black_dark_u.jpg` | polaroid_round | 297 | 1190 × 1400 | 125.5, 75.2, 1152.8, 1324.7 | `polaroid_round` 0.45, 3.5 px off | `instax_square` 0.74, 125.5 px off (dpi_untrusted: tagged 297, measured 415) |
| `polaroid_600_black_dark_e12.jpg` | polaroid_600 | 268 | 1199 × 1400 | 135.3, 135.8, 1063.6, 1264.9 | `polaroid_round` 0.45, 3.8 px off | `instax_square` 0.55, 135.8 px off (dpi_untrusted: tagged 268, measured 415) |
| `instax_wide_black_dark_e5.jpg` | instax_wide | 299 | 1400 × 1141 | 63.9, 63.9, 1336.3, 1077.4 | `polaroid_round` 0.45, 3.9 px off | `polaroid_600` 0.80, 63.9 px off (dpi_untrusted: tagged 299, measured 332) |
| `instax_mini_black_dark_e18.jpg` | instax_mini | 304 | 1017 × 1400 | 185.4, 185.7, 831.5, 1215.1 | `instax_mini` 0.80, 3.7 px off | `instax_square` 0.60, 214.4 px off (dpi_untrusted: tagged 304, measured 237) |
| `instax_mini_black_dark_u.jpg` | instax_mini | 369 | 948 × 1400 | 125.0, 75.4, 910.3, 1325.5 | `instax_mini` 0.80, 4.5 px off | `instax_mini` 0.55, 2.6 px off (dpi_untrusted: tagged 369, measured 369) |
