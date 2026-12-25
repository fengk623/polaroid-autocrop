# Mac crops for #131 (and #127)

36 small JPEGs made on the Mac from two of the owner's prints. They show a print with an even margin around it.

| Files | Print | Margins | Colours |
| --- | --- | --- | --- |
| `DSCF7435-*` (24) | Instax Square, camera photo `testdata/raw-2026-12/DSCF7435.RAF` | 5 % and 8 % | 202020, 808080, FFFFFF |
| `Image_20260818_0018-*` (12) | Polaroid 600, flatbed scan, not public | 2, 5 and 8 % | FFFFFF |

On builds 168.1 (01e11ee) and 170.1 (ddf4113) every one of the 36 is boxed as the whole file (`print_fills_scan`). The 0018 crops are also typed `instax_square`.

Names: `<print>-<px>-m<margin %>-<colour>-r<rotation>.jpg`.

## How they were made (macOS 26.6.2 `sips`, fkcli of build 162.1)

1. `fkcli export <file> --out-dir DIR --what print --format tif --bits 16 --expected 1`. The DSCF7435 export is 3158 x 3679 and keeps the photo's dark background around the tilted card. The 0018 export is 4096 x 4928.
2. For px 1000 and 1400, margin m, rotation q (0 or 90 clockwise): `sips -s format jpeg -s formatOptions 92 -r $q -Z $(( px*100/(100+2*m) )) export.tif --out t.jpg`
3. pad = px*m/100 px on each side: `sips -p $((h+2*pad)) $((w+2*pad)) --padColor $c -s dpiWidth 72 -s dpiHeight 72 t.jpg`
   This saves the JPEG a second time at sips' default quality. The colour values are exact in the files: (32,32,32), (128,128,128), (255,255,255).
4. APP1 (Exif) and APP13 were then removed without re-encoding; JFIF and ICC were kept. Detection results are identical before and after this step.

Resolution: the DSCF7435 crops say 72 dpi and carry the export's ProPhoto profile. The 0018 crops still say 1200 dpi, because step 3 did not change the JFIF density on them; they are sRGB.
Removing the profile or the resolution does not change the result. No noise was added. `SHA256SUMS.txt` lists the 36 files.
