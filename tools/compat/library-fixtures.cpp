// U048 compatibility fixtures for libraries (tests/data/compat/README.md). Not part of the build:
// tools/compat/make-fixtures.sh compiles it against the core of 1.0.0-rc.1 and of this version.
//   gen write DIR        creates DIR/Compat.fklibrary (library.json, catalog.fkproj with ratings, picks,
//   colour
//                        and text labels, manual order; two source folders; a sort) and its lock file, with
//                        that release's code; fixed times so that the files are stable
//   gen roundtrip LIB    opens LIB with that release's code and saves it again (what a rollback does)
//   gen lock LIB         prints how that release reads LIB's lock file (present readable token pid host app)
// Content is synthetic: invented paths and hashes, no image data.
#include "fk/library.hpp"
#include "fk/project.hpp"

#include <cstdio>
#include <cstring>
#include <string>

using namespace fk;

static Quad rect(double x0, double y0, double x1, double y1) {
    Quad q;
    q.p = {Vec2{x0, y0}, Vec2{x1, y0}, Vec2{x1, y1}, Vec2{x0, y1}};
    return q;
}

static int fail(const char* what, const Error& e) {
    std::fprintf(stderr, "%s: %s\n", what, e.message.c_str());
    return 1;
}

static LockOwner fixtureOwner() {
    LockOwner o;
    o.pid = 4242;
    o.host = "example-host";
    o.user = "example";
    o.app = "FrameKeeper fixture";
    o.token = "tok-fixture-0001";
    return o;
}

int main(int argc, char** argv) {
    const char* kNow = "2026-10-02T09:00:00Z";
    if (argc >= 3 && std::strcmp(argv[1], "write") == 0) {
        const std::filesystem::path dir = argv[2];
        std::filesystem::create_directories(dir);
        auto made = createLibrary(dir, "Compat");
        if (!made) return fail("createLibrary", made.error());
        Library lib = std::move(*made);
        lib.manifest.libraryId = "lib-0001";
        lib.manifest.cover = "item-0002";
        lib.manifest.createdAt = "2026-10-02T08:00:00Z";
        lib.manifest.sources = {{"/Users/example/Scans", "../Scans"},
                                {"/Users/example/Scans/Roll 2", "../Scans/Roll 2"}};
        lib.manifest.sortJson = R"({"prints":{"key":"rating","descending":true},"scans":{"key":"name"}})";

        Project& p = lib.catalog;
        p.projectId = "9c1d8d47-6e3f-4a62-8b4f-3a8b2e1d5f22";
        p.createdAt = "2026-10-02T08:00:00Z";
        p.settings.safetyMarginPx = 2.0;
        ScanRecord s;
        s.scanId = "scan-0001";
        s.path = "/Users/example/Scans/roll-01.tif";
        s.relPath = "../Scans/roll-01.tif";
        s.fingerprint.size = 123456789;
        s.fingerprint.mtime = "2026-09-30T08:00:00Z";
        s.fingerprint.quickSha256 = std::string(64, 'a');
        s.info.width = 6000;
        s.info.height = 4000;
        s.info.channels = 3;
        s.info.bitsPerSample = 16;
        s.info.dpiX = s.info.dpiY = 600;
        s.detectedAt = "2026-10-02T08:05:00Z";
        s.rotation = 1;
        s.library.rating = 2;
        s.library.colorLabel = "blue";
        s.library.addedAt = "2026-10-02T08:00:00Z";
        s.library.capturedAt = "2026-09-29T15:30:00";

        ItemRecord a;
        a.itemId = "item-0001";
        a.index = 1;
        a.label = "Beach";
        a.outer = Shape::fromQuad(rect(100, 120, 1300, 2020));
        a.outer.quad.p[2] = Vec2{1310, 2031}; // a moved corner
        a.outerSource = BoundarySource::manual;
        a.inner = Shape::fromQuad(rect(180, 260, 1220, 1660));
        a.upright = 3;
        a.library.rating = 5;
        a.library.pick = "picked";
        a.library.colorLabel = "red";
        a.library.textLabels = {"beach", "2026", "家族"};
        a.library.manualOrder = 2;
        a.library.addedAt = "2026-10-02T08:00:00Z";
        a.library.editedAt = "2026-10-02T08:40:00Z";
        a.library.editCount = 7;

        ItemRecord b;
        b.itemId = "item-0002";
        b.index = 2;
        b.label = "Round";
        b.outer = Shape::fromQuad(rect(1500, 120, 3100, 2020));
        b.inner = Shape::fromEllipse(Ellipse{Vec2{2300, 1000}, 600, 590, 0.1});
        b.innerSource = BoundarySource::manual;
        b.upright = 1;
        b.library.rating = 1;
        b.library.pick = "rejected";
        b.library.colorLabel = "purple";
        b.library.manualOrder = 1;
        b.library.addedAt = "2026-10-02T08:00:00Z";
        s.items = {a, b};
        p.scans.push_back(s);
        if (Status st = saveLibrary(lib, kNow); !st.ok()) return fail("saveLibrary", st.error());
        auto lock = acquireLibraryLock(lib.folder, fixtureOwner(), kNow);
        if (!lock) return fail("acquireLibraryLock", lock.error());
        return 0;
    }
    if (argc >= 3 && std::strcmp(argv[1], "roundtrip") == 0) {
        auto lib = openLibrary(argv[2]);
        if (!lib) return fail("openLibrary", lib.error());
        if (Status st = saveLibrary(*lib, kNow); !st.ok()) return fail("saveLibrary", st.error());
        return 0;
    }
    if (argc >= 3 && std::strcmp(argv[1], "lock") == 0) {
        LockOwner other;
        other.token = "someone-else";
        const LibraryLock l = readLibraryLock(argv[2], other, kNow);
        std::printf("%d %d %s %lld %s %s\n", l.present, l.readable, l.owner.token.c_str(),
                    static_cast<long long>(l.owner.pid), l.owner.host.c_str(), l.owner.app.c_str());
        return 0;
    }
    std::fprintf(stderr, "usage: gen write DIR | gen roundtrip LIB | gen lock LIB\n");
    return 2;
}
