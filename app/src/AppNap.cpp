// A-L-L13: systems without App Nap (Windows, Linux): nothing to hold.
#include "AppNap.hpp"

namespace fkapp {

void holdLibraryActivity(bool) {}
bool libraryActivityHeld() {
    return false;
}
bool appNapExists() {
    return false;
}

} // namespace fkapp
