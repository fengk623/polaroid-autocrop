#include "decoded_share.hpp"

#include "fk/hash.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace fk::detail {
namespace {

/// What tells one state of a file from another without reading all of it.
struct Stamp {
    bool ok = false;
    std::uintmax_t size = 0;
    std::filesystem::file_time_type mtime{};
    std::string head; ///< SHA-256 of the first 64 KiB (a file rewritten within the clock's step, exFAT: 2 s)
    bool operator==(const Stamp& o) const {
        return ok && o.ok && size == o.size && mtime == o.mtime && head == o.head;
    }
};

Stamp stampOf(const std::filesystem::path& path) {
    Stamp s;
    std::error_code ec;
    s.size = std::filesystem::file_size(path, ec);
    if (ec) return s;
    s.mtime = std::filesystem::last_write_time(path, ec);
    if (ec) return s;
    std::FILE* f = openFile(path, "rb");
    if (!f) return s;
    std::vector<uint8_t> buf(64 * 1024);
    const size_t n = std::fread(buf.data(), 1, buf.size(), f);
    const bool failed = std::ferror(f) != 0;
    std::fclose(f);
    if (failed) return s;
    Sha256 h;
    h.update(buf.data(), n);
    s.head = h.finishHex();
    s.ok = true;
    return s;
}

struct Entry {
    Stamp stamp;
    std::weak_ptr<const DecodedScan> alive;
    bool loading = false;
    uint64_t owner = 0; ///< the decode in progress that may complete this entry
};

struct Share {
    std::mutex m;
    std::condition_variable cv;
    std::map<std::filesystem::path, Entry> entries;
    uint64_t nextOwner = 1;
    std::atomic<uint64_t> decodes{0}, shared{0}, waited{0};
};

Share& share() {
    static Share* s = new Share; // never destroyed: sources may be closed during the exit of the process
    return *s;
}

} // namespace

Result<std::shared_ptr<const DecodedScan>>
sharedDecodedScan(const std::filesystem::path& path, const std::function<Result<DecodedScan>()>& decode) {
    Share& S = share();
    const auto alone = [&]() -> Result<std::shared_ptr<const DecodedScan>> {
        S.decodes.fetch_add(1, std::memory_order_relaxed);
        auto d = decode();
        if (!d) return d.error();
        return std::shared_ptr<const DecodedScan>(std::make_shared<DecodedScan>(std::move(*d)));
    };
    const Stamp stamp = stampOf(path);
    if (!stamp.ok) return alone(); // the decoder reports what is wrong with the file
    std::error_code ec;
    std::filesystem::path key = std::filesystem::absolute(path, ec);
    key = ec ? path : key.lexically_normal();

    uint64_t me = 0;
    {
        std::unique_lock<std::mutex> lk(S.m);
        bool counted = false;
        for (;;) {
            const auto f = S.entries.find(key);
            if (f != S.entries.end() && f->second.stamp == stamp) {
                if (auto live = f->second.alive.lock()) {
                    S.shared.fetch_add(1, std::memory_order_relaxed);
                    return live;
                }
                if (f->second.loading) {
                    if (!counted) S.waited.fetch_add(1, std::memory_order_relaxed);
                    counted = true;
                    S.cv.wait(lk);
                    continue;
                }
            }
            break;
        }
        // entries whose pixels are gone
        std::erase_if(S.entries, [](const auto& e) { return !e.second.loading && e.second.alive.expired(); });
        Entry& e = S.entries[key];
        e.stamp = stamp;
        e.alive.reset();
        e.loading = true;
        e.owner = me = S.nextOwner++;
    }
    // ends this decode's claim on the entry and wakes the waiters, whatever happens in decode()
    const auto finish = [&](const std::shared_ptr<const DecodedScan>& made) {
        {
            std::lock_guard<std::mutex> lk(S.m);
            const auto f = S.entries.find(key);
            if (f != S.entries.end() && f->second.owner == me) {
                if (made) {
                    f->second.alive = made;
                    f->second.loading = false;
                } else {
                    S.entries.erase(f);
                }
            }
        }
        S.cv.notify_all();
    };
    std::optional<Result<std::shared_ptr<const DecodedScan>>> r;
    try {
        r.emplace(alone());
    } catch (...) {
        finish(nullptr);
        throw;
    }
    finish(*r ? **r : nullptr);
    return std::move(*r);
}

DecodedShareStats decodedShareStats() {
    const Share& S = share();
    return {S.decodes.load(std::memory_order_relaxed), S.shared.load(std::memory_order_relaxed),
            S.waited.load(std::memory_order_relaxed)};
}

} // namespace fk::detail
