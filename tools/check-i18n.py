#!/usr/bin/env python3
"""Checks that every user-visible string has a translation in every UI language (F18):
app/i18n/zh_CN.json (Simplified Chinese), zh_TW.json (Traditional Chinese), ja.json (Japanese).
Each translation keeps the placeholders of its source (%1…%9, %n, the same number of times), and every
context-specific entry of zh_CN.json (QShortcut, HomePage, …) exists in the other tables too.

Sources: qsTr("…") in app/qml, tr("…") in app/src, and core error messages (makeError(Errc::…, "…"))
which the app shows through QCoreApplication::translate("Errors", …).
M-12: every detection warning and reason code the core writes (`warnings.push_back("code…")`,
`reasons.push_back("code")`, snprintf'd "code: …" warnings) must be handled by the app's translation functions
(Main.qml warningText, RightRail.qml reasonText), so no English code or detail reaches the Chinese UI.
Usage: tools/check-i18n.py [--update]   (--update adds missing keys with empty values for translators)
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
I18N = ROOT / "app" / "i18n"
LANGUAGES = ("zh_CN", "zh_TW", "ja")  # en is the source; keep in step with JsonTranslator::supportedLanguages
PLACEHOLDER = re.compile(r"%(?:[1-9]|n)")
STR = r'"((?:[^"\\]|\\.)*)"'
# adjacent C++ string literals ("a" "b") are one string to tr(): capture the whole run
STRS = r'((?:"(?:[^"\\]|\\.)*"\s*)+)'
LIT = re.compile(r'"((?:[^"\\]|\\.)*)"')


def join_literals(run: str) -> str:
    return "".join(LIT.findall(run))


def unescape(s: str) -> str:
    return bytes(s, "utf-8").decode("unicode_escape").encode("latin-1").decode("utf-8")


def collect() -> list[str]:
    found = []
    for f in sorted((ROOT / "app" / "qml").glob("*.qml")):
        found += re.findall(r"qsTr\(\s*" + STR, f.read_text(encoding="utf-8"))
    for f in sorted((ROOT / "app" / "src").glob("*.cpp")):
        text = f.read_text(encoding="utf-8")
        found += [join_literals(r) for r in re.findall(r"(?<![A-Za-z_])tr\(\s*" + STRS, text)]
    # core error messages, also those made in headers (cancelledError() in fk/common.hpp) and by the app
    core = sorted((ROOT / "core" / "src").rglob("*.cpp")) + sorted((ROOT / "core" / "include").rglob("*.hpp"))
    for f in core + sorted((ROOT / "app" / "src").glob("*.cpp")):
        text = f.read_text(encoding="utf-8")
        found += [join_literals(r) for r in re.findall(r"makeError\(\s*Errc::\w+,\s*" + STRS, text)]
    # core messages only a programmer can act on: the app shows one generic sentence instead (errText)
    app = (ROOT / "app" / "src" / "AppController.cpp").read_text(encoding="utf-8")
    block = app[app.find("// internal-errors-begin"):app.find("// internal-errors-end")]
    internal = {unescape(s) for s in LIT.findall(block)}
    found.append("FrameKeeper ran into an internal problem. Try again.")
    out, seen = [], set()
    for s in found:
        if unescape(s) in internal:
            continue
        s = unescape(s)
        if s and s not in seen:
            seen.add(s)
            out.append(s)
    return out


def detection_codes_unhandled() -> list[str]:
    core = sorted((ROOT / "core" / "src").rglob("*.cpp"))
    warnings, reasons = set(), set()
    for f in core:
        text = f.read_text(encoding="utf-8")
        warnings.update(re.findall(r'warnings\.push_back\(\s*"([a-z]+(?:_[a-z]+)+)', text))
        warnings.update(re.findall(r'snprintf\([^;]*?"([a-z]+(?:_[a-z]+)+):', text))
        reasons.update(re.findall(r'reasons\.push_back\(\s*"([a-z]+(?:_[a-z]+)+)"', text))
    main_qml = (ROOT / "app" / "qml" / "Main.qml").read_text(encoding="utf-8")
    rail = (ROOT / "app" / "qml" / "RightRail.qml").read_text(encoding="utf-8")

    def body(text: str, name: str) -> str:
        i = text.find("function " + name + "(")
        if i < 0:
            return ""
        j = text.find("\n        }\n", i)  # the function's closing brace (nested in cmd) or the map's end
        k = text.find("\n    }\n", i)
        ends = [e for e in (j, k) if e > i]
        return text[i:min(ends)] if ends else text[i:]

    wbody, rbody = body(main_qml, "warningText"), body(rail, "reasonText")
    missing = [f"warning '{c}' (Main.qml warningText)" for c in sorted(warnings) if f'"{c}"' not in wbody]
    missing += [f"reason '{c}' (RightRail.qml reasonText)" for c in sorted(reasons) if f'"{c}"' not in rbody]
    return missing


def placeholders(text: str) -> list[str]:
    return sorted(PLACEHOLDER.findall(text))


def check_table(lang: str, strings: list[str], reference: dict) -> list[str]:
    path = I18N / f"{lang}.json"
    table = json.loads(path.read_text(encoding="utf-8")) if path.exists() else {}
    flat = table.setdefault("*", {})
    missing = [s for s in strings if not flat.get(s)]
    if "--update" in sys.argv:
        for s in missing:
            flat.setdefault(s, "")
        path.write_text(json.dumps(table, ensure_ascii=False, indent=1, sort_keys=True) + "\n", encoding="utf-8")
    problems = [f"no translation: {s}" for s in missing]
    for ctx, entries in reference.items():
        if ctx == "*":
            continue
        for key in entries:
            if not table.get(ctx, {}).get(key):
                problems.append(f"no translation in context {ctx}: {key}")
    for ctx, entries in table.items():
        for key, value in entries.items():
            if value and placeholders(key) != placeholders(value):
                problems.append(f"placeholders differ ({ctx}): {key!r} → {value!r}")
    return problems


def main() -> int:
    unhandled = detection_codes_unhandled()
    if unhandled:
        print(f"check-i18n: {len(unhandled)} detection codes are shown untranslated:")
        for s in unhandled:
            print("  -", s)
        return 1
    strings = collect()
    reference = json.loads((I18N / "zh_CN.json").read_text(encoding="utf-8"))
    failed = False
    for lang in LANGUAGES:
        problems = check_table(lang, strings, reference)
        if problems:
            failed = True
            print(f"check-i18n: {lang}: {len(problems)} problems ({len(strings)} strings):")
            for s in problems[:200]:
                print("  -", s)
        else:
            print(f"check-i18n: {lang}: {len(strings)} strings translated")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
