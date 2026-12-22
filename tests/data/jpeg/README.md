# JPEG files, one per chroma layout

Used by `Jpeg.PixelsAndBytesAreTheSameOnEveryBuild` (`tests/core/test_png_jpeg.cpp`, U084): each file must open
as the pixels libjpeg-turbo's plain C code gives, whichever SIMD code the build and the processor have. Each
chroma layout runs other SIMD routines, so there is one file for each.

All are the same synthetic picture, 173 × 61 pixels (not a multiple of 8 or 16, so the last blocks are
partial): two colour ramps, a light card with a small picture, hard colour edges, one-pixel red lines and a
little noise. No photograph, nobody's data. Written by libjpeg-turbo 3.2.1's `cjpeg` built without SIMD:

| File | `cjpeg` options |
| --- | --- |
| `s420.jpg` | `-quality 90 -sample 2x2` |
| `s422.jpg` | `-quality 90 -sample 2x1` |
| `s440.jpg` | `-quality 90 -sample 1x2` |
| `s411.jpg` | `-quality 90 -sample 4x1` |
| `s420-restart.jpg` | `-quality 90 -sample 2x2 -restart 1` (same pixels as `s420.jpg`) |
| `s420-progressive.jpg` | `-quality 75 -sample 2x2 -progressive` |
| `s444-progressive.jpg` | `-quality 90 -sample 1x1 -progressive` |
| `gray.jpg` | `-quality 90 -grayscale` |
