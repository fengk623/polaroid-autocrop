# FrameKeeper design spec: pro-tool polish in the manner of current catalog/raw editors

Status: proposal (research + spec, no code changed) · Date: 2026-12-15 · Scope: `app/qml/*` of
`/home/claude/polaroid-autocrop` as read on this date.

**IP rule.** This spec takes only general, widely shared interaction and layout principles from two
reference apps (a catalog-based raw editor from one vendor, a tethering/raw editor from another; both are
named below only to cite sources). FrameKeeper copies no icon, logo, product or feature name, brand colour,
artwork, screenshot, string or keyboard-map document from them. Every value below is FrameKeeper's own and
was chosen against its own needs (white-framed instant prints, two languages, a teal brand accent). Where a
convention is a de-facto industry standard (0–5 ratings, P/X/U flags, 6–9 colour labels, G/E grid/loupe),
FrameKeeper already follows it, and that is fine: function keys are not identity. Do not name the reference
apps in any user-facing string; code comments such as `Main.qml:144` ("as in Lightroom") may stay but should
be neutral ("industry-standard keys") in new code.

---

## 0. Sources

Lightroom Classic (Adobe HelpX, current pages):
- L1 Workspace basics — https://helpx.adobe.com/lightroom-classic/desktop/workspace/workspace-basics.html
- L2 Set Library view options — https://helpx.adobe.com/lightroom-classic/desktop/viewing-photos/setting-library-view-options.html
- L3 Keyboard shortcuts — https://helpx.adobe.com/lightroom-classic/desktop/introduction-to-lightroom-classic/keyboard-shortcuts.html
- L4 Browse and compare photos — https://helpx.adobe.com/lightroom/help/browse-compare-photos.html
- L5 View photos (loupe, navigator, zoom) — https://helpx.adobe.com/lightroom/help/view-photos.html
- L6 Find photos in the catalog (Library Filter bar) — https://helpx.adobe.com/lightroom-classic/desktop/organize-photos-in-lightroom-classic/finding-photos-catalog.html
- L7 Preferences (Interface: end marks, panel font size, lights-out, background fill) — https://helpx.adobe.com/lightroom/help/setting-preferences-lightroom.html
- L8 Community: selection shades too similar — https://community.adobe.com/t5/lightroom-classic-ideas/p-shades-of-grey-for-different-selection-states-are-not-different-enough/idi-p/12249185
- L9 Community: panels fixed dark, text contrast too low — https://community.adobe.com/t5/lightroom-classic-discussions/how-do-you-change-the-color-of-the-side-panels-in-lr-classic/td-p/9901943 and https://community.adobe.com/t5/lightroom-classic-discussions/how-to-return-the-program-s-light-gray-interface-to-18-gray/m-p/15552385

Capture One (support.captureone.com and press, current pages):
- C1 Interface overview (tool tabs, cursor tools, viewer, browser) — https://support.captureone.com/hc/en-us/articles/360002468797
- C2 Customising the workspace (tools left/right, floating tools, pinned vs scrolling area) — https://support.captureone.com/hc/en-us/articles/360002491618
- C3 Preferences: appearance (viewer background shades, selected-variant border white) — https://support.captureone.com/hc/en-us/articles/360002484197
- C4 Browser overview (filmstrip / grid / list) — https://support.captureone.com/hc/en-us/articles/360002474018-The-Browser-overview
- C5 Browser modes (labels Off / Edit / Status, toolbar, place below) — https://support.captureone.com/hc/en-us/articles/360002469797-The-Browser-modes
- C6 Thumbnails (zoom slider, status icons: offline, processing cog, warning, read-only) — https://support.captureone.com/hc/en-us/articles/360002474238-Thumbnails
- C7 Primary and selected variants (thicker border = primary, thin white = selected) — https://support.captureone.com/hc/en-us/articles/360002481917-Primary-and-selected-variants
- C8 Community: thin white selection outline invisible on white backgrounds — https://support.captureone.com/hc/fr/community/posts/360012110957-thin-white-thumbnail-outline-in-grid-view-is-really-bad
- C9 Reset behaviour (tool reset icon, Cmd/Ctrl+R, undo after reset) — https://support.captureone.com/hc/en-us/articles/360002481077
- C10 Tool header icons (auto, copy/apply, reset with Alt-hold = temporary before view, presets, "…" action menu) — https://blog.thomasfitzgeraldphotography.com/blog/2021/8/capture-one-beginners-understanding-capture-one-tool-panel-icons
- C11 Hotkeys (`.` 100 %, `,` fit, F full screen, viewer background via Shift+digits) — https://support.captureone.com/hc/en-us/articles/360003399778-What-are-the-hotkeys-in-Capture-One
- C12 Tips (Cmd/Ctrl+B browser, Cmd/Ctrl+T tools, layout toggles) — https://www.captureone.com/blog/11-1-tips-tricks-capture-one
- C13 2022 Tool Panel redesign: bigger icons, optional labels, fewer tabs — https://www.imaging-resource.com/news/capture-one-announces-major-update/

"Observed" below marks a convention from hands-on familiarity that the cited pages do not state; treat
observed values (especially grey levels) as approximate.

---

## 1. What the two references do (research summary)

### 1.1 Palette and surfaces
- Both run a fixed, **neutral (zero-chroma) dark grey** chrome; the reference catalog app's panel tone
  "is fixed and cannot be changed" (L9). Only the area **behind the image** is user-selectable: background
  fill per window (L7); viewer "different shades of gray, white or black", default "dark neutral" (C3), with
  Shift+digit hotkeys to switch (C11).
- Observed approximate levels: panels ≈ #2B–#3A grey (L* ≈ 17–24), panel/region dividers near-black,
  image surround defaulting to a darker-than-mid grey, grid background slightly darker than cells.
- Lesson from user complaints: chrome text contrast in the catalog app is criticised as too low (L9) and
  its three selection shades as "very difficult to differentiate" (L8). The tethering app's thin white
  selection outline is "invisible" on white backdrops (C8). **FrameKeeper must beat both** because
  instant prints have white frames: a white 1 px outline on a white Polaroid frame vanishes.

