#!/usr/bin/env python3
"""Makes scaled copies of pictures as JPEG tagged 72 dpi (what WeChat and many exports write), to check that
detection does not depend on the export size (#95, #96, #107). Each picture larger than a size is scaled to
that size on its long side (Lanczos, quality 90) and written as <stem>-<size>.jpg. Results close to a
threshold can differ from copies made with other scalers (ImageMagick): name the tool in a report.
Needs Pillow.

Usage: scaled-copies.py <out-dir> [--sizes 2000,1400,1000] <picture>..."""
import os
import sys

from PIL import Image


def main():
    args = sys.argv[1:]
    out = args.pop(0)
    sizes = [2000, 1400, 1000]
    if args and args[0] == "--sizes":
        sizes = [int(s) for s in args[1].split(",")]
        args = args[2:]
    os.makedirs(out, exist_ok=True)
    Image.MAX_IMAGE_PIXELS = None
    made = 0
    for path in args:
        picture = Image.open(path)
        if picture.mode == "I;16":
            picture = picture.point(lambda v: v / 256).convert("L")
        elif picture.mode not in ("RGB", "L"):
            picture = picture.convert("RGB")
        stem = os.path.splitext(os.path.basename(path))[0]
        for size in sizes:
            if max(picture.size) <= size:
                continue
            k = size / max(picture.size)
            small = picture.resize((round(picture.size[0] * k), round(picture.size[1] * k)), Image.LANCZOS)
            small.save(os.path.join(out, f"{stem}-{size}.jpg"), quality=90, dpi=(72, 72))
            made += 1
    print(made, "files in", out)


if __name__ == "__main__":
    main()
