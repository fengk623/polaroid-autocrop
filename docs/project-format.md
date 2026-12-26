# Project, sidecar and template formats

All files: UTF-8 JSON, LF, 2-space indent, keys in lower camelCase. Unknown keys are preserved on save
(forward compatibility within a major schema). Coordinates follow RFC-0002.

## 1. Project `*.fkproj` — schema `fk.project/1`
```json
{
  "schema": "fk.project/1",
  "projectId": "uuid", "name": "Summer 2026", "createdAt": "ISO-8601", "modifiedAt": "ISO-8601",
  "app": {"name": "FrameKeeper", "version": "0.5.0"},
  "settings": {"expectedCount": 4, "autoCount": true, "safetyMarginPx": 1.0, "exportDefaults": {},
               "colorPolicy": "keep"},
  "scans": [{
    "scanId": "uuid", "path": "/abs/path/scan01.tif", "relPath": "../scans/scan01.tif",
    "fingerprint": {"size": 0, "mtime": "ISO-8601", "quickSha256": "hex", "fullSha256": null},
    "info": {"width": 0, "height": 0, "channels": 3, "bits": 16, "compression": "lzw",
             "dpiX": 1600, "dpiY": 1600, "iccDescription": "…", "iccSha256": "hex"},
    "detection": {"at": "ISO-8601", "expectedCount": 4, "autoCount": true, "warnings": [], "proxyScale": 7.0},
    "view": {"rotation": 0},
    "items": [{
      "itemId": "uuid", "index": 1, "label": "P01", "filmType": "polaroid_600",
      "outer": {"kind": "quad", "points": [[x,y],[x,y],[x,y],[x,y]], "source": "auto", "cornerRadiusPx": 0},
      "inner": {"kind": "ellipse", "center": [x,y], "rx": 0, "ry": 0, "angle": 0, "source": "manual"},
      "upright": 0, "uprightSource": "auto", "confidence": 0.93, "reasons": [], "reviewed": false, "excluded": false,
      "edits": [{"editVersionId": "uuid", "version": 1, "path": "…_P01_EDIT_v001.tif",
                 "sidecar": "", "exportedAt": "ISO-8601",
                 "relinked": {"path": "…", "sha256": "hex", "matchedBy": "file_hash+embedded_ids+content",
                              "at": "ISO-8601",
                              "transform": {"rotate": 2, "rotateSource": "content", "scale": false,
                                            "lowerDepth": false, "contentScore": 0.97, "gradedSize": [w, h],
                                            "iccSource": "export", "iccSha256": "hex"}}}],
      "composite": {"mask": {"mode": "feather", "width": 0.05, "unit": "mm"}, "strokes": [],
                    "lastOutput": null},
      "history": {"undo": [], "redo": []}
    }]
  }],
  "exportRecords": [{"schema": "fk.sidecar/1", "editVersionId": "uuid", "…": "same fields as §4"}],
  "iccProfiles": [{"sha256": "hex", "description": "Adobe RGB (1998)…", "data": "base64 of the ICC bytes"}]
}
```
`items[].index` and `label`: the position given at the first detection (P01, P02…). Since F17 (H2, U039b)
detecting a scan again keeps the index, label and id of every print found again and gives new prints the
smallest free index, so indices can have gaps; versions before read such projects unchanged (RFC-0004
§Re-detection).
`items[].perspective` (since 1.0.0-rc.3, optional, written only when true): the print was photographed at an
angle and its exports are corrected to the card's own proportions, whatever the export geometry. Absent = false;
older versions keep the key and export the print as before.

