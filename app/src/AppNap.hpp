// A-L-L13: macOS App Nap may delay the timers of a hidden app, and with them the library lock's heartbeat
// (kLibraryLockHeartbeatSeconds) past the limit at which another computer sees the lock as stale. While a
// library is held, the app declares a user-initiated activity (NSProcessInfo), which keeps App Nap off but
// lets the computer sleep when idle. A no-op on other systems.
#pragma once

namespace fkapp {

/// Begins (true) or ends (false) the activity; repeated calls with the same value do nothing.
void holdLibraryActivity(bool on);
/// The activity is held now (always false where there is no App Nap).
bool libraryActivityHeld();
/// This system has App Nap (macOS): the self-test expects the activity there.
bool appNapExists();

} // namespace fkapp
