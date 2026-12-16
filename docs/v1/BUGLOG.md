# Bug log (F17 · U039)

Every bug found by audit or self-testing during the pro-polish round. A bug is closed only with a regression test
that failed first (named here) and the commit that fixed it. Source: `A-L` = logic audit
(`docs/design/audit-logic-2026-12-15.md`), `A-P` = performance audit (`docs/design/audit-perf-2026-12-15.md`),
`A-Q` = QML audit, `ST` = found while self-testing.

| ID | Source | Severity | Summary | Test (red → green) | Commit | Status |
| --- | --- | --- | --- | --- | --- | --- |
| H2 | A-L | high | Detecting a scan again gave every print a new id: ratings, picks, labels, manual order, relinks, final outputs, strokes and export links of that scan were lost; "Detect all" said "this scan". Now prints found again (Outer IoU ≥ 0.5) keep id and data, hand-edited boundaries stay unless replaced on purpose, prints not found again go only after a question that counts them and their data; "Detect all" names all N scans | `Redetect.*` (core; old behaviour as a mutation: 2 of 6 fail); self-test "U039b H2 …" ×5 | PR #37 | fixed |
| H1 | A-L | high | "Detect again" from a scan's context menu asked only when the *current* scan had prints, so another scan was re-detected without asking | self-test "U039b H1 Detect again on a scan with prints asks first, also while a scan with no prints is selected" | PR #37 | fixed |
| H4 | A-L | high | The hover × in the scan list removed a scan and all its work at once, without asking or undo, even read-only. Now: a question naming the scan, its prints and what they carry; Undo in the notice puts it back with prints and history; refused read-only (× hidden) | self-test "U039b H4 removing a scan asks first …", "U039b H4 a removed scan can be put back …", "U039b M6 read-only library: removing a scan changes nothing" | PR #37 | fixed |
| M6 | A-L | medium | About half of the edit entry points skipped the read-only check (exclude, reviewed, upright, reset, count, relocate, undo/redo, relink, export records, project settings), so a read-only library became unsaved and could never be saved. One guard (`canEdit`) now fronts every mutator | self-test "U039b M6 read-only library: … changes nothing" ×18, "… no undo offered" | PR #37 | fixed |
| M12 | A-L | medium | Exports skipped prints whose scan file is missing without a word (and files of prints removed meanwhile were neither recorded nor mentioned). Now an error names each skipped print and its scan, the count goes into "failed", and unrecorded files are named | self-test "U039b M12 an export names the prints it skips because their scan is missing" | PR #37 | fixed |
| ST-1 | ST | low | A toast's action button ran the action stored for its *row*; when an earlier toast went away the rows moved up and a button could run another toast's action (found while adding Undo to the removal notice). Actions are now keyed by a serial number | none yet: the self-test calls Undo directly, not through a toast button | PR #37 (fix) | open: needs a test |