### 1.2 Panel structure
- Left panels = sources / navigation; right panels = adjustments / metadata of the active photo; filmstrip
  at the bottom "in every module" (L1). The tethering app puts tools left or right at the user's choice and
  the browser right or below (C2, C5).
- Panels are **collapsible headers**; click toggles; Ctrl/Cmd-click toggles all panels in the group;
  **solo mode** (Alt/Option-click or right-click ▸ Solo) keeps one panel open per side (L1). Right-click
  a header hides that panel (L1). The tethering app adds a pinned area at top vs a scrolling area, floating
  tools, and an "…" action menu per tool (C2, C10).
- Tool headers carry few, consistent affordances on the right: reset (with Alt-hold = temporary
  before view), presets, "…" menu (C10). Reset of a whole image is Cmd/Ctrl+R and is undoable (C9).
- Hide/show: Tab = side panels, Shift+Tab = all panels, T = toolbar, F5–F8 individual regions (L3);
  Cmd/Ctrl+B browser, Cmd/Ctrl+T tools (C12). Edge auto-hide modes exist (L1, C5).

### 1.3 Workspace switch
- Catalog app: a text **module picker** at the top right, Ctrl+Alt/Cmd+Opt+1–5, hideable (F5) (L1, L3).
  Tethering app: no module switch; tool tabs instead (C1, C13). Both expose the switch as plain text or
  icon tabs with one strong "active" state and dim inactive items, not as a boxed segmented control.

### 1.4 Grid, cells, selection
- Grid cells: compact vs expanded styles, J cycles (L2, L3); index number, flags top-left, badges in the
  thumbnail corner, rating footer; option "show clickable items on mouse over only"; option to **tint cells
  with the colour label** (L2). Badges toggle with a shortcut (L3).
- Selection: selected = **thin white border + lighter cell**, active = **lightest cell** (L4); the
  tethering app: selected = thin white border, primary = thicker border (C7). Both are criticised (L8, C8).
- Thumbnail size: slider in the browser toolbar (C5, C6) / toolbar menu (L5).
- Status per thumbnail as small corner icons: offline (?), processing cog, warning (!), read-only (C6).
- Labels shown under thumbnails can be Off / Edit / Status (C5).

### 1.5 Loupe / single view, overlays, navigator
- Loupe toggles two zoom levels (Fit/Fill ↔ 1:1) by click or Space; Ctrl/Cmd +/− cycle levels; held
  Space = temporary zoom; Navigator always shows the whole image with a frame for the visible area (L5).
- Info overlay with two configurable sets, `I` cycles; "show briefly when photo changes"; loading messages
  as overlay (L2, L5). Lights-out `L` dims all chrome (L1, L3).
- Tethering app: `.` = 100 %, `,` = fit (C11).

### 1.6 Rating, labels, flags (keyboard-first)
- 0–5 stars, 6–9 red/yellow/green/blue, P/X/U; **Shift+key = set and go to next** (L3).
- Arrow keys = previous/next photo; ratings apply to all selected in grid but only the active photo in
  loupe/filmstrip (L4).

### 1.7 Sliders and numeric fields
- Double-click the slider *name* resets it; Up/Down (+/−) small steps, Shift larger; `.`/`,` move between
  controls (L3). Tethering app: reset per tool, temporary before view on Alt-hold (C10).

