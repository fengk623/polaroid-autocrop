# Bug log (F17 · U039)

Every bug found by audit or self-testing during the pro-polish round. A bug is closed only with a regression test
that failed first (named here) and the commit that fixed it. Source: `A-L` = logic audit
(`docs/design/audit-logic-2026-12-15.md`), `A-P` = performance audit (`docs/design/audit-perf-2026-12-15.md`),
`A-Q` = QML audit, `ST` = found while self-testing.

| ID | Source | Severity | Summary | Test (red → green) | Commit | Status |
| --- | --- | --- | --- | --- | --- | --- |
| A-L-M2 | A-L | High | `writeFileAtomic` ignored fclose/fsync errors (a truncated temp replaced a good project/library file); a failed rename showed the cleanup's success text | `Project.AtomicWriteReportsTheRenameError`, `Project.AtomicWriteKeepsTheOldFileWhenCloseFails`, `Project.AtomicWriteKeepsTheOldFileWhenTheFlushToDiskFails` | f39bc28 | Fixed (U039a) |
| A-L-M3 | A-L | High | "Never overwrite" was exists()-then-rename: a file created between `createSink` and `finish` was replaced. Final move is now non-replacing (renameat2 / renamex_np / MoveFileExW / link+unlink); a taken `_vNNN` name moves the export to the next version (`ExportReport::version`) | `Export.CommitNeverReplacesAFileCreatedMeanwhile`, `Export.ACollisionAtTheFinalMoveTakesTheNextVersion` | 34b3b60 | Fixed (U039a) |
| A-P-R2 | A-P | High | Same defect as A-L-M3 (sink race) | as A-L-M3 | 34b3b60 | Fixed (U039a) |
| A-L-M8 | A-L | Medium | A removed or briefly unreadable `library.lock` was reported as "taken over" and the library went read-only | `Library.ARemovedLockIsRecreatedByItsHolderNotReportedAsTakenOver`, `Library.AnUnreadableLockDoesNotEndOurOwnership` | b9d425a | Fixed (U039a) |
| A-L-M9 | A-L | Medium | Windows scan paths stored as both `C:/…` and `C:\…`: duplicate imports, empty folder filter, duplicate folder entries | `Paths.WindowsFormsAreStoredInOneForm`, `Paths.WindowsComparisonIgnoresSeparatorAndCase`, `Paths.PosixPathsAreKeptAsTheyAre`, `Project.ResolvedAndLoadedScanPathsUseOneForm`, `LibraryView.FolderFilterIgnoresSeparatorForm` | 3e4b3f8, 577fd98 | Fixed (U039a) |
| A-L-M4 | A-L | Medium | Windows paths over 260 characters failed in core (no `\\?\`, no long-path manifest) | `LongPaths.LongAbsolutePathsGetTheExtendedPrefix`, `LongPaths.ShortRelativeOrPrefixedPathsAreUnchanged`, `LongPaths.FilesOverMaxPathAreWrittenAndRead` (Windows; red not shown locally) | 3e4b3f8 | Fixed (U039a); real-app long-path run not verified |
| A-P-R8 | A-P | Medium | `parallelFor` called std::terminate when a worker threw; exceptions now reach the caller and become an Error at the API | `ParallelFor.AWorkerExceptionReachesTheCaller` | bec21f3 | Fixed (U039a) |
| A-P-R9 | A-P | Low | Lanczos kernel cut to 64 taps beyond kscale ≈ 10.5 (shifted results on heavy downscales) | `Lanczos.LargeDownscalesUseTheWholeKernel` | bec21f3 | Fixed (U039a) |
| A-P-R3 | A-P | Low | `.fk-tmp-*` files left by a crash were never removed; now ours, 24 h untouched, in the folder written to | `TempFiles.OnlyOurOwnStaleTempFilesAreRemoved`, `TempFiles.WritingIntoAFolderClearsItsStaleTempFiles` | 1daaf13 | Fixed (U039a) |
| A-P-R6 | A-P | Medium | Core part: the quick hash of `fingerprintFile` ignored short reads (a wrong, non-empty fingerprint). App part (import keeps an empty fingerprint when whole-file hashing fails, AppController.cpp ~1913) is app-side and open | `SourceIdentity.AShortReadIsAnErrorNotAPartialFingerprint` (Linux) | 77ae19d | Core part fixed (U039a); app part open |
