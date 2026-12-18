# Two real 4-print scans, picture areas replaced by mosaic

Copies of two of the owner's flatbed scans for #126 (UX-04) and #119 (FREEZE C06). Each picture area is 9 x 9 blocks of its
mean colour, so nobody in the photos can be recognised. The paper, the frames and a 60 px band inside each picture edge are the
original pixels. Deflate, 8-bit RGB, no metadata except size and resolution, no ICC profile (as in the originals).

| File | Size | Tag | Shows (build 162.1, commit 0bfa5e5) |
| --- | --- | --- | --- |
| img20260702_0001-mosaic.tif | 9692 x 11680 | 1200 dpi | `--self-test DIR --scan FILE`: UX-04 finds the upper two prints as instax_wide, a quarter turn off |
| img20260702_0003-mosaic.tif | 6114 x 7482 | 800 dpi | `--scenario freeze`: C06 ends 8.07 px from the snapped edge |

Detection gives the same types, boxes, upright and confidence as on the original scans.
