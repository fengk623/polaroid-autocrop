#!/usr/bin/env python3
"""Repository checks.

1. Tracked files include no large binaries, scans, signing material or build output (AGENTS.md §4).
2. Token hygiene (PRD F17 A2, docs/ui-reference.md §2.3/§4.2): QML views outside Theme.qml carry no colour
   literal (#rgb/#rrggbb/#aarrggbb strings, named colours, Qt.rgba/hsla/hsva with literal channels) and no
   numeric font size (font.pixelSize / font.pointSize with a number in the expression).
3. Theme.qml and the token table of docs/ui-reference.md §4.2 carry the same dark/light values.
4. F17 A10 (U033): no QML view draws a rating, flag or label as a Unicode glyph (★ ☆ ⚑ ⚐ ✕ ✖ ∅): stars, flags
   and the "no label" swatch are icons (Icon.qml, RatingStars, FlagButtons, ColorLabelPicker), so they never
   fall back to a box (AGENTS.md T24).
"""
import re, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
bad = []

# ---- 1. tracked files
files = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split("\n")
FORBIDDEN_EXT = {".p12", ".pfx", ".cer", ".mobileprovision", ".pem", ".dmg", ".msi"}
for f in filter(None, files):
    p = ROOT / f
    if not p.exists():
        continue
    size = p.stat().st_size
    ext = p.suffix.lower()
    if ext in FORBIDDEN_EXT:
        bad.append(f"{f}: forbidden file type")
    if ext in {".pyc", ".pyo"} or "__pycache__/" in f:
        bad.append(f"{f}: interpreter cache (build output)")
    if ext in {".tif", ".tiff", ".dng"} and not f.startswith("tests/data/tiny/"):
        bad.append(f"{f}: scans/TIFFs must not be committed (generate fixtures instead)")
    if size > 1_000_000 and not f.startswith("app/resources/"):
        bad.append(f"{f}: {size} bytes > 1 MB")

# ---- 2. token hygiene in the QML views
QML_DIR = ROOT / "app" / "qml"
THEME = QML_DIR / "Theme.qml"
# Named colour strings that are allowed anywhere, with the reason.
ALLOWED_NAMED = {
    "transparent": "absence of a fill, not a colour: identical in both themes",
}
# Lines allowed to keep a literal: (file name, exact substring of the line) -> reason. Keep this minimal;
# an entry that no longer matches any line fails the check (stale allowance). The canvas overlay colours of
# CONTRACT-ui-core §4 live in Theme.qml (overlayOuter …), so they need no entry.
ALLOWED_LINES = {
}
SVG_COLOURS = set("""aliceblue antiquewhite aqua aquamarine azure beige bisque black blanchedalmond blue blueviolet
brown burlywood cadetblue chartreuse chocolate coral cornflowerblue cornsilk crimson cyan darkblue darkcyan
darkgoldenrod darkgray darkgreen darkgrey darkkhaki darkmagenta darkolivegreen darkorange darkorchid darkred
darksalmon darkseagreen darkslateblue darkslategray darkslategrey darkturquoise darkviolet deeppink deepskyblue
dimgray dimgrey dodgerblue firebrick floralwhite forestgreen fuchsia gainsboro ghostwhite gold goldenrod gray grey
green greenyellow honeydew hotpink indianred indigo ivory khaki lavender lavenderblush lawngreen lemonchiffon
lightblue lightcoral lightcyan lightgoldenrodyellow lightgray lightgreen lightgrey lightpink lightsalmon
lightseagreen lightskyblue lightslategray lightslategrey lightsteelblue lightyellow lime limegreen linen magenta
maroon mediumaquamarine mediumblue mediumorchid mediumpurple mediumseagreen mediumslateblue mediumspringgreen
mediumturquoise mediumvioletred midnightblue mintcream mistyrose moccasin navajowhite navy oldlace olive olivedrab
orange orangered orchid palegoldenrod palegreen paleturquoise palevioletred papayawhip peachpuff peru pink plum
powderblue purple red rosybrown royalblue saddlebrown salmon sandybrown seagreen seashell sienna silver skyblue
slateblue slategray slategrey snow springgreen steelblue tan teal thistle tomato turquoise violet wheat white
whitesmoke yellow yellowgreen transparent""".split())
HEX = re.compile(r"""["']#(?:[0-9a-fA-F]{3}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8})["']""")
QUOTED = re.compile(r"""["']([A-Za-z]+)["']""")
# a named colour is only a colour where a colour is expected (the value of a colour property, up to the end of
# the expression, or a Qt colour function's argument); elsewhere "red" … are catalog label values
COLOUR_VALUE = re.compile(r"(?:[cC]olou?r\s+\w+|[cC]olou?r|\bcol)\s*:\s*([^;},\n]*)|Qt\.(?:darker|lighter|tint|alpha)\(([^)]*)")
QT_LITERAL = re.compile(r"Qt\.(?:rgba|hsla|hsva|rgb|hsl|hsv)\(\s*[-+]?[\d.]")
FONT = re.compile(r"\bfont\.(?:pixelSize|pointSize)\s*:\s*([^;}\n]*)")
NUMBER = re.compile(r"(?<![\w.])\d")


