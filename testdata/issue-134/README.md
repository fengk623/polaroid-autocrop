# Test data for #134

Single-print crops of the fixture generator's renders (no real photographs), saved as PNG with a resolution
tag of the true resolution times the factor at the end of the name. `m0` = the card fills the file, `n15` =
the file is cut 1.5 % inside the card.

| File | Size, tag | 01e11ee and ddf4113 | 068be0f |
| --- | --- | --- | --- |
| `instax_mini_black_q0_n15_1000__1.07.png` | 628 × 1000, 326 dpi | `instax_mini` 0.80, box 0,0 to 628,1000, tag untrusted (measured 295) | `polaroid_600` 0.11, box −272,−263 to 908,1112 |
| `instax_mini_colour_q0_m0_1000__1.15.png` | 628 × 1000, 340 dpi | `instax_mini` 0.80, box 0,0 to 628,1000, tag untrusted (measured 295) | `polaroid_600` 0.11, box −279,−255 to 906,1115 |
| `instax_wide_white_q0_m0_1000__1.1.png` | 1000 × 796, 259 dpi | `instax_wide` 0.80, box 0,0 to 1000,796, tag untrusted (measured 237) | `instax_mini` 0.20, box 41,59 to 959,635 |
| `instax_mini_colour_q0_m0_1000__1.0.png` (control, true tag) | 628 × 1000, 295 dpi | `instax_mini` 0.90, box 0,0 to 628,1000 | the same |

`fkcli detect <file> --expected 0 --json out.json`
