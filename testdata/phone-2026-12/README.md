# Phone photos of Polaroid prints (for perspective correction)

Six phone photos of Polaroid 600 prints, most of them shot at an angle, so each card appears as a tilted,
keystoned quadrilateral rather than a rectangle. Hands and a shoe appear at the edges of one photo and
the pictures on some prints show small or turned-away figures; no face is recognisable.

| file | size | prints in photo | expected | a1201b9 (178.1) |
|---|---|---|---|---|
| phone-wood-3p-a.jpg | 3072 x 4096 | 3, strong perspective, cards at -6/-50/-32 deg | 3 | 0 found |
| phone-wood-3p-b.jpg | 3072 x 4096 | 3, two cards with a corner outside the photo | 3 (1 card + 3 pictures) | 0 found |
| phone-hand-1p.jpg | 3072 x 4096 | 1, held in the hand, thumb over one corner | 1 | 1, polaroid_600 0.60 |
| phone-glass-1p.jpg | 3072 x 4080 | 1 whole + 1 cut off, on glass with a lamp reflection | 1 | 0 found |
| phone-stone-1p.jpg | 3072 x 4080 | 1, near square-on | 1 | 1, polaroid_600 0.80 |
| phone-bed-2p-close.jpg | 3072 x 4096 | 2 lying very close, white on white; the lower card runs out of the photo at the bottom | 2 (1 card + 2 pictures) | 2 wrong boxes (0.13 off the image; instax_mini 0.52) |

**Expected result.** Only prints that lie wholly in the photo count. Where the picture area is complete it
should be boxed; where the card is complete too, the card should be boxed as well. A card that is in the
photo but has one corner covered (by a thumb, say) still counts, with that corner estimated.
Type polaroid_600 for all. After perspective correction each card should come out as an upright
88 x 107 mm print.

**Measured corners.** `corners.csv` gives the card and the picture area of every print in original pixels
(origin top-left, x right, y down), clockwise from the print's own top-left (the thick margin is its
bottom; in phone-bed-2p-close both prints lie turned, thick margin on the left). They come from straight
lines fitted to the edges (residual under 1.5 px on most edges) and were checked by eye. Corners marked
"estimated" or "less sure" lie outside the photo, under a finger, or on a weak white-on-white edge.
On phone-hand-1p and phone-stone-1p the paper is curled, so its real corners can lie up to about 55 px
inside these straight-line values (reported by the development side); judge those two by eye.

**Files.** Camera JPEGs with metadata removed without re-encoding: Exif, the multi-picture (MPF) second
image, vendor APP4/APP6 blocks and comments are gone, and the device-maker field of the ICC header is
blanked. The Display P3 profile and the compressed picture data are unchanged (decoded pixels identical
to the camera files). `labels.csv` has per-file labels, `SHA256SUMS` the checksums.
