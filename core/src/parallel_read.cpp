#include "parallel_read.hpp"

#include <algorithm>
#include <exception>
#include <thread>

namespace fk::detail {
namespace {
std::atomic<int> g_decodeThreads{0};
std::atomic<uint64_t> g_siblingsOpened{0};
} // namespace

int decodeThreadsFor(uint64_t bytes) {
    const int forced = g_decodeThreads.load(std::memory_order_relaxed);
    if (forced > 0) return forced;
    if (bytes < (32ull << 20)) return 1;
    // like parallelFor: leave one hardware thread to the UI and the other lanes
    const int hw = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    return std::clamp(hw - 1, 1, 4);
}

void setDecodeThreads(int n) {
    g_decodeThreads.store(std::max(0, n), std::memory_order_relaxed);
}

bool holdsWholePicture(const ImageSource& src) {
    const auto* cached = dynamic_cast<const TiffSource*>(&src);
    if (!cached) return false;
    const ImageInfo& info = src.info();
    return cached->cachedBytes() >=
           static_cast<uint64_t>(info.rowBytes()) * static_cast<uint64_t>(info.height);
}

int decodeThreadsFor(uint64_t bytes, const ImageSource& src) {
    const int workers = decodeThreadsFor(bytes);
    if (workers <= 1 || g_decodeThreads.load(std::memory_order_relaxed) > 0) return workers;
    return holdsWholePicture(src) ? 1 : workers;
}

std::vector<int64_t> splitRange(int64_t n, int parts, int64_t align) {
    parts = std::max(1, parts);
    align = std::max<int64_t>(1, align);
    std::vector<int64_t> b(static_cast<size_t>(parts) + 1, n);
    b[0] = 0;
    for (int k = 1; k < parts; ++k) {
        const int64_t raw = n * k / parts;
        b[k] = std::clamp((raw + align / 2) / align * align, b[k - 1], n);
    }
    return b;
}

uint64_t siblingReadersOpened() {
    return g_siblingsOpened.load(std::memory_order_relaxed);
}

Status runPartsInParallel(ImageSource& src, int wanted, const PartFn& fn) {
    std::vector<std::unique_ptr<ImageSource>> sib;
    if (wanted > 1) sib = openSiblingReaders(src, wanted - 1);
    g_siblingsOpened.fetch_add(sib.size(), std::memory_order_relaxed);
    const int parts = 1 + static_cast<int>(sib.size());
    std::atomic<int> firstFailed{parts};
    std::vector<Status> st(static_cast<size_t>(parts));
    std::vector<std::exception_ptr> ex(static_cast<size_t>(parts));
    auto run = [&](int i) {
        ImageSource& reader = i == 0 ? src : *sib[static_cast<size_t>(i) - 1];
        const std::function<bool()> stopped = [&firstFailed, i] {
            return firstFailed.load(std::memory_order_relaxed) < i;
        };
        try {
            st[static_cast<size_t>(i)] = fn(reader, i, parts, stopped);
        } catch (...) {
            ex[static_cast<size_t>(i)] = std::current_exception();
        }
        if (!st[static_cast<size_t>(i)] || ex[static_cast<size_t>(i)]) {
            int cur = firstFailed.load();
            while (i < cur && !firstFailed.compare_exchange_weak(cur, i)) {
            }
        }
    };
    if (parts == 1) {
        run(0);
    } else {
        std::vector<std::thread> ts;
        std::vector<int> inline_;
        ts.reserve(static_cast<size_t>(parts) - 1);
        for (int i = 1; i < parts; ++i) {
            try {
                ts.emplace_back(run, i);
            } catch (...) { // no thread available: run that part here
                inline_.push_back(i);
            }
        }
        run(0);
        for (int i : inline_)
            run(i);
        for (auto& t : ts)
            t.join();
    }
    for (int i = 0; i < parts; ++i) {
        if (ex[static_cast<size_t>(i)]) std::rethrow_exception(ex[static_cast<size_t>(i)]);
        if (!st[static_cast<size_t>(i)]) return st[static_cast<size_t>(i)];
    }
    return {};
}

} // namespace fk::detail
