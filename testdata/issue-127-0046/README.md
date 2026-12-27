# issue-127-0046: Polaroid 600 card read as Instax Square

A Polaroid 600 scan (scanned at 1200 dpi, card 4096 x 4912 px) that FrameKeeper reads as
**Instax Square with confidence 0.80** when the resolution tag is missing or small.

**The picture area is made up.** The original photo is not published. Its whole picture
area (the detected inner box plus 20 px on every side) was replaced by a synthetic
image: a vertical blue gradient, about as dark as the original picture at its edges,
with light noise and a few flat rectangles and discs. Only the white card border comes
from the scan. FrameKeeper 4c58fad gives the same result on this version as on the
original (same type, confidence and measured dpi).

| File | Size | Resolution tag | 4c58fad result |
|---|---|---|---|
| `0046-synthetic-full-untagged.jpg` | 4096 x 4912, JPEG q95 | none (JFIF units 0) | instax_square 0.80 `print_fills_scan`, dpiUsed 1457.5, warning `dpi_measured: 1458` |
| `0046-synthetic-500px-122dpi.jpg` | 417 x 500, JPEG q92 | 122 dpi (true) | instax_square 0.80 `print_fills_scan, inner_prior_fallback`, dpiUsed 148.4, warning `dpi_untrusted: tagged 122, measured 148` |
| `0046-synthetic-320px-78dpi.jpg` | 267 x 320, JPEG q92 | 78 dpi (true) | instax_square 0.80 `print_fills_scan, inner_prior_fallback`, dpiUsed 95.0, warning `dpi_untrusted: tagged 78, measured 95` |

Expected: polaroid_600, or at least a low confidence with `film_type_uncertain`.

The true resolution is 1200 dpi for the full-size file. The measured dpi is 1.215 times too high,
which is what a card read as 72 mm wide (Instax Square) instead of 88 mm (Polaroid 600) gives.
The inner margins (left 5.9 %, right 5.5 %, top 4.1 %, bottom 19.7 % of the card) are a
Polaroid 600 layout; the picture is nearly square.

The files hold only the JFIF header and the image data: no Exif, XMP, IPTC, ICC or comments.
Command: `fkcli detect <file> --expected 0 --json out.json`.
