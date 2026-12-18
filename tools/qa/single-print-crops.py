#!/usr/bin/env python3
"""Makes test pictures of ONE print cropped to its card, as phones, WeChat and many exports deliver them:
JPEG tagged 72 dpi and PNG without a resolution (#95, #99, #107, #108).

For 5 film types x 3 frames x 2 rotations it renders one print with fkfixture (600 dpi, no tilt), crops it
with 4 margins (-1.5 %, 0, +2 %, +5 % of the card's size on each side) and scales the crop to 1000 and
1800 px on the long side: 360 files. OUT/index.json maps each file to the film type it shows; feed it to
detect-report.py. Needs Pillow.

Usage: single-print-crops.py <fkfixture> <work-dir> <out-dir>"""
import json
import os
import subprocess
import sys

from PIL import Image

TYPES = ["polaroid_600", "polaroid_round", "instax_mini", "instax_square", "instax_wide"]
FRAMES = ["white", "black", "colour"]
MARGINS = {"n15": -0.015, "m0": 0.0, "p2": 0.02, "p5": 0.05}
SIZES = [1000, 1800]


def main():
    fixture, work, out = sys.argv[1:4]
    os.makedirs(work, exist_ok=True)
    os.makedirs(out, exist_ok=True)
    Image.MAX_IMAGE_PIXELS = None
    index = {}
    seed = 4000
    for film in TYPES:
        for frame in FRAMES:
            for turns in (0, 1):
                seed += 1
                base = os.path.join(work, f"{film}_{frame}_q{turns}")
                if not os.path.exists(base + ".tif"):
                    subprocess.run(
                        [fixture, "--out", base + ".tif", "--gt", base + ".json", "--seed", str(seed),
                         "--dpi", "600", "--bits", "8", "--count", "1", "--types", film, "--frames", frame,
                         "--content", "all", "--features", "none", "--tilt-max", "0",
                         "--quarter-turns", str(turns)],
                        check=True, capture_output=True)
                with open(base + ".json", encoding="utf-8") as f:
                    quad = json.load(f)["prints"][0]["outerQuad"]
                xs = [p[0] for p in quad]
                ys = [p[1] for p in quad]
                x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
                scan = Image.open(base + ".tif").convert("RGB")
                for margin_name, margin in MARGINS.items():
                    dx, dy = (x1 - x0) * margin, (y1 - y0) * margin
                    crop = scan.crop((round(x0 - dx), round(y0 - dy), round(x1 + dx), round(y1 + dy)))
                    for size in SIZES:
                        k = size / max(crop.size)
                        small = crop.resize((round(crop.size[0] * k), round(crop.size[1] * k)), Image.LANCZOS)
                        name = f"{film}_{frame}_q{turns}_{margin_name}_{size}"
                        small.save(os.path.join(out, name + ".jpg"), quality=90, dpi=(72, 72))
                        index[name + ".jpg"] = {"prints": 1, "filmType": film}
                        if size == SIZES[0]:
                            small.save(os.path.join(out, name + ".png"))
                            index[name + ".png"] = {"prints": 1, "filmType": film}
    with open(os.path.join(out, "index.json"), "w", encoding="utf-8") as f:
        json.dump(index, f, indent=1)
    print(len(index), "files in", out)


if __name__ == "__main__":
    main()
