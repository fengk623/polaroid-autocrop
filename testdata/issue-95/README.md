# A wrong resolution tag is worse than no tag (single print in a margin; #95, #138, #131)

Made-up single prints in an even margin (fixture pictures, 1400 px high). Each pair has the same pixels; only
the JFIF density differs: none (units 0) or 600 dpi. The true resolution is about 300 to 335 dpi.

At 26d2f60, `fkcli detect FILE --expected 0`:

| File | untagged | tag 600 |
|---|---|---|
| instax_mini_white_cream_e12 | Instax Mini 0.80, `dpi_measured: 333` | nothing, `no_prints_found`, `dpiUsed` 600 |
| instax_wide_black_cream_e5 | Instax Wide 0.45 with the card's box | Polaroid 600 0.80, the whole file, `print_fills_scan`, `dpi_untrusted: tagged 600, measured 332` |

Of 360 such files 348 are right without a tag (or with 72 or 96), 292 with 300, 219 with 600.
