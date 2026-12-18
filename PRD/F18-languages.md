# F18 — UI languages

Owner request 2026-12-18: switch the language in Settings between Simplified Chinese, Traditional Chinese, English
and Japanese. Tables: `app/i18n/<code>.json` (`zh_CN`, `zh_TW`, `ja`), keyed by the English source string; English
is the source itself. `tools/check-i18n.py` keeps every table complete.

## Rules
- Settings ▸ Language: System, 简体中文, 繁體中文, English, 日本語 — each language in its own name. The choice
  applies after a restart (as before).
- System follows the system's first UI language (macOS: the preferred-language list, not the region format):
  Chinese with the Traditional script or Taiwan / Hong Kong / Macao → 繁體中文; other Chinese → 简体中文;
  Japanese → 日本語; anything else → English.
- The UI font lists the CJK face of the chosen language first (Windows: Yu Gothic UI / Microsoft JhengHei UI /
  Microsoft YaHei UI; macOS: Hiragino Sans / PingFang TC / PingFang SC), so shared Han characters take the
  glyph forms that language expects. Number and date formats keep following the system.
- Every user-visible string has a translation in every table, with the placeholders (%1…%9, %n) of its source;
  context entries (QShortcut key names, HomePage, LibraryRail) exist in every table. Qt's key names stay Qt's
  (Return, Enter) except where a table chose its own (zh_CN 回车).
- The zh_TW and ja tables of 2026-12-18 are first drafts; the wording pass (user-friendly thread) rewrites them.

## Acceptance
- A1 The zh_CN, zh_TW and ja tables are in the build, load and translate; English has no table. (self-test
  "F18 A1 …", `runLanguageTables`)
- A2 System maps zh-Hant / zh-TW / zh-HK → zh_TW, zh-Hans / zh-CN → zh_CN, ja → ja, others → en; a chosen language
  wins. (self-test "F18 A2 …")
- A3 Settings offers the five choices. (self-test "F18 A3 …", FREEZE H01 run)
- A4 Every string is translated in every table with matching placeholders. (`tools/check-i18n.py`, CI)
- A5 The text and layout checks pass in zh_TW and ja at 1× (labels fit, no clipped units). (CI text scenario
  `zh_TW 1`, `ja 1`)
- A6 A real window in each language draws CJK text in that language's glyph forms. (HV, Mac and Windows testers)
