// A-L-L13: macOS — an NSProcessInfo activity while a library is held (compiled with ARC, Apple only).
#include "AppNap.hpp"

#import <Foundation/Foundation.h>

namespace fkapp {
namespace {
id<NSObject> gActivity = nil; // strong (ARC)
} // namespace

void holdLibraryActivity(bool on) {
    if (on == (gActivity != nil)) return;
    if (on) {
        gActivity = [[NSProcessInfo processInfo]
            beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep
                              reason:@"A library is open: its lock is renewed every minute"];
    } else {
        [[NSProcessInfo processInfo] endActivity:gActivity];
        gActivity = nil;
    }
}

bool libraryActivityHeld() {
    return gActivity != nil;
}
bool appNapExists() {
    return true;
}

} // namespace fkapp
