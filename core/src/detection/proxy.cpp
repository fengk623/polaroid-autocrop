// Proxy generation: exact box filter while streaming rows (RFC-0004 stage A, ADR-0014).
#include "detect_internal.hpp"
#include "fk/detection.hpp"
#include "parallel_read.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <mutex>
#include <vector>

namespace fk {

Result<Proxy> buildProxy(ImageSource& src, int longSide, const CancelToken& cancel,
                         const ProgressFn& progress) {
    const ImageInfo& in = src.info();
    if (in.width <= 0 || in.height <= 0) return makeError(Errc::invalid_argument, "Empty image");
    longSide = std::max(64, longSide);
    const int s = std::max<int>(
        1, static_cast<int>(std::ceil(static_cast<double>(std::max(in.width, in.height)) / longSide)));
    Proxy p;
    p.scale = s;
    p.sourceWidth = in.width;
    p.sourceHeight = in.height;
    p.width = (in.width + s - 1) / s;
    p.height = (in.height + s - 1) / s;
    const size_t n = static_cast<size_t>(p.width * p.height * 3);
    p.rgb.assign(n, 0.0f);
    p.ticket = accountBytes(MemCategory::proxy, n * sizeof(float));

    const int ch = in.channels;
    const bool gray = ch <= 2;
    const int bps = in.bytesPerSample();
    const double norm = in.bitsPerSample == 16 ? 65535.0 : 255.0;
    // Proxy rows are independent (exact integer box sums), so row ranges decode in parallel with one reader
    // each and the result is bit-identical whatever the split (perf audit #4).
    const uint64_t rawBytes = static_cast<uint64_t>(in.rowBytes()) * static_cast<uint64_t>(in.height);
    const int wanted = detail::decodeThreadsFor(rawBytes);
    std::mutex progressMutex;
    int64_t rowsDone = 0;
    auto st = detail::runPartsInParallel(
        src, wanted,
        [&](ImageSource& reader, int part, int parts, const std::function<bool()>& stopped) -> Status {
            const auto bounds = detail::splitRange(p.height, parts, 1);
            // ST-U046-2: at most 64 MB of source rows at a time, and never more rows than the image has (a
            // 65535 px wide header made a 1024-row band of 402 MB); the box sums are the same either way
            const int64_t chunk = std::max<int64_t>(
                1,
                std::min<int64_t>({static_cast<int64_t>(s), in.height,
                                   static_cast<int64_t>((64u << 20) / std::max<size_t>(1, in.rowBytes()))}));
            auto band =
                AccountedBuffer::allocate(MemCategory::band, in.rowBytes() * static_cast<size_t>(chunk));
            if (!band) return band.error();
            std::vector<double> acc(static_cast<size_t>(p.width) * 3);
            for (int64_t py = bounds[part]; py < bounds[part + 1]; ++py) {
                if (cancel.cancelled()) return cancelledError();
                if (stopped()) return {};
                const int64_t y0 = py * s;
                const int64_t rows = std::min<int64_t>(s, in.height - y0);
                std::fill(acc.begin(), acc.end(), 0.0);
                for (int64_t r = 0; r < rows; ++r) {
                    if (r % chunk == 0)
                        FK_TRY(reader.readRows(y0 + r, std::min<int64_t>(chunk, rows - r), 0, in.width,
                                               band->data(), in.rowBytes()));
                    const uint8_t* row = band->data() + static_cast<size_t>(r % chunk) * in.rowBytes();
                    for (int64_t x = 0; x < in.width; ++x) {
                        double v[3];
                        for (int c = 0; c < (gray ? 1 : 3); ++c) {
                            if (bps == 1)
                                v[c] = row[x * ch + c];
                            else {
                                uint16_t t;
                                std::memcpy(&t, row + (x * ch + c) * 2, 2);
                                v[c] = t;
                            }
                        }
                        if (gray) v[1] = v[2] = v[0];
                        double* a = &acc[static_cast<size_t>(x / s) * 3];
                        a[0] += v[0];
                        a[1] += v[1];
                        a[2] += v[2];
                    }
                }
                float* out = p.rgb.data() + static_cast<size_t>(py * p.width) * 3;
                for (int64_t px = 0; px < p.width; ++px) {
                    const int64_t cols = std::min<int64_t>(s, in.width - px * s);
                    const double cnt = static_cast<double>(cols * rows) * norm;
                    for (int c = 0; c < 3; ++c)
                        out[px * 3 + c] = static_cast<float>(acc[px * 3 + c] / cnt);
                }
                if (((py - bounds[part]) & 15) == 15) {
                    std::lock_guard<std::mutex> lk(progressMutex);
                    rowsDone += 16;
                    report(progress, std::min(1.0, static_cast<double>(rowsDone) / p.height), "proxy");
                }
            }
            return {};
        });
    if (!st) return st.error();
    p.linearSource = detail::linearEncoded(in);
    report(progress, 1.0, "proxy");
    return p;
}

} // namespace fk