def strip_comment(line):
    """Drops a // comment that is not inside a string."""
    quote = None
    i = 0
    while i < len(line):
        c = line[i]
        if quote:
            if c == "\\":
                i += 1
            elif c == quote:
                quote = None
        elif c in "\"'`":
            quote = c
        elif line.startswith("//", i):
            return line[:i]
        i += 1
    return line


def literal_problems(line):
    code = strip_comment(line)
    found = [f"colour literal {m.group(0)}" for m in HEX.finditer(code)]
    for v in COLOUR_VALUE.finditer(code):
        found += [f'named colour "{m.group(1)}"' for m in QUOTED.finditer(v.group(1) or v.group(2) or "")
                  if m.group(1).lower() in SVG_COLOURS and m.group(1).lower() not in ALLOWED_NAMED]
    found += [f"literal colour {m.group(0)}…" for m in QT_LITERAL.finditer(code)]
    for m in FONT.finditer(code):
        expr = re.split(r"[;}]", m.group(1))[0].strip()
        if NUMBER.search(expr):
            found.append(f"numeric font size `{m.group(0)[:m.start(1) - m.start(0)]}{expr}`")
    return found


used_allowances = set()
for qml in sorted(QML_DIR.glob("*.qml")):
    if qml == THEME:
        continue
    for n, line in enumerate(qml.read_text(encoding="utf-8").splitlines(), 1):
        problems = literal_problems(line)
        if not problems:
            continue
        key = next((k for k in ALLOWED_LINES if k[0] == qml.name and k[1] in line), None)
        if key:
            used_allowances.add(key)
            continue
        for p in problems:
            bad.append(f"app/qml/{qml.name}:{n}: {p} outside Theme.qml (use a Theme token)")
for key in ALLOWED_LINES:
    if key not in used_allowances:
        bad.append(f"tools/check-repo.py: stale literal allowance {key} (no such line any more)")

# ---- 3. Theme.qml ↔ docs/ui-reference.md §4.2
DOC = ROOT / "docs" / "ui-reference.md"
if THEME.exists() and DOC.exists():
    theme = {}
    for m in re.finditer(r'readonly property color (\w+): dark \? "(#[0-9A-Fa-f]{6})" : "(#[0-9A-Fa-f]{6})"',
                         THEME.read_text(encoding="utf-8")):
        theme[m.group(1)] = (m.group(2).upper(), m.group(3).upper())
    doc_text = DOC.read_text(encoding="utf-8")
    sec = re.search(r"^### 4\.2 .*?(?=^### )", doc_text, re.S | re.M)
    doc = {}
    for m in re.finditer(r"^\| `(\w+)` \| `(#[0-9A-Fa-f]{6})` \| `(#[0-9A-Fa-f]{6})` \|", sec.group(0) if sec else "",
                         re.M):
        doc[m.group(1)] = (m.group(2).upper(), m.group(3).upper())
    for name, v in theme.items():
        if name not in doc:
            bad.append(f"docs/ui-reference.md §4.2: token `{name}` {v} of Theme.qml has no row")
        elif doc[name] != v:
            bad.append(f"docs/ui-reference.md §4.2: `{name}` is {doc[name]}, Theme.qml has {v}")
    for name in doc:
        if name not in theme:
            bad.append(f"docs/ui-reference.md §4.2: `{name}` has dark/light values but Theme.qml has no such token")

# ---- 4. rating / flag / label glyphs (F17 A10)
GLYPHS = "★☆⚑⚐✕✖∅"
for qml in sorted(QML_DIR.glob("*.qml")):
    for n, line in enumerate(qml.read_text(encoding="utf-8").splitlines(), 1):
        code = strip_comment(line)
        for g in sorted(set(c for c in code if c in GLYPHS)):
            bad.append(f"app/qml/{qml.name}:{n}: glyph {g} (U+{ord(g):04X}) drawn as text; use the icons (F17 A10)")

for b in bad:
    print("repo check:", b)
sys.exit(1 if bad else 0)
