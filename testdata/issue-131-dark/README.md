# issue-131-dark: DSCF7431 with a dark margin, still at 0.70

Eight JPEGs of the same Instax Square print (DSCF7431), made for #131.
They are the files that build 255 still gives confidence 0.70 or 0.80, where 251 gave 1.00 or 0.80.

How they were made (macOS `sips`, as in `testdata/issue-131` mac/README.md):
- `fkcli export --what print --format tif --bits 16` of the DSCF7431 photo (it keeps some dark background around the card).
- Scaled with `sips -Z` so that the file is 1000 or 1400 px on the long side after padding. `r90` copies were turned 90° clockwise first.
- Padded on every side with px × m / 100 px of `#202020` (m = 2, 5 or 8). JPEG, no resolution in the JFIF header (units 0).
- `-t1.00` is the same pixels as `1000-m2-202020-r0`; only the JFIF density differs: 283 dpi, the print's true scale (the tag factor 1.00 of #130).
- Exif and IPTC (APP1, APP13) were removed without re-encoding: `fkcli bench diff` maxAbsDiff 0 against the copy before, and `fkcli detect` gives the same result before and after. What is left is JFIF and the ICC profile.

Results with `fkcli detect --expected 0` (macOS, option off; `--perspective` gives the same):

| File | 251 | 253 | 255 |
|---|---|---|---|
| 1000-m2-202020-r0 | Square 1.00 | 0.70 film_type_uncertain | 0.70 film_type_uncertain |
| 1000-m2-202020-r90 | Square 1.00 | 0.70 film_type_uncertain | 0.70 film_type_uncertain |
| 1000-m5-202020-r0 | Square 0.80 film_type_uncertain | 0.70 | 0.70 |
| 1000-m5-202020-r90 | Square 0.80 film_type_uncertain | 0.70 | 0.70 |
| 1400-m5-202020-r0 | Square 0.80 film_type_uncertain | 0.70 | 0.70 |
| 1400-m5-202020-r90 | Square 0.80 film_type_uncertain | 0.70 | 0.70 |
| 1000-m8-202020-r90 | Square 1.00 | 0.80 scan_margin_trimmed | 0.80 scan_margin_trimmed |
| 1000-m2-202020-r0-t1.00 | Square 1.00 | 0.70 film_type_uncertain | 0.70 film_type_uncertain |

- The type is always instax_square. outerConfidence and innerConfidence are 1.00, except 1000-m8 r90 (outer 0.80).
- The boxes are on the print in all builds.
- 1000-m8-202020-r90 box: 251 77,78–945,807; 253 and 255 83,80–935,806 (trimmed by up to 10 px).
- The same print at 1400 px with an 8 % margin and r90 is back to 1.00 on 255.
