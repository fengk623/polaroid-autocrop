# F17 — Pro polish: a calmer, faster, keyboard-first workstation

Status: **Accepted by delegation** (owner brief 2026-12-15: "polish the app in the design language of Capture One
and Lightroom Classic, optimise everything worth optimising, test it yourself, fix every bug you find; I am away,
it is in your hands") · Design research and token values: `docs/design/pro-polish-spec.md` (from the 2026-12-15
research) · Units U030–U039 · Tests: self-test checks "U03x …", `tools/check-repo.py` literal check, core tests
for any core change.

The owner delegated the product decisions inside this scope. Anything outside it (new export formats, a grading
engine, cloud, data-format changes that older versions cannot open) is not part of F17.

**IP rule.** Only general interaction and layout principles are taken from the reference apps. No icon, logo,
name, brand colour, artwork, string or keyboard-map document is copied; the reference apps are never named in
user-facing text. FrameKeeper keeps its own teal accent and its own icon set.

## Principles
1. The print is the brightest thing on screen; chrome is neutral grey, colour in the chrome means state.
2. One place per fact, one way per action (menus + shortcuts + one visible button).
3. Keyboard first, mouse equal; the screen confirms what a key did.
4. Show less until asked (collapsible sections, hover-only cell controls, toggleable overlays, prose in tooltips).
5. Selection survives white frames: fill change *and* a ring with a dark gap, never a thin light outline alone.
6. Same object, same look everywhere (cells, stars, labels, badges).
7. State is always visible, never modal: background work shows in a fixed spot in both workspaces.
8. Tokens, not literals.

## Scope and acceptance

Each criterion names the test that checks it. "Self-test" checks run in CI on Linux, macOS and Windows.

### U030 Tokens v2 and literal check (enabler)
- A1 `Theme.qml` carries the v2 tokens (neutral greys, panel header band, grid surface, four cell states, rating
  star, five label colours, scrim, type/spacing/radius/icon scales); light theme maps every role.
  (self-test "U030 every theme token resolves in both themes")
- A2 No colour literal (`#rrggbb`, named colours) and no numeric `font.pixelSize` outside `Theme.qml` and the
  canvas overlay contract. (`tools/check-repo.py` → fails on a planted literal; CI "Docs and repository checks")
- A3 Text tokens ≥ 4.5:1 and state borders ≥ 3:1 on the surfaces they are used on. (self-test "U030 contrast")

### U031 Workspace switch and activity
- A4 The workspace switch is always on screen in both workspaces, including with the left rail hidden; text tabs
  with one strong active state. (self-test "U031 …")
- A5 One activity indicator in a fixed spot visible in both workspaces: idle shows nothing; running jobs show
  progress and count; its popover lists jobs with cancel and "clear finished". The edit left rail no longer has a
  Jobs section. (self-test "U031 …")

### U032 Panels
- A6 Section open/closed state persists per section across restarts. (self-test)
- A7 Alt/Option-click a header = solo mode for that rail (opening one closes the others); Ctrl/⌘-click = expand or
  collapse all in the rail; a header context menu offers the same. (self-test)
- A8 Duplicate file buttons removed (top bar file cluster); the top bar shows a breadcrumb of scan › print · size ·
  bit depth. Every command remains reachable from the menus and its shortcut. (self-test: every removed button's
  action has a menu item with the same shortcut)
- A9 Right rail tabs span the rail width; the label column is computed from the widest label in the language.
  (self-test FK-009 label checks in both languages)

### U033 Rating, labels, flags
- A10 Shared icon-drawn stars, colour-label swatches and pick/reject flags are used in the grid cell, the info
  panel and the filmstrip; no Unicode star/flag glyphs remain. (self-test + literal check)
- A11 Shift + 0–5 / 6–9 / P / X / U applies and moves to the next item; without Shift the current behaviour stays.
  (self-test)
- A12 A short on-image confirmation (HUD) shows what a key applied and to how many items. (self-test)
- A13 In the grid a key applies to every selected item; in single view and the filmstrip only to the current one.
  (self-test)

### U034 Library grid and bar
- A14 Four distinct cell states (rest, hover, selected, current); current = accent ring with a dark gap around the
  thumbnail, visible on white frames; status badges (low confidence, edited, exported, relinked, final); colour
  label bar; rejected/excluded dimmed with an icon. (self-test pixel check on a white-framed print)
- A15 One library bar (≤ 36 px) instead of three rows; a filter bar toggled with `\` and a Clear button; a
  thumbnail-size slider (also Ctrl/⌘ + wheel), persisted. (self-test)
- A16 Empty states always offer a way out (Clear filter, Import scans…). (self-test)

### U035 Single view and image surround
- A17 Single view toggles Fit ↔ 100 % with Z or a click, about the pointer; Space held = temporary 100 %.
  (self-test)
- A18 Info overlay cycled with I (off → basic → extended); shown briefly when the print changes while off.
  (self-test)
- A19 Image surround selectable (black, dark, medium — default, middle grey, light) for the edit canvas and the
  single view, from the canvas context menu, View menu and Settings; persisted. (self-test)

### U036 Dialogs, home page, panel keys
- A20 Dialog buttons follow the platform order (macOS: Cancel · Primary; Windows: Primary · Cancel); Enter =
  primary, Esc = cancel; destructive dialogs focus Cancel. (self-test on both orders)
- A21 Home page: cards in the grid cell language; keyboard: arrows, Enter opens, F2 renames, Delete removes from
  the list after confirming. (self-test)
- A22 Tab toggles the side rails and Shift+Tab rails + filmstrip, only when the canvas, grid or filmstrip has focus;
  Tab inside a rail or dialog still moves focus. (self-test)

### U037 Number fields
- A23 Geometry and margin number fields can be scrubbed; double-clicking a field's label resets it to the default
  in one undo step; a changed value shows a dot on its label. (self-test)

### U038 Performance
- A24 Every optimisation states its measured before/after numbers (device, OS, CPU, RAM, input) in
  `PERFORMANCE-BUDGET.md` or a benchmark test; outputs stay identical (golden tests) or within the documented
  tolerance. Only changes with a user-visible gain are made.

### U039 Bugs found by audit and self-testing
- A25 Every bug found gets a regression test that fails first, then the fix; the list is kept in
  `docs/v1/BUGLOG.md` with the test name and the commit.

## Out of scope (low value, consciously skipped)
Decorative panel end marks, floating/rearrangeable tools, swapping rails, survey view, lights-out, grid index
numbers, customisable overlay fields, a list view of the library.
