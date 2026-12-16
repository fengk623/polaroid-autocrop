# Compatibility with 1.0.0-rc.1 data (U048, F17)

What the F17 integration branch (`unit/U030-polish`, the coming rc.2) does with projects, libraries, settings
and recovery snapshots written by 1.0.0-rc.1 (`archive/1.0.0-rc.1`, commit 7630477), and what rc.1 does with
files rc.2 writes. Result: **no incompatibility found; no fix needed.**

## How it was checked
- rc.1's own core (built from 7630477) wrote the fixtures in `tests/data/compat/v1.0.0-rc.1/`
  (`tools/compat/make-fixtures.sh`): a project with every field of that release (moved corners, round inner,
  upright turns, safety margin, export record, relinked edit with relink transform, per-print mask, ICC
  profile, output settings), its export record and template, and a library `Compat.fklibrary` (library.json
  with two source folders, cover and sort; catalog with ratings, picks, colour and text labels incl. Chinese,
  manual order, edit counts, scan rating and capture time) plus the `library.lock` of a running rc.1.
- `tests/core/test_compat.cpp` (`Compat.*ReleaseCandidate1*`): rc.2 opens all of it read-write, every field
  reads back as written, nothing lands in the unknown-keys store, and a save by rc.2 is identical to rc.1's file
  except `app.version`, `modifiedAt` and the folder-relative path.
- Rollback (run by hand, U048): files written by rc.2's core (project, library catalog and library.json) were
  opened and saved by rc.1's core: the same JSON content apart from times. rc.1 reads rc.2's lock file
  (owner, token, pid). **Saving with rc.2 and opening with rc.1 works**; nothing is lost or refused. (Both still
  write `app.version` `1.0.0-rc.1`; once the version is bumped, rc.1's newer-version rule decides whether it
  opens rc.2 files read-only — not checked here.)

## By area
| Area | Changed by F17 | Result |
| --- | --- | --- |
| `.fkproj` / catalog | Windows paths stored as `C:/…` (U039a), re-detection keeps indices (U039b) | read unchanged; `C:\…` of rc.1 is read into the new form; rc.1 reads `C:/…` (Windows accepts both) |
| `library.json` | source paths normalised (Windows only) | same as above |
| `library.lock` (`fk.lock/1`) | heartbeat recreates a missing lock, rewrites a damaged one (U039a/c) | same file and fields; a lock held by rc.1 is seen as held, not taken |
| Recovery snapshot (`fk.recovery/1`) | file named `<id>.<path hash>.fkrecovery` (was `<id>.fkrecovery`), written in the background | same schema; rc.2 renames rc.1 snapshots on start (`migrateRecoverySnapshots`) and offers them; rc.1 lists every `*.fkrecovery`, so it offers rc.2's too |
| Thumbnail cache (`cache/thumbs/<id>-<key>.jpg`) | read lazily, written on the io lane (U038b/d) | name and key (scan quick hash, Outer, upright) unchanged: rc.1's cached thumbnails are reused, not regenerated |
| `settings.ini` `app/…` | new keys `canvasSurround`, `libraryThumbSize`, `loupeInfo` | every rc.1 key kept with the same meaning and type conversion; new keys absent → defaults (`medium`, 176, 0); `rightTab` indices unchanged |
| UI state `ui/v1/section/…`, `solo/…` | new (collapsible sections) | rc.1 wrote none; absent → each section's default; rc.1 ignores the group |
| Window geometry | not stored by either version | nothing to migrate |

## Limits
The settings, UI state, recovery and thumbnail rows were checked by reading both versions' code, not by
running the rc.1 app against the rc.2 app: the two app builds did not fit the shared build machine in the time
of this unit. The project, library and lock rows were run, as above.