`items[].uprightSource` (since 1.0.0-rc.3, M-10, RFC-0004 §Re-detection): where the print's `upright` came
from — `auto` (detection gave it) or `manual` (the user turned the print: Turn This Print Upright). Detecting the
scan again gives an automatic upright the new detection's upright; a manual one is kept unless the user ticks
"also replace what was edited by hand", which makes it automatic again. Undo restores both fields.
Absent (files written before the key existed) = `auto`. Why not `manual`, or a guess: the file holds nothing that
tells a turn by hand from what detection gave (the detected upright was never stored), and "differs from what
detection finds now" is exactly what a wrong upright of an older detector looks like (M-10: an Instax Mini kept a
180° that the improved detector no longer finds), so a guess would keep the very errors detecting again is meant
to fix. Reading it as `auto` costs at most one hand turn of an older project, only when the user detects that scan
again, as part of that print's re-detection undo step (Undo turns it back) — and only once: the key is written on
the next save. Earlier versions keep the key verbatim (unknown keys, FK-014); a print turned by hand in such a
version keeps the key it had, so detecting that scan again in this version may give it the detected upright.
`exportRecords` (since 0.6.0-alpha.3, UX-07): one record per export, with exactly the fields of a sidecar (§4):
the exported geometry snapshot, sizes, bit depth, ICC, file name and SHA-256, content signature. Relinking takes
the geometry from here, so no `.fk.json` is needed beside the graded file. `edits[].sidecar` is empty unless the
portable sidecar option is on. Records of a schema this version cannot read are kept verbatim.
Compatibility: `exportRecords` is a new **top-level** key in the same schema `fk.project/1`. Versions before
0.6.0-alpha.3 preserve unknown top-level keys verbatim, so they open, edit and save such projects without losing the
records (they just do not use them). Opening an older project imports the readable sidecar files of its exports
into `exportRecords` (saved with the next save), so those exports keep relinking after their sidecars are gone.
`edits[].relinked.transform` (since 0.6.0-alpha.5, FK-002): the transform the user confirmed when relinking —
`rotate` = 90° clockwise turns from the export to the graded file (undone when compositing), `rotateSource`
none/content/user, `scale` (resampling to the export size confirmed), `lowerDepth`, `contentScore`, `gradedSize`.
Preview and output use it as stored. Absent (relinks of earlier versions; earlier versions drop it on save): the
turn is taken from the picture only when unambiguous. `matchedBy` lists the supporting evidence since 0.6.0-alpha.4
(older values: `xmp`, `sidecar`, `file_name`).
`settings.output` (since 0.6.0-alpha.8, FK-008): the output parameters (geometryMode, applyUpright, finalMode,
finalFormat, finalBits, mask and frame settings, writeSidecar, jpegQuality) as a JSON object; absent in older
projects (the app keeps its current parameters). Backups and recovery snapshots: RFC-0017.
`fingerprint.fullSha256` (FK-007): written at import since 0.6.0-alpha.7 (added when a scan of an older project is
opened); with it every change of the scan file is detected before output. `transform.gradedIccSha256` (since
0.6.0-alpha.7): the graded file's embedded profile at relink, to tell a re-grade from a re-profiled file.
`iccProfiles` and `transform.iccSource`/`iccSha256` (since 0.6.0-alpha.6, FK-003): how the colours of a graded
file without a usable embedded profile are read (export/scan/srgb/adobe_rgb/file), confirmed by the user; the
profile bytes are stored once per SHA-256 (verified on load) so the choice survives a missing profile file or scan.
Manual alignments (since 0.6.0-alpha.4, RFC-0006 §New alignment): a record with `"origin": "manual_alignment"`
places a graded file on a print that has no export in this project. It has no `exportedAt`; `file` is the graded
file; its geometry is the print's current Inner (pixel crop or straightened); `version` is the print's next version
and a matching `edits[]` entry has an empty `path`. `origin` is absent on export records (absent = export).
`detection.autoCount` and `settings.autoCount` (since 0.7.0-alpha.1, UX-01, RFC-0004 §Print count): the scan is
counted automatically (no count warning); `detection.expectedCount` is the manual count, kept while automatic.
`settings.autoCount`/`expectedCount` are the defaults for scans added to the project. Absent in older projects:
their scans keep the manual count they were detected with (`autoCount` false); the project default for new scans
is automatic. Earlier versions ignore both keys (and drop them on save): they show the stored warnings and use
`expectedCount` when detecting again.
`composite.mask` (since 0.7.0-alpha.5, UX-08, RFC-0007 §Natural blend): the print's own mask — `mode`
(`hard_edge` / `feather` / `preserve_edge`), `width` (feather ramp or inset) and `unit` (`mm`, converted with the
scan's DPI when compositing, or `px`). `null` or absent (older projects; their `maskMode`/`featherPx`/
`preserveEdgePx` placeholders are ignored as before) = the print composites with the project's output settings
(`settings.outputs` maskMode / featherPx / preserveEdgePx, px), as it did. Earlier versions ignore the key.
`colorReadAs` on a scan (since U066, F12): how this scan's colors are read when the file has no profile —
"srgb", "display_p3", "adobe_rgb", "prophoto" or "none"; written only when chosen (absent = the app's "untaggedAs"
setting, default sRGB). Earlier versions keep it as an unknown key. `settings.colorPolicy` (U066) is "working"
(follow the working color space, the new default), "keep_scan", "convert_srgb", "convert_p3", "convert_adobe",
"convert_prophoto" or "untagged"; "keep" of earlier projects is read as "working" (the same result while the working
space is Follow the scan). Earlier versions read the new values as "keep".
`captureSource`, `reduceGlare` and `correctPerspective` on a scan (since U067, RFC-0019): where the file comes from, as chosen by the user —
"scan", "copy" (photographed square on) or "phone" (hand-held); absent = not chosen, handled as a scan. A value this
version does not know is kept. `reduceGlare` is `true` when reflected light is taken out of the pictures in previews
and exports, absent otherwise; the file itself is never changed. `correctPerspective` is `false` when the user turned the
correction off for a phone photo, absent otherwise. `glareMarks` (absent when empty) lists the places the user marked
as reflections, each an ellipse as in `outer`/`inner` (`kind`, `center`, `rx`, `ry`, `angle`; scan coordinates): then
reflected light is taken out only there. `glareStrength` (0–1, absent = 1, only with `glareMarks`) is the share of it that is taken out.
Earlier versions keep the five as unknown keys.
`view.rotation` (since 0.7.0-alpha.4, UX-04, RFC-0011 §Whole-scan rotation): the whole-scan view, quarter turns
clockwise 0–3 (other integers are taken modulo 4, anything else = 0). Display only: every boundary stays in the scan
file's coordinates and the scan file is never rewritten; exports use it only when uprights are off
(`exportTurns`). Absent in older projects = 0. Earlier versions ignore it (and drop it on save): the scan shows
unturned, nothing else changes.
`library` on scans and prints (since 0.8.0-alpha.1, UX-05, RFC-0018 §2; `capturedAt` since 0.8.0-alpha.3: a
scan's EXIF capture time, ISO-8601 without zone, "" = unknown — never the scan date; `editedAt`/`editCount` are
recorded by every undoable edit of a print in a library): `rating` (0–5), `pick` (`none` /
`picked` / `rejected`), `colorLabel` (`none` / `red` / `yellow` / `green` / `blue` / `purple`), `textLabels`
(strings), `manualOrder` (0 = not placed), `addedAt` (when it entered a library — never a capture date),
`editedAt`, `editCount`. Written only when something is set, as the whole object; absent = nothing set. Values
out of range are read safely (rating clamped, counts ≥ 0); unknown pick or colour values are kept as read.
Earlier versions keep the object verbatim (unknown keys). `relPath` is written with `/` since 0.8.0-alpha.1;
a `\` path written by earlier Windows versions still resolves everywhere. On Windows the absolute `path` of a
scan, an edit and a library source is stored in one form (U039a, A-L-M9: `/` separators, upper-case drive
letter, no trailing separator; `normalizePathText`); `C:\…` written by earlier versions is read into that form,
and paths are compared without regard to the separator or ASCII case. macOS and Linux paths are unchanged.
Save: write `name.fkproj.fk-tmp-<rand>` → flush, close and fsync, each checked (any failure keeps the previous
file, U039a A-L-M2) → rename over `name.fkproj`; previous file copied to `name.fkproj.bak` first. Load failure →
offer `.bak`. Temp files of ours (`*.fk-tmp-` + 8 of `[a-z0-9]`) untouched for 24 h are removed from a folder
the first time this process writes into it (A-P-R3).

## 2. Migrations and compatibility
`v1` is the first and only schema so far: every version has added keys, none has changed or removed one in a way
an earlier version cannot read, so no migration step exists yet (a future `fk.project/2` adds `migrate_v1_to_v2`
and opens in earlier versions read-only, `Project.NewerSchemaOpensReadOnly`).

### Compatibility (FK-014, since 0.7.0-alpha.15)
- **Files of earlier releases open here.** `tests/data/compat/v0.5.0/` and `tests/data/compat/v0.6.0-alpha.1/`
  hold a project, an export record (sidecar) and a template written by those releases' own code
  (`tools/compat/make-fixtures.sh` builds their core and `tools/compat/fixtures.cpp`); `test_compat`
  (`Compat.OpensProjectsFromEarlierReleases`, `Compat.ExportRecordsFromEarlierReleasesStillRelink`,
  `Compat.TemplatesFromEarlierReleasesOpen`) opens them, checks every field, saves and reopens. The per-print
  placeholders those releases wrote (`composite.maskMode`, `featherPx`, `preserveEdgePx`) are dropped on save.
- **What a later version adds survives here.** Unknown keys are kept at every level — the project, `settings`,
  each scan, each print, each export record, and inside their nested objects (`detection`, `view`, `outer`,
  `composite`, `mask`, `geometry`, …) — and written back unchanged; a key this version writes keeps this version's
  value (`Compat.KeysOfLaterVersionsSurviveOpeningAndSaving`). Not kept: unknown keys inside list entries (edit
  versions, mask strokes). So a rollback to this version, a save, and an upgrade again lose nothing.
- **`app.version`** names the version that last saved the file (`Project::savedBy`). When it is later than the
  running version, the project opens normally and the app says so (self-test "FK-014 a project last saved by a
  later version …").
- **Rollback to the earlier releases** (measured: `tests/data/compat/rollback-v0.6.0-alpha.1/`, this version's
  project opened and saved by 0.6.0-alpha.1, `Compat.WhatARollbackToTheLastReleaseKeeps`): 0.5.0 and
  0.6.0-alpha.1 keep unknown keys at the top level only. Kept: scans, prints, boundaries, uprights, review
  states, edits and relinks, export records, chosen ICC profiles. Lost and back to their defaults:
  `settings.autoCount`, `settings.output`, `detection.autoCount`, `view.rotation`, `composite.mask`,
  `edits[].relinked.transform`. Upgrading again then shows: scans counted manually, no rotation, prints using the
  project's mask, relink turns decided again from the picture, output settings as currently set in the app.

## 2a. Library `<Name>.fklibrary/` — schema `fk.library/1` (since 0.8.0-alpha.1, RFC-0018, UX-05)
A normal folder (not a macOS package):
```
Summer 2026.fklibrary/
  library.json            fk.library/1: libraryId, name, cover, sources[{path, relPath}], sort{}, createdAt,
                          openedAt, modifiedAt, counts{scans, prints} (since 0.8.0-alpha.2, written at each
                          save, for the home page), app{name, version}; unknown keys kept
  library.json.bak        the previous library.json
  catalog.fkproj          fk.project/1 — the library's content, read and written like any project
  catalog.fkproj.bak      the previous good catalog (a damaged one never replaces it)
  backups/catalog-YYYYMMDD-HHMMSS.fkproj   history: a copy of the catalog as saved, at most one per hour, ten kept
  library.lock            fk.lock/1 {pid, host, user, app, token, startedAt, heartbeatAt} while an app writes it
  cache/                  rebuildable data only; deleting it costs time, nothing else (cover.jpg: the home
                          page card's picture, written when the library is saved; thumbs/<id>-<key>.jpg:
                          the grid's thumbnails since 0.8.0-alpha.3, the key a hash of the scan's content and
                          the print's Outer and upright, so a changed boundary never shows an old picture)
```
- Scans and graded files are referenced (absolute path, `relPath` from the library folder, fingerprint), never
  copied, moved or deleted. A library moved together with its scans still finds them.
- Save order: catalog (atomic, `.bak`), then the history entry, then `library.json` (atomic, `.bak`), which never
  names a print or scan the catalog does not contain (`cover`).
- A later `fk.library/N` or `fk.project/N` opens read-only. Unknown keys of `library.json` are kept.
- Damaged catalog: the readable copies (`.bak`, `backups/`) are offered, the most recently saved first; restoring
  moves the damaged file aside as `catalog.fkproj.damaged-<UTC>`. Damaged `library.json`: its `.bak`, else
  rebuilt from the catalog.
- Lock: a second app instance opens the library read-only and names the holder; a lock not renewed for 3 minutes
  (30 minutes while its process still runs on the same computer: App Nap), or left by an ended process on the
  same computer, is taken over only after asking. A process id now held by a process that started after the lock
  was written counts as ended. A lock left by an ended process of the same computer and the same user (a crash,
  a restart) is taken over without asking (M-6).
- Old projects are imported as a copy ("Import Project into New Library"): the `.fkproj` and its `.bak` are only
  read; the catalog keeps the project id, the library gets its own id; a failed import leaves nothing behind.
- Recovery snapshots of a library are keyed by its library id and reopen the same library.
- Home page (U019): the app lists the libraries it opened (setting `recentLibraries`) and reads only
  `library.json` for each card.
- Library workspace (U020): `sort` in `library.json` holds the sort of each list, `{"prints": {"key",
  "descending"}, "scans": {…}}` (keys: `fk::librarySortKeyName`), written when it changes (only `library.json`). Opening a library for writing sets `openedAt` (only `library.json` is written);
  renaming changes `name`, never the folder, and is refused while another instance holds the lock.

## 3. Template `*.fktemplate.json` — schema `fk.template/1`
```json
{"schema": "fk.template/1", "templateId": "uuid", "name": "4-up jig", "createdDpi": 1200,
 "scanSize": [10200, 14040],
 "slots": [{"index": 1, "filmType": "polaroid_600",
            "outer": [[u,v],[u,v],[u,v],[u,v]], "inner": {"kind": "quad", "points": [[u,v],…]}}]}
```
`u,v` are fractions of the scan width/height.

## 4. Sidecar `*.fk.json` — schema `fk.sidecar/1` (optional since 0.6.0-alpha.3)
Written next to an export only when Settings ▸ "Also write a portable sidecar" is on. The same object is always
stored in the project's `exportRecords`.
```json
{"schema": "fk.sidecar/1", "projectId": "uuid", "scanId": "uuid",
 "scanFingerprint": {"size": 0, "quickSha256": "hex"}, "scanFile": "scan01.tif",
 "itemId": "uuid", "editVersionId": "uuid", "version": 1, "label": "P01",
 "inner": {}, "outer": {}, "geometry": {"mode": "pixel_crop", "upright": 1, "angle": 0.0, "scale": 1.0,
   "outToScan": [9 numbers], "scanToOut": [9 numbers], "sourceRect": [x,y,w,h]},
 "sourceSize": [w,h], "exportSize": [w,h], "bits": 16, "channels": 3,
 "icc": {"description": "…", "sha256": "hex"}, "dpi": [1600, 1600],
 "file": {"name": "…_P01_EDIT_v001.tif", "sha256": "hex"},
 "signature": "base64 of 4096 float32",
 "software": "FrameKeeper 0.5.0", "exportedAt": "ISO-8601",
 "origin": "manual_alignment (project records only; absent for exports)"}
```

## 5. XMP written into exports
Namespace `fk` = `https://github.com/fengk623/polaroid-autocrop/ns/1.0/`:
`fk:ProjectID`, `fk:ScanID`, `fk:ItemID`, `fk:EditVersionID`, `fk:Version`, `fk:FrameMode`
(`real_scan` | `synthetic` | `image_area`), plus `xmpMM:DocumentID = uuid:<editVersionId>`,
`xmpMM:InstanceID = uuid:<random>`.
