# Bug log (F17 · U039)

Every bug found by audit or self-testing during the pro-polish round. A bug is closed only with a regression test
that failed first (named here) and the commit that fixed it. Source: `A-L` = logic audit
(`docs/design/audit-logic-2026-12-15.md`), `A-P` = performance audit (`docs/design/audit-perf-2026-12-15.md`),
`A-Q` = QML audit, `ST` = found while self-testing.

| ID | Source | Severity | Summary | Test (red → green) | Commit | Status |
| --- | --- | --- | --- | --- | --- | --- |
| B-U030-1 | ST | Medium | `Theme.onAccent` was never a colour: QML reads a property named `on<Upper>…` as a signal handler, so `color: Theme.onAccent` (primary button text, checkbox tick, done workflow step) got `undefined` and drew black — about 3.5:1 on the light theme's `accent` instead of white 6.0:1. Renamed to `textOnAccent` (U030). | self-test "U030 every theme token resolves in both themes" (red on CI run of 86adf33: "onAccent invalid colour", "textOnAccent on accent 3.48:1 < 4.5" in light) → green | U030a, PR #36 | fixed |