### 1.8 Status and noise control
- Busy state shown in one place (the catalog app's activity monitor over the top-left identity area, L1)
  plus per-thumbnail cogs (C6). No modal spinners for background work.
- Noise is kept down by: hover-only affordances (L2), collapsible and soloed panels (L1), toggleable
  toolbar/badges/overlays (L1–L3), a filter bar that can be fully closed ("None") (L6), and tool tabs
  with fewer, larger icons (C13).

---

## 2. Design principles for FrameKeeper (one line each)

1. **The print is the brightest thing on screen**: chrome is zero-chroma dark grey; colour in the chrome
   means state (accent = current/focus, red = error, label colours = user labels), never decoration.
2. **One place per fact, one way per action**: a command shown in three places is noise; menus +
   shortcuts + one visible button.
3. **Keyboard first, mouse equal**: every frequent action has a single key, Shift+key advances, and the
   screen confirms what the key did.
4. **Show less until asked**: collapsed/soloed sections, hover-only cell controls, toggleable overlays,
   explanatory prose in tooltips not in panels.
5. **Selection must survive white frames**: every selected/current state is shown by a fill change *and*
   a ring with a dark gap, never by a thin light outline alone.
6. **Same object, same look everywhere**: a print cell, a star, a label swatch, a status badge look
   identical in grid, filmstrip, info panel and dialogs.
7. **State is always visible, never modal**: background work shows progress in a fixed status spot in
   both workspaces; errors stay until dismissed; nothing blocks unless data is at risk.
8. **Tokens, not literals**: every colour/size from `Theme.qml`, light and dark mapped 1:1.

---

## 3. Design tokens

Values are FrameKeeper's own. Contrast ratios computed (WCAG 2.x) against the surface they sit on.
"Current" = `app/qml/Theme.qml` today. Rename suggestions keep old names as aliases to avoid churn.

### 3.1 Dark theme (default)

| Token | New value | Current | Use | Note |
|---|---|---|---|---|
| `lineRegion` | `#141414` | `#17181A` | hairline between regions | zero chroma |
| `surfaceWell` | `#1E1E1E` | `#1B1C1F` | wells, empty thumbnail, navigator | |
| `surfaceGrid` (new) | `#202020` | (used `surfaceWell`) | library grid / home background | darker than cells |
| `surfacePanel` | `#2A2A2A` | `#2A2B2E` | rails, top bar, filmstrip, dialogs | drop the cool cast (B−R = 4 today) |
| `surfacePanelHeader` (new) | `#303030` | — | section header band | +6 L over panel, quietly separates sections |
| `cellFill` (new) | `#2C2C2C` | `surfacePanel` | grid/filmstrip cell resting | |
| `cellHover` (new) | `#343434` | `hoverOverlay` | cell hover | |
| `cellSelected` (new) | `#3C3C3C` + 1 px `#8A8A8A` border | `selectionFill #2C4949` | selected, not current | border 3.3:1 vs fill |
| `cellCurrent` (new) | `#474747` + 2 px `accent` ring, 1 px `#101010` gap outside the thumbnail | 2 px accent border | active/current | gap keeps the ring visible on white frames |
| `controlFill` | `#383838` | `#3B3C40` | fields, combos, secondary buttons | |
| `controlHover` (new) | `#404040` | overlay 6 % | | explicit for predictability |
| `selectionFill` (lists) | `#2D4644` | `#2C4949` | selected list row + 3 px accent bar | keep the brand tint for lists far from images |
| `surfaceCanvas` | **user choice**, default `#4D4D4D` | `#5B5C5F` | edit canvas + single view surround | options §4.9: `#000000`, `#262626`, `#4D4D4D`, `#777777` (≈ L* 50), `#B3B3B3` |
| `textPrimary` | `#EDEDED` | `#F0F1F3` | titles, values | 12.3:1 on panel |
| `textSecondary` | `#B4B4B4` | `#C6C8CD` | labels | 6.9:1 on panel, 5.5:1 on `#3A3A3A` |
| `textTertiary` | `#9A9A9A` | `#9B9EA4` | notes, units, captions | 4.7:1 on header band, ≥ 4.8:1 on panel |
| `textDisabled` | opacity 0.38 (keep) | 0.38 | | |
| `accent` | `#35B5A8` (keep, brand) | same | current, focus, primary button, active tool | 5.7:1 on panel |
| `onAccent` | `#0B1A19` (keep) | same | text on accent | 7.1:1 |
| `focusRing` (new alias) | `accent`, 2 px, 1 px offset | inline | every focusable control | |
| `lineSection` | `#3A3A3A` | `#38393D` | hairline between sections | |
| `error` / `warning` | keep `#FF8E80` / `#F2C744` | same | | |
| `ratingStar` (new) | `#D6D6D6` filled, `#6B6B6B` empty | `warning` yellow | stars | neutral: yellow stars read as warnings and compete with label yellow |
| `labelRed/Yellow/Green/Blue/Purple` (new) | `#E5484D` `#E8C547` `#46B96A` `#4C8DF6` `#A36EF2` | literals in `LibraryCell.qml:30`, `LibraryInfo.qml:140` | colour labels | tokenise; shift yellow/green/blue slightly off the overlay colours (`#F2C744`, `#38C172`, `#3D8BFF`) so a label never reads as "inner/relinked/outer" |
| `labelTint` (new) | label colour at 18 % over `cellFill` | — | optional cell tint | |
| `badgeFill` | `#2A2A2A` at 85 % (keep rule) | same | canvas badges | |
| `scrim` (new) | black 55 % gradient | literal in `Filmstrip.qml:107` | badge row on thumbnails | |
| overlay colours | unchanged | CONTRACT §4 | canvas | normative, do not touch |

### 3.2 Light theme mapping (same roles)

| Token | Light | Note |
|---|---|---|
| `lineRegion` | `#B8B8B8` | |
| `surfaceWell` | `#D6D6D6` | |
| `surfaceGrid` | `#D0D0D0` | |
| `surfacePanel` | `#E8E8E8` | |
| `surfacePanelHeader` | `#DEDEDE` | |
| `cellFill` / `cellHover` / `cellSelected` / `cellCurrent` | `#E2E2E2` / `#D9D9D9` / `#CBCBCB` + 1 px `#6E6E6E` / `#BDBDBD` + 2 px accent ring, 1 px `#FFFFFF` gap | |
| `controlFill` / `controlStroke` | `#FFFFFF` / `#BDBDBD` | |
| `selectionFill` | `#CCDDDB` | |
| `surfaceCanvas` default | `#8C8C8C` (user choice list identical) | |
| `textPrimary` / `textSecondary` / `textTertiary` | `#1C1C1C` 13.9:1 / `#474747` 7.6:1 / `#5E5E5E` 5.3:1 (4.8:1 on header) | |
| `accent` / `onAccent` | `#0B6F66` 4.9:1 / `#FFFFFF` | keep |
| `ratingStar` | `#3A3A3A` filled, `#A6A6A6` empty | |
| label colours | same hues, 10 % darker for 3:1 on `#E2E2E2` | |

### 3.3 Type scale (px at 100 %; system UI font; weights 400 and 600 only)

| Token | Size | Weight | Use |
|---|---|---|---|
| `fontCaption` | 11 | 400 | units, notes, counts, cell subtitles |
| `fontBadge` | 11 | 600 | badges, chips |
| `fontBody` | 12 | 400 | labels, values (tabular figures for numbers) |
| `fontSectionTitle` | 12 | 600 | section headers (Title Case in English; no ALL CAPS — breaks parity with Chinese) |
| `fontRailTitle` | 13 | 600 | rail header ("Item P02") |
| `fontWorkspace` (new) | 13 | 600 active / 400 inactive | workspace switch |
| `fontDialogTitle` | 15 | 600 | dialog titles, empty-state titles |
| `fontPageTitle` (new) | 20 | 600 | home page title (replaces `fontDialogTitle + 4`, `HomePage.qml:27`) |
| `fontDisplay` (new) | 40 | 600 | cover monogram (replaces literal 44, `HomePage.qml:92`) |
| `fontHud` (new) | 15 | 600 | on-image confirmation ("★★★", "Rejected") |

Never below 11 px (Chinese glyphs). Optional "Larger interface text" setting = +1 px on every token
(the catalog app offers a panel font-size preference, L7).

### 3.4 Spacing, radius, sizes

- Spacing scale: **2, 4, 6, 8, 12, 16, 24, 32**. Section body inset 14 → **12** (aligns with rail header
  inset 12). Row pitch 30 → **28** (control 24 + 4) for denser rails; list row 26 (keep).
- Radius: regions 0; thumbnails and cells **2** (photo-like, not card-like; today 6 in `LibraryCell.qml:34`);
  controls 4; dialogs, toasts, home cards 6; badges height/2.
- Icon sizes: **12** inline (chevrons, combos), **14** badges/status on thumbnails, **16** header and button
  icons, **18** toolbar tools, **40** empty states (today 48). Stroke 1.5 at 16–18, 1.4 at 12–14. Keep the own
  24-unit line set in `Icon.qml`; add `star`, `starOutline`, `flag`, `reject`, `label`, `filter`, `sort`,
  `thumbSize`, `activity` drawn in the same style.
- Section header 28 (keep). Rail header 40 (keep). Library bar 36. Filmstrip 120 default, resizable 96–200.

---

## 4. Component-by-component changes

Format per item: **Current** (file:line) · **Proposed** · **Why** (reference convention) · **Benefit** ·
**Rank** (impact H/M/L × effort S/M/L). Items marked **LOW** have small benefit; the owner asked not to
spend time on those — they are listed so they are consciously skipped.

### 4.1 Workspace switch
- **Current**: a boxed `Segmented` ("Library | Edit Photos") inside each left rail's header —
  `WorkspaceSwitch.qml:7-13`, placed in `LeftRail.qml:21-25` and `LibraryRail.qml:21-25`. When the
  edit left rail is folded (`Main.qml:285-292`, `showLeftRail`) **the switch disappears**; only G/D remain.
- **Proposed**: render as two text tabs (13 px; active `textPrimary` 600 with a 2 px `accent` underline;
  inactive `textTertiary` 400, hover `textSecondary`), no box. Keep top-left. When the left rail is hidden,
  the same switch moves to the leading edge of the edit `TopBar` (before the tools cluster), so it is
  always on screen. Tooltip "Library (G)" / "Edit Photos (D)" stays.
- **Why**: module pickers are plain text with one strong active state and stay reachable (L1); boxed
  segmented controls are kept for in-panel options.
- **Benefit**: the main navigation never vanishes; less visual weight at the top-left where every eye lands.
- **Rank**: **H × S**.
- **Implemented (U031)**: `WorkspaceSwitch.qml` (text tabs, `fontWorkspace`, 2 px accent underline, focus ring);
  in the edit left rail header, the library rail header, and the edit `TopBar`'s leading edge while the left rail
  is hidden (`Main.qml` sets `showWorkspaceSwitch`). Self-test "U031 the workspace switch is visible with the left
  rail hidden …".

### 4.2 Top bar / toolbars
- **Current (edit)**: `TopBar.qml:52-70` file cluster (Import, Export, Relink) duplicates
  `LeftRail.qml:59-72` (Import…, Folder…, Save, Libraries…) and `LeftRail.qml:291-304` (Batch: Export all,
  Relink, Export finals). Status text + 3 px job bar `TopBar.qml:81-111`.
- **Proposed**: (a) remove the top-bar file cluster (menus + ⌘I/⌘E/⌘⌥I stay; the Batch section keeps the
  visible buttons). This also removes width level 0 of the responsive logic (`TopBar.qml:18-37`). (b) The
  status area becomes a breadcrumb: `scan name › P02 · 4000 × 5000 · 16-bit` in `textSecondary`, and the
  global activity indicator (4.11) on its right. (c) Keep tools, compare/overlays, view switch, zoom.
- **Current (library)**: three stacked bars — toolbar 40 (`LibraryView.qml:31-69`), filter row 36
  (`:71-127`), scope row 32 (`:129-168`) = up to 108 px above the grid; fixed cell size 176×204
  (`:179-180`).
- **Proposed**: one 36 px library bar: `Grid | Single` (icons 16 + text) · `Prints n | Scans n` ·
  scope chips ("Prints of X ✕", "Folder Y ✕") inline · flexible space · count "48 of 120" · sort combo +
  direction · **thumbnail-size slider** (100–320 px, Ctrl/⌘+wheel on grid also changes it) · a
  **Filter** toggle button (icon + dot when any filter active). The filter row opens below only when toggled
  (shortcut `\`, typing-guarded) and has a "Clear" button.
- **Why**: one toolbar, toggleable (T toggles the toolbar, L1); filter bar that can be closed entirely
  ("None", L6); thumbnail size slider in the browser toolbar (C5, C6).
- **Benefit**: −72 px chrome in the library (≈ one more row of thumbnails at 1080p), fewer duplicate
  buttons, users choose density.
- **Rank**: edit file-cluster removal **M × S**; library bar consolidation + size slider **H × M**.
- **Implemented (U031, edit top bar only)**: file cluster removed; Import Scans… (Ctrl/⌘+I) and Relink Graded
  Files… (Ctrl+Alt+I / ⌥⌘I) stay in the File menu, the selection export became File ▸ Export Selected Image
  Areas… (no shortcut, as the button). Levels are now 0 full · 1 compact view switch · 2 no − / +. Breadcrumb
  `scan › P02 · W × H · 16-bit` uses the current print's outer size (the scan's size when no print is current);
  the scan name elides first. Self-test "U031 every removed top-bar action is in a menu with the same shortcut (A8)".

### 4.3 Left and right panels: collapsible section headers
- **Current**: `Section.qml:6-63` — header 28, chevron left, title, note, optional reset; click toggles;
  `expanded` is a plain property (`Section.qml:10`), **not persisted**; no solo, no expand/collapse all,
  no header menu; header has only a hover tint; the left rail has six sections always open except Templates
  (`LeftRail.qml:266`).
- **Proposed**:
  1. Persist `expanded` per `sectionKey` (`ui/v1/section/<key>`).
  2. **Solo mode** per rail: Alt/Option-click a header, or header right-click ▸ "Solo mode"; with solo on,
     opening one section closes the others in that rail. Ctrl/⌘-click = expand/collapse all in the rail.
  3. Header band `surfacePanelHeader`; hairline above stays; reset and "…" icons appear on hover/focus
     only (always visible when the section is modified, as a 6 px accent dot + reset icon).
  4. Header right-click menu: Solo mode · Expand all · Collapse all · Reset this section (when resettable).
  5. Keyboard: header focusable; Space/Enter toggles; Left/Right collapse/expand (tree convention).
- **Why**: collapsible panels with Ctrl/⌘-click all and Alt-click solo (L1); tool headers with reset and
  "…" action menu (C10); hover-only affordances (L2).
- **Benefit**: rails stop scrolling; users keep the layout they set; less chrome per section.
- **Rank**: **H × S**.
- **Status (U032)**: implemented in `Section.qml` — keys `ui/v1/section/<sectionKey>` and `ui/v1/solo/<rail>`
  (the rail is the key up to its last dot); Alt-click again ends solo mode; "Expand all" also ends it (it would
  close the sections again); the menu key / Shift+F10 opens the header menu. Body inset 12, row pitch 28.

### 4.4 Edit left rail contents
- **Current**: `LeftRail.qml` — Project & Files (`:39-73`), Scans (`:75-188`), Detection (`:190-262`),
  Templates (`:264-289`), Batch (`:291-304`), Jobs (`:306-373`).
- **Proposed**: drop the buttons in Project & Files except a compact path line (menus cover save/open);
  Scans section becomes the default "pinned" section at the top with its list height draggable (already in
  `ui-reference` §2.2 but not built — `scanList` is capped at 312 px, `:93`); Jobs moves to the global
  activity popover (4.11); warnings in Detection (`:237-247`) use an icon + one line, details in tooltip.
- **Why**: sources/what on the left, pinned vs scrolling tool areas (C2), less inline prose.
- **Benefit**: the scan list — the thing used most — gets the space.
- **Rank**: **M × S**.
- **Implemented (U031)**: Project & Files is one line (name, then the saved path in `textTertiary`, full path in
  the tooltip; "unsaved" stays the section note). Decision on Import…: not kept — the File menu (⌘I), drag and
  drop and the empty canvas's "Import Scans…" button cover it, and a fourth visible Import entry would break
  "one visible button per action"; the Scans empty text names File ▸ Import Scans… and its shortcut. Jobs section
  removed (activity popover, §4.11). Scans pinning and Detection warnings are not part of U031.

### 4.5 Right rail (Item)
- **Current**: header "Item P01" + scan name (`RightRail.qml:43-67`), `WorkflowSteps` (`:69-74`), centred
  `Segmented` tabs Boundaries/Export/Return (`:75-81`), 11 sections; label column fixed 96 (`:16`).
- **Proposed**: tabs stretch to the rail width (equal segments) directly under the header; workflow steps
  shrink to one 20 px row of five dots with the "Next: …" text only in the tooltip and as the step's
  accessible name; label column computed (the spec already says widest+8, 84–132; code is fixed 96).
  Apply 4.3 to all sections; Boundaries tab opens with Outer + Inner soloed by default.
- **Why**: tool tabs with fewer, larger targets (C13); right side = adjustments of the active item (L1).
- **Benefit**: ~40 px more vertical space; tab targets easier to hit.
- **Rank**: **M × S**.
- **Status (U032)**: tabs `Segmented { fill: true }` under the header; the step dots sit at the right of the
  header row (no row of their own: the 40 px header had the room); Outer + Inner open by default, Geometry and
  Safety margin folded (a default, not solo mode); label column = widest of `RightRail.labelTexts` + 8, 84–132.

### 4.6 Library grid cell
- **Current**: `LibraryCell.qml` — rounded card (radius 6, margins 5, `:31-37`), fill `surfacePanel`,
  selected = teal `selectionFill`, current = 2 px accent border (no gap); flag as text glyph "⚑"/"✕"
  (`:68-75`), colour label 12 px dot top-right (`:60-67`), stars as yellow "★" text (`:95-99`), literal
  colours (`:30`); no status badges (exported / relinked / final / low confidence); rejected/excluded
  dim 0.45 (`:51`).
- **Proposed** (square cell, size from the slider):
  - Fill levels `cellFill` → `cellHover` → `cellSelected` (+1 px border) → `cellCurrent` (+2 px accent
    ring with 1 px dark gap around the **thumbnail**, not the cell). Radius 2.
  - Thumbnail centred in a square area with 8 px padding; Polaroid shown whole (frame visible).
  - Top-left: pick flag icon (16, `flag` / `reject` icon in `error`), shown only when set.
  - Bottom-right of thumbnail on a scrim: the same status icons as the filmstrip (`Filmstrip.qml:115-123`):
    low confidence, edited, exported, relinked, final; max 3 + "+n". Toggle with View ▸ Show Badges.
  - Footer (one 18 px line): title (600, elide middle) left; stars right (icon stars, `ratingStar`).
    Second line (subtitle) only in "expanded" style.
  - Colour label: 3 px bar along the cell's bottom edge **and** optional whole-cell `labelTint`
    (View ▸ Tint Cells with Colour Labels).
  - Hover-only: clickable empty stars, "…" button (already hover-only, `:113-121`).
  - Rejected: thumbnail 35 % opacity + reject icon; excluded: 45 % + excluded icon.
- **Why**: lighter cell + border for selected, lightest for active (L4), with stronger separation than the
  reference that users find too subtle (L8) and a ring with a gap because thin light outlines vanish on
  white (C8); flags top-left, badges in the thumbnail corner, footer ratings, colour tint option,
  clickable items on hover (L2); per-thumbnail status icons (C6).
- **Benefit**: culling without opening each print; current item obvious on white frames; workflow state
  visible in the library.
- **Rank**: **H × M**.
- Sub-items: grid index number (LOW × S, skip); compact/expanded cycle with J (**LOW × S**, only if the
  expanded style is built anyway).

### 4.7 Single view (loupe)
- **Current**: `LibraryView.qml:216-266` — an `Image` with 24 px margin on `surfaceWell`, no zoom, no
  overlay, text buttons "‹" "›" + "3 of 48" at the bottom.
- **Proposed**: surround = `surfaceCanvas` (same user choice as the edit canvas); Z / click toggles Fit ↔
  100 % about the pointer, Space-hold = temporary 100 % (no tool conflict in the library); edge chevrons
  appear on hover at left/right centre (40×64 hit area, icon 16); **info overlay** top-left on `badgeFill`
  with `I` cycling Off → "label · scan · ★ · label colour" → "+ pixel size · dpi · status"; shown briefly
  (1.5 s) on each step when set to Off; loading = "Loading…" badge top-right (reuse `Badge`).
- **Why**: two-level zoom toggled by click/Space, navigator frame, info overlay with two sets cycled by I and
  "show briefly when photo changes" (L2, L5); neutral selectable image surround (C3, L7).
- **Benefit**: real checking of edges and grading without switching workspaces.
- **Rank**: **H × M** (zoom + overlay); edge chevrons **M × S**.

### 4.8 Filmstrip
- **Current**: edit workspace only (`Main.qml:335-342`); variable cell width (`Filmstrip.qml:56`);
  current = 2 px accent, selected = 1 px 60 % white + check (`:126-132`); label `P01 · scan` (`:134-141`);
  no ratings/labels; fixed 148 height.
- **Proposed**: (a) show the same component in the Library single view (and optionally under the grid,
  folded by default). (b) Cell states identical to 4.6 (fill + ring with gap). (c) Optional per-cell stars +
  label bar (View ▸ Filmstrip ▸ Show Ratings and Labels). (d) A 20 px header line: breadcrumb
  "Library › Folder › 24 prints · 3 selected" + filter dot. (e) Height draggable 96–200 at its top
  hairline, persisted.
- **Why**: filmstrip in every module showing the current source (L1); filmstrip attribute filters and
  ratings/picks (L6, L7); browser placed below (C5).
- **Benefit**: one consistent "where am I / what's next" strip across workspaces.
- **Rank**: (a)+(b) **M × M**; (c)–(e) **M × S**.
- **Implemented (U035b)**: (a) `Filmstrip { library: true }` under the single view (`LibraryView.qml`), model
  `App.libraryGrid`; a click selects and shows the print (the single view keeps the keys), double-click opens it;
  it follows `showFilmstrip` (Ctrl+Alt+3). Not under the grid. (b) cell fill `cellFill` / `cellHover` /
  `cellSelected` + `cellSelectedBorder` / `cellCurrent`, current = `cellCurrentGap` 1 px + `cellCurrentRing`
  2 px round the drawn picture. (c) `RatingStars` (set stars only) + 3 px label bar, setting `filmstripRatings`
  (default on), View ▸ Ratings and Labels in Filmstrip (a flat item next to View ▸ Filmstrip, which keeps its
  Ctrl+Alt+3). (e) setting `filmstripHeight` 96–200 (default 148, Reset Layout restores it), shared by both
  workspaces. (d) breadcrumb header: open.

### 4.9 Canvas (edit) and image surround
- **Current**: surround fixed to `Theme.surfaceCanvas` `#5B5C5F` (`CanvasArea.qml:19`); edit-target badge
  colours literal `#F2C744` / `#3D8BFF` (`CanvasArea.qml:76`, should be `Theme.overlayInner/Outer`).
- **Proposed**: surround choice Black / Dark / Medium (default) / Middle grey (≈ L* 50) / Light, via
  right-click on empty canvas, View ▸ Canvas Surround, and Settings; shared with single view.
  No shortcut by default (digits are taken by canvas modes and ratings).
- **Why**: only the image background is user-adjustable, in grey steps plus black/white (C3, C11, L7).
- **Benefit**: white Polaroid frames are judged against the surround; dark surrounds make white frames
  glare, light ones hide the paper edge — users need both.
- **Rank**: **H × S**.
- Lights-out (dim all chrome, `L`): **LOW × S**, skip for now.
- **Implemented (U038c, edit canvas)**: setting `canvasSurround` = `black` / `dark` / `medium` (default) /
  `middle` / `light` (`Theme.surroundKeys`, `Theme.surroundColor(key)`: `medium` is the theme's
  `surfaceCanvas`, the others `surfaceCanvasChoices`); right-click on the canvas outside every print, View ▸
  Canvas Surround, Settings ▸ Canvas surround. Full Print / Image Area dim only the scan outside the boundary, so
  the surround keeps its colour (it used to be dimmed with everything else: snapshot 04-print drew `#262626` for
  `#4D4D4D`). Canvas chrome (label capsule, compare knob, selected handle) takes `badgeFill`, `textPrimary`,
  `lineSection`, `accent`, `glyphOnScrim` from the Theme. The library single view reuses the setting (U035).

### 4.10 Info / metadata panel (Library right rail)
- **Current**: `LibraryInfo.qml` — Information first (`:73-100`), Rating and labels second (`:101-165`);
  labels left-aligned 96 px (`:30`); stars are text glyphs ★/☆ at literal 20 px (`:107-112`); colour swatches
  with literal colours and "∅" glyph (`:140-148`); two explanatory captions always visible (`:79-86`,
  `:93-99`).
- **Proposed**: order = Rating and labels (pinned top, always open) → Information → (future) Keywords.
  Info rows: labels right-aligned in a computed column (`textSecondary`), values left (`textPrimary`,
  tabular for numbers), unknown = "—" in `textTertiary` with tooltip "Unknown". Move the two explanations
  into an (i) tooltip on the "Capture time" and "Author" labels. Use the shared `RatingStars` and
  `ColorLabelPicker` (4.12).
- **Why**: metadata panel convention (label column / value column) and rating controls of the active
  photo on the right (L1, L4); less inline prose (principle 4).
- **Benefit**: the most-used controls first; quieter panel.
- **Rank**: **M × S**.

### 4.11 Toasts, progress, activity
- **Current**: toasts bottom-centre, 6 s, errors sticky (`Toasts.qml:6-43`); job progress only in the edit
  `TopBar` (`TopBar.qml:94-110`) and the left-rail Jobs section (`LeftRail.qml:306-373`). **The library
  workspace has no progress indicator at all** (no top bar there; `Main.qml:221-266`).
- **Proposed**: one **activity indicator** in a fixed spot visible in both workspaces — the rail header
  next to the workspace switch, or the trailing end of the library bar and edit top bar: idle = nothing;
  running = 16 px ring with percentage + "2 jobs"; click opens a popover with the Jobs list (moved from the
  left rail, with cancel and "Clear finished"). Per-cell "processing" icon on cells being exported (4.6).
  Toasts: max 3 visible, newest at the bottom; info/success 4 s, warning 8 s, error sticky; the action
  button stays (e.g. "Show in Finder").
- **Why**: one activity monitor in a fixed place (L1); per-thumbnail processing state (C6).
- **Benefit**: users always know whether exports/detections run, in either workspace.
- **Rank**: **H × M**.
- **Implemented (U031)**: `ActivityIndicator.qml` — Edit Photos: trailing end of the top bar's status area (right of
  the breadcrumb); Library: trailing end of the library rail header (right of the switch; ring + percentage only
  when the rail is too narrow for the count). Idle = hidden; the popover keeps the indicator while open so a job
  that just ended can be read and cleared. If a later unit makes the library rail hideable, the library bar is the
  fallback spot. Toasts: three at most; a fourth pushes out the oldest non-error toast. Per-cell processing icons
  (4.6) are not part of U031.

### 4.12 Rating, label and flag controls
- **Current**: keys exist (`Main.qml:147-161`) but nothing on screen confirms a key press; no
  "apply and advance"; stars/flags drawn with Unicode glyphs in two places (font fallback risk — see trap T24
  for Windows box glyphs); colours literal in two files.
- **Proposed**:
  - Shared components `RatingStars` (icon stars 14 in cells / 16 in panels; hover previews; clicking the
    current value clears) and `ColorLabelPicker` (swatches 16, "none" as an outlined circle with a slash
    icon, not "∅"); `FlagButtons` with icons.
  - **Shift + 0–5 / 6–9 / P / X / U = apply and select next** (library grid, single view, edit filmstrip).
  - **HUD confirmation**: on any key-applied rating/label/flag in single view or edit canvas, a 15 px
    capsule centred low on the image ("★★★☆☆", "Red label", "Rejected", "Picked · 3 prints") for 1 s.
  - Ratings apply to all selected in the grid but only to the current item in single view/filmstrip, and the
    HUD says how many were changed.
- **Why**: Shift+key = set and go to next; ratings to all selected in grid but only the active photo in
  loupe/filmstrip (L3, L4).
- **Benefit**: fast culling of large batches; no silent mass-rating (the failure users describe in C8).
- **Rank**: **H × S**.

### 4.13 Sliders and number fields
- **Current**: `NumField.qml` supports scrub-drag (opt-in, `:2-6`, `:18`) but only one field uses it
  (`RightRail.qml:463`); arrows step with Shift ×10 (`:71-72`); there are no sliders; no double-click reset;
  `FieldRow` labels are inert (`FieldRow.qml:12-23`).
- **Proposed**: (a) finish the UX-09 consistency review and enable `scrubbable` on all geometry/margin
  fields (safety margin, frame sizes, mask width); (b) `FieldRow.resettable` + `defaultValue`:
  **double-click the label resets** the value (one undo step), label shows a 6 px accent dot when the value
  differs from default; (c) hover over a field + mouse wheel steps (only when the field has focus, to
  avoid accidental changes while scrolling the rail); (d) `.`/`,`-style focus stepping is **LOW**, skip.
- **Why**: double-click the control name resets; arrow/±, Shift for larger steps (L3); per-tool reset (C9, C10).
- **Benefit**: consistent, fast numeric editing; obvious which values were changed.
- **Rank**: **M × M**.
- **Status (U032)**: (a) corners, safety margin, frame sizes, minimum margin and mask width are scrubbable; a
  field without live preview (corners, settings) commits once on release; (b) `FieldRow.settingKeys` takes the
  default from `App.settingDefault`, other rows set `modified` and handle `reset()` (mask width:
  `resetItemMask`, one undo step); the dot sits in the row inset left of the label; (c) a `WheelHandler`
  enabled only with the focus; on a live field a wheel gesture is one scrub (one undo step).
- **Status (U057, Windows acceptance W-5/W-6/W-10)**: a click on a number field (no drag) opens keyboard input
  with the value selected, so typing replaces it and Ctrl/⌘+A stays in the field (#75); the outer corner rows
  are resettable too — double-click a corner label puts that corner back to its detected position, one undo
  step (#76); the unit suffix gets room from its own width (#80).

### 4.14 Dialogs
- **Current**: `FkDialog.qml:6-31` — radius 6, 44 px header, padding 16, modal scrim 45 %; buttons laid
  out by hand as Cancel then primary on the right in every dialog (e.g. `ExportDialog.qml:79-93`,
  `Main.qml:460-472`), the same on both OSes.
- **Proposed**: use a shared `FkButtonRow` that orders buttons per platform (macOS: Cancel · Primary on the
  right; Windows: Primary · Cancel on the right), Enter = primary, Esc = cancel, primary has initial
  focus unless the action is destructive (then Cancel has focus and the primary is labelled with the verb:
  "Detect Again", "Replace"). Long explanations (e.g. `ExportDialog.qml:72-78`) collapse behind a
  "Details" disclosure.
- **Why**: both references follow host-platform dialog conventions (observed); less prose (principle 4).
- **Benefit**: Windows users stop hitting the wrong button; fewer words to read before acting.
- **Rank**: **M × S**.

### 4.15 Empty states
- **Current**: edit canvas has a good empty state (`CanvasArea.qml:143-165`); library grid shows only text
  (`LibraryView.qml:203-213`) — including "Nothing matches the filter." with no way out; filmstrip text
  only (`Filmstrip.qml:16-22`); home page has title + button (`HomePage.qml:167-178`).
- **Proposed**: one `EmptyState` component (icon 40 in `textTertiary`, title 15/600, one line 12
  `textSecondary`, one primary + one text button). Filter-empty: "No prints match the filter" + **Clear
  Filter**. Empty library: "Import Scans…" primary + "or drop TIFF files here". Filmstrip: one caption line.
- **Why**: filters can always be reset to "None" (L6); calm, single-action empty views (principle 4).
- **Benefit**: no dead ends.
- **Rank**: **M × S**.

### 4.16 Home page
- **Current**: `HomePage.qml` — title at literal size (`:27`), three buttons, a paragraph (`:36-42`),
  cards 236×248 with 1 px border + 2 px accent when selected (`:61-69`), four text lines per card
  (`:106-136`); mouse-only selection (GridView without key navigation, `:43-53`).
- **Proposed**: title `fontPageTitle`; paragraph moved to a tooltip on an (i) next to the title; cards on
  `surfaceGrid` with `cellFill` (no border), cover 16:10 radius 4, name 13/600, one meta line
  "12 scans · 48 prints · opened 2 days ago" (relative time, full date in tooltip), status as a `Badge`
  (keep); selection = 4.6 states; keyboard: arrows move, Enter opens, F2 renames, Delete = "Remove from
  List" (with confirm); "New Library…" primary stays top-right.
- **Why**: same cell language as the grid (principle 6); keyboard-first (L3 conventions).
- **Benefit**: calmer first screen, fully keyboard-operable.
- **Rank**: **M × S**.

### 4.17 Panel hide/show keys and edge strips
- **Current**: ⌥⌘1/2/3 (Ctrl+Alt+1/2/3) and edge strips (`Main.qml:276-352`, `EdgeStrip.qml`).
- **Proposed**: add **Tab** = toggle both side rails and **Shift+Tab** = rails + filmstrip, active only
  when the canvas, grid or filmstrip has focus (so Tab still moves focus inside rails and dialogs —
  accessibility); keep the existing shortcuts and strips.
- **Why**: Tab / Shift+Tab hide panels (L3); Cmd/Ctrl+B/T style region toggles (C12).
- **Benefit**: one-key "clean screen" for checking a print.
- **Rank**: **M × S** (needs a self-test that Tab inside a rail still moves focus).

### 4.18 Token hygiene (enabler for everything above)
- **Current**: literal colours in `LibraryCell.qml:30`, `LibraryInfo.qml:140-141`, `CanvasArea.qml:76`,
  `Filmstrip.qml:107,116-123` ("white"); literal sizes `HomePage.qml:27,92`, `LibraryCell.qml:73`,
  `LibraryInfo.qml:111,148`. `ui-reference.md` §2.2 says a test fails on literals, but no such test exists
  in `tests/app` or `tools/` (grep found none).
- **Proposed**: add the tokens of §3, replace the literals, and add the check (a small script in
  `tools/check-repo.py` that flags `#RRGGBB`, `"white"`, `font.pixelSize: <number>` outside `Theme.qml`).
- **Why**: principle 8; light-theme parity.
- **Benefit**: the palette change in §3 becomes a one-file edit; regressions caught.
- **Rank**: **H × S**.

### 4.19 Explicitly low-value items (skip unless free)
| Item | Reference | Rank |
|---|---|---|
| Decorative panel end marks | L7 | **LOW × S** — skip (decoration, and identity-adjacent) |
| Floating / freely re-arrangeable tools, custom tool tabs | C2, C12 | **LOW × L** — skip (FrameKeeper has few tools) |
| Swap left/right rails | L7, C2 | **LOW × M** — skip |
| Survey / compare-N view in the library | L4 | **LOW × L** for now (Composite compare already exists) |
| Lights-out dimming | L1 | **LOW × S** |
| Grid index numbers | L2 | **LOW × S** |
| Customisable info-overlay fields | L2 | **LOW × M** (ship two fixed sets, 4.7) |
| List view of the library with columns | C4 | **LOW × M** |

---

## 5. Ranked list (impact × effort)

| # | Change | § | Impact | Effort |
|---|---|---|---|---|
| 1 | Workspace switch always visible, text-tab style | 4.1 | H | S |
| 2 | Section headers: persisted state, solo mode, Ctrl/⌘-click all, hover actions, header band | 4.3 | H | S |
| 3 | Rating/label/flag: Shift+key = apply & advance, HUD confirmation, shared icon components | 4.12 | H | S |
| 4 | Selectable neutral image surround (edit canvas + single view) | 4.9 | H | S |
| 5 | Token refresh (zero-chroma greys, cell levels, label/star tokens) + literal check | 3, 4.18 | H | S |
| 6 | Library grid cell: 4 distinct states with gapped ring, status badges, icon stars/flags, label bar/tint | 4.6 | H | M |
| 7 | Global activity indicator in both workspaces; Jobs list in its popover | 4.11 | H | M |
| 8 | Library chrome: one 36 px bar, filter bar toggle (`\`), thumbnail-size slider | 4.2 | H | M |
| 9 | Single view as a real loupe: fit↔100 %, info overlay `I`, hover chevrons | 4.7 | H | M |
| 10 | Remove duplicate file buttons (top bar / left rail); breadcrumb status | 4.2, 4.4 | M | S |
| 11 | Empty states with one way out (Clear Filter, Import) | 4.15 | M | S |
| 12 | Platform-ordered dialog buttons, Enter/Esc, destructive focus rule | 4.14 | M | S |
| 13 | Info panel: rating block first, right-aligned labels, prose → tooltips | 4.10 | M | S |
| 14 | Home page: grid cell language, relative dates, keyboard navigation | 4.16 | M | S |
| 15 | Tab / Shift+Tab hide panels (focus-guarded) | 4.17 | M | S |
| 16 | Right rail: full-width tabs, compact workflow steps, computed label column | 4.5 | M | S |
| 17 | Number fields: scrub everywhere, double-click label resets, modified dot | 4.13 | M | M |
| 18 | Filmstrip in library single view, shared cell states, ratings, resizable | 4.8 | M | M |
| — | Everything in 4.19 | 4.19 | LOW | — |

Suggested order: 5 → 1, 2, 3, 4, 10, 11, 12 (all S, one sprint) → 6, 7, 8, 9 (M) → 13–18.

## 6. Verification notes for the implementer
- Re-run the FK-009 label/button-cut checks in both languages after every layout change (`FieldRow`,
  `FkButton` objectNames) and the U021 narrow-window check (1100 px) after 4.1/4.2.
- Selection visibility: test 4.6 on a scan with white-framed prints on a white backing, both themes,
  every surround option, at 100 % and 200 % display scale (record in `docs/HUMAN-VERIFICATION.md`).
- Contrast: keep every text token ≥ 4.5:1 on the surfaces it is used on (§3 values computed);
  non-text state borders ≥ 3:1.
- Keyboard: the typing guard (`Main.qml:21`) must cover the new keys (Shift+digits, `\`, `I`, Tab).
- Shortcuts are workspace-scoped already (`editKeys` / `libraryKeys`); keep digit keys meaning canvas
  modes in edit and ratings in library, and document the split in the shortcut sheet.
