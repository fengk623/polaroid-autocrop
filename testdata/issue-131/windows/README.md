# White-margin crops for #131 (Windows set)

Each file is one of the owner's scans of a single card with a plain margin added on all four sides.

- Folders: `m255-*` has margin (255, 255, 255), `m245-*` has (245, 245, 245). `*-tagged` has the true resolution in the JFIF header, `*-untagged` has none. The pixels of the tagged and untagged file are the same.
- Margin: 2, 5 or 8 % of the card width. Then the picture was reduced to 1400 px on the long side, noise of 1.2 levels was added, and it was saved as JPEG quality 92. No ICC profile.
- Film types: `mini-0` is Instax Mini. `polaroid-0`, `-1`, `-2` and `-4` are Polaroid 600 size.
- `polaroid-4` has a darker frame and is found correctly on 168.1 and 170.1. It is here as a control.
- Not included: the four Instax Square cards and one Polaroid that show people, and one Polaroid that shows a number plate.

The true card box is the edge of the original scan: left, top, right, bottom in px. It is the same in all four folders.

| File | Size | True dpi | Card box |
| --- | --- | --- | --- |
| `mini-0-2pct.jpg` | 904x1400 | 418 | 17.1, 17.1, 886.8, 1382.9 |
| `mini-0-5pct.jpg` | 922x1400 | 403 | 41.7, 41.7, 880.0, 1358.3 |
| `mini-0-8pct.jpg` | 938x1400 | 389 | 64.5, 64.5, 873.8, 1335.5 |
| `polaroid-0-2pct.jpg` | 1171x1400 | 330 | 22.3, 22.3, 1148.9, 1377.7 |
| `polaroid-0-5pct.jpg` | 1182x1400 | 315 | 53.5, 53.5, 1128.2, 1346.5 |
| `polaroid-0-8pct.jpg` | 1191x1400 | 301 | 82.0, 82.0, 1109.3, 1318.0 |
| `polaroid-1-2pct.jpg` | 1171x1400 | 330 | 22.3, 22.3, 1148.9, 1377.7 |
| `polaroid-1-5pct.jpg` | 1182x1400 | 315 | 53.5, 53.5, 1128.2, 1346.5 |
| `polaroid-1-8pct.jpg` | 1191x1400 | 301 | 82.0, 82.0, 1109.3, 1318.0 |
| `polaroid-2-2pct.jpg` | 1170x1400 | 331 | 22.3, 22.3, 1148.1, 1377.7 |
| `polaroid-2-5pct.jpg` | 1181x1400 | 316 | 53.7, 53.7, 1127.4, 1346.3 |
| `polaroid-2-8pct.jpg` | 1191x1400 | 302 | 82.0, 82.0, 1108.6, 1318.0 |
| `polaroid-4-2pct.jpg` | 1150x1400 | 326 | 22.0, 22.0, 1127.7, 1378.0 |
| `polaroid-4-5pct.jpg` | 1161x1400 | 311 | 52.7, 52.7, 1108.4, 1347.3 |
| `polaroid-4-8pct.jpg` | 1171x1400 | 298 | 80.7, 80.7, 1090.7, 1319.3 |
