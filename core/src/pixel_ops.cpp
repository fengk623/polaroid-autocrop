#include "pixel_ops.hpp"
#include "parallel_read.hpp"

#include <atomic>
#include <exception>
#include <mutex>
#include <numbers>

namespace fk::detail {

Status loadRegion(ImageSource& src, const RectI& r, AccountedBuffer& out, const CancelToken& cancel,
                  const ProgressFn& progress, double p0, double p1) {
    const ImageInfo& in = src.info();
    const size_t rb = static_cast<size_t>(r.w) * in.bytesPerPixel();
    auto b = AccountedBuffer::allocate(MemCategory::region, rb * static_cast<size_t>(r.h));
    if (!b) return b.error();
    out = std::move(b.value());
    constexpr int64_t kBand = 128;
    // Disjoint row ranges, one reader each (perf audit #4): the buffer is identical to the serial read.
    const int wanted = decodeThreadsFor(rb * static_cast<uint64_t>(r.h));
    std::mutex progressMutex;
    int64_t rowsDone = 0;
    return runPartsInParallel(
        src, wanted,
        [&](ImageSource& reader, int part, int parts, const std::function<bool()>& stopped) -> Status {
            const auto bounds = splitRange(r.h, parts, kBand);
            for (int64_t y = bounds[part]; y < bounds[part + 1]; y += kBand) {
                if (cancel.cancelled()) return cancelledError();
                if (stopped()) return {};
                const int64_t n = std::min(kBand, bounds[part + 1] - y);
                FK_TRY(reader.readRows(r.y + y, n, r.x, r.w, out.data() + static_cast<size_t>(y) * rb, rb));
                std::lock_guard<std::mutex> lk(progressMutex);
                rowsDone += n;
                report(progress, p0 + (p1 - p0) * static_cast<double>(rowsDone) / r.h, "read");
            }
            return {};
        });
}

namespace {
inline double lanczos3(double x) {
    x = std::abs(x);
    if (x < 1e-9) return 1.0;
    if (x >= 3.0) return 0.0;
    const double px = std::numbers::pi * x;
    return 3.0 * std::sin(px) * std::sin(px / 3.0) / (px * px);
}

// More taps than this on either axis (kscale > 42) falls back to the reference, which takes the whole kernel
// at every scale (A-P-R9). Columns used to be capped at 64 like the old reference; that cut the kernel beyond
// kscale ≈ 10.5.
constexpr int kMaxTapsX = 256;
constexpr int kMaxTapsY = 256;

struct Axis {
    int64_t i0 = 0;
    int n = 0;
    double sum = 0;
    double w[kMaxTapsY];
};

/// Weights of the taps i0 … i0+n−1 around centre `c` (pixel-index space). The tap positions are computed
/// exactly as the reference does; sin(πx/3) advances by angle addition, sin(πx) = sin(3·πx/3).
/// Returns false if more than `cap` taps would be needed.
bool axisWeights(double c, double kscale, double support, double stepSin, double stepCos, int cap,
                 bool truncate, Axis& a) {
    a.i0 = static_cast<int64_t>(std::floor(c - support)) + 1;
    const int64_t i1 = static_cast<int64_t>(std::floor(c + support));
    int64_t n = std::max<int64_t>(0, i1 - a.i0 + 1);
    if (n > cap) {
        if (!truncate) return false;
        n = cap;
    }
    a.n = static_cast<int>(n);
    const double phase0 = std::numbers::pi * ((static_cast<double>(a.i0) - c) / kscale) / 3.0;
    double s = std::sin(phase0), co = std::cos(phase0);
    a.sum = 0;
    for (int k = 0; k < a.n; ++k) {
        const double x = (static_cast<double>(a.i0 + k) - c) / kscale;
        const double ax = std::abs(x);
        double wv;
        if (ax < 1e-9)
            wv = 1.0;
        else if (ax >= 3.0)
            wv = 0.0;
        else {
            const double px = std::numbers::pi * x;
            wv = 3.0 * (s * (3.0 - 4.0 * s * s)) * s / (px * px); // 3·sin(πx)·sin(πx/3)/(πx)²
        }
        a.w[k] = wv;
        a.sum += wv;
        const double ns = s * stepCos + co * stepSin;
        co = co * stepCos - s * stepSin;
        s = ns;
    }
    return true;
}

template <int Bits> inline double load(const uint8_t* p, int c) {
    if constexpr (Bits == 8) {
        return p[c] * (1.0f / 255.0f);
    } else {
        uint16_t v;
        std::memcpy(&v, p + c * 2, 2);
        return v * (1.0f / 65535.0f);
    }
}

template <int Bits, int Ch>
void accumulate(const uint8_t* buf, int64_t w, int64_t h, const Axis& ax, const Axis& ay, float* out) {
    constexpr size_t px = static_cast<size_t>(Ch) * (Bits / 8);
    const size_t rb = static_cast<size_t>(w) * px;
    size_t xoff[kMaxTapsX];
    for (int i = 0; i < ax.n; ++i)
        xoff[i] = static_cast<size_t>(std::clamp<int64_t>(ax.i0 + i, 0, w - 1)) * px;
    double acc[Ch] = {};
    double sumY = 0;
    for (int j = 0; j < ay.n; ++j) {
        const double wy = ay.w[j];
        if (wy == 0) continue;
        sumY += wy;
        const uint8_t* row = buf + static_cast<size_t>(std::clamp<int64_t>(ay.i0 + j, 0, h - 1)) * rb;
        double r[Ch] = {};
        for (int i = 0; i < ax.n; ++i) {
            const double wx = ax.w[i];
            const uint8_t* p = row + xoff[i];
            for (int c = 0; c < Ch; ++c)
                r[c] += wx * load<Bits>(p, c);
        }
        for (int c = 0; c < Ch; ++c)
            acc[c] += wy * r[c];
    }
    const double wsum = ax.sum * sumY;
    for (int c = 0; c < Ch; ++c)
        out[c] = static_cast<float>(std::clamp(wsum != 0 ? acc[c] / wsum : 0.0, 0.0, 1.0));
}
} // namespace

Lanczos3::Lanczos3(double kscale)
    : kscale_(kscale), support_(3.0 * kscale), stepSin_(std::sin(std::numbers::pi / (3.0 * kscale))),
      stepCos_(std::cos(std::numbers::pi / (3.0 * kscale))) {}

void Lanczos3::sample(const uint8_t* buf, int64_t w, int64_t h, int ch, int bits, double x, double y,
                      float* out) const {
    Axis ax, ay;
    const double cx = x - 0.5, cy = y - 0.5; // pixel-index space
    if (ch < 1 || ch > 4 || (bits != 8 && bits != 16) ||
        !axisWeights(cy, kscale_, support_, stepSin_, stepCos_, kMaxTapsY, false, ay) ||
        !axisWeights(cx, kscale_, support_, stepSin_, stepCos_, kMaxTapsX, false, ax)) {
        lanczosSampleReference(buf, w, h, ch, bits, x, y, kscale_, out);
        return;
    }
    switch (bits * 10 + ch) {
    case 81:
        return accumulate<8, 1>(buf, w, h, ax, ay, out);
    case 82:
        return accumulate<8, 2>(buf, w, h, ax, ay, out);
    case 83:
        return accumulate<8, 3>(buf, w, h, ax, ay, out);
    case 84:
        return accumulate<8, 4>(buf, w, h, ax, ay, out);
    case 161:
        return accumulate<16, 1>(buf, w, h, ax, ay, out);
    case 162:
        return accumulate<16, 2>(buf, w, h, ax, ay, out);
    case 163:
        return accumulate<16, 3>(buf, w, h, ax, ay, out);
    default:
        return accumulate<16, 4>(buf, w, h, ax, ay, out);
    }
}

void lanczosSample(const uint8_t* buf, int64_t w, int64_t h, int ch, int bits, double x, double y,
                   double kscale, float* out) {
    Lanczos3(kscale).sample(buf, w, h, ch, bits, x, y, out);
}

void lanczosSampleReference(const uint8_t* buf, int64_t w, int64_t h, int ch, int bits, double x, double y,
                            double kscale, float* out) {
    const double cx = x - 0.5, cy = y - 0.5; // pixel-index space
    const double support = 3.0 * kscale;
    const int64_t ix0 = static_cast<int64_t>(std::floor(cx - support)) + 1;
    const int64_t ix1 = static_cast<int64_t>(std::floor(cx + support));
    const int64_t iy0 = static_cast<int64_t>(std::floor(cy - support)) + 1;
    const int64_t iy1 = static_cast<int64_t>(std::floor(cy + support));
    double acc[4] = {0, 0, 0, 0};
    double wsum = 0;
    const size_t rb = static_cast<size_t>(w) * ch * (bits / 8);
    // A-P-R9: the whole kernel at every scale (6·kscale taps; more than 64 beyond kscale ≈ 10.5)
    const int64_t nx = ix1 - ix0 + 1;
    double stackTaps[64];
    std::vector<double> heapTaps;
    double* wx = stackTaps;
    if (nx > 64) {
        heapTaps.resize(static_cast<size_t>(nx));
        wx = heapTaps.data();
    }
    for (int64_t i = 0; i < nx; ++i)
        wx[i] = lanczos3((ix0 + i - cx) / kscale);
    for (int64_t j = iy0; j <= iy1; ++j) {
        const double wy = lanczos3((j - cy) / kscale);
        if (wy == 0) continue;
        const int64_t yy = std::clamp<int64_t>(j, 0, h - 1);
        for (int64_t i = 0; i < nx; ++i) {
            const double wgt = wx[i] * wy;
            if (wgt == 0) continue;
            const int64_t xx = std::clamp<int64_t>(ix0 + i, 0, w - 1);
            for (int c = 0; c < ch; ++c)
                acc[c] += wgt * sampleAt(buf, rb, ch, bits, xx, yy, c);
            wsum += wgt;
        }
    }
    for (int c = 0; c < ch; ++c)
        out[c] = static_cast<float>(std::clamp(wsum != 0 ? acc[c] / wsum : 0.0, 0.0, 1.0));
}

void parallelFor(int64_t n, const std::function<void(int64_t)>& fn) {
    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    parallelFor(n, fn, std::max<int64_t>(1, static_cast<int64_t>(hw) - 1));
}

void parallelFor(int64_t n, const std::function<void(int64_t)>& fn, int64_t maxWorkers) {
    const int64_t workers = std::min<int64_t>(n, std::max<int64_t>(1, maxWorkers));
    if (workers <= 1) {
        for (int64_t i = 0; i < n; ++i)
            fn(i);
        return;
    }
    // A-P-R8: an exception in a worker (bad_alloc) stops the others and is rethrown here, never
    // std::terminate
    std::atomic<int64_t> next{0};
    std::mutex m;
    std::exception_ptr first;
    auto loop = [&] {
        try {
            for (int64_t i = next++; i < n; i = next++)
                fn(i);
        } catch (...) {
            std::lock_guard<std::mutex> lk(m);
            if (!first) first = std::current_exception();
            next = n; // the other workers stop at their next iteration
        }
    };
    std::vector<std::thread> ts;
    ts.reserve(static_cast<size_t>(workers) - 1);
    for (int64_t t = 1; t < workers; ++t) {
        try {
            ts.emplace_back(loop);
        } catch (...) { // no more threads: the ones started (and this one) do the work
            break;
        }
    }
    loop(); // the calling thread is one of the workers
    for (auto& t : ts)
        t.join();
    if (first) std::rethrow_exception(first);
}

Status RowConverter::init(int srcChannels, int srcBits, int outChannels, int outBits,
                          const std::optional<Transform>& xf, bool srcAlpha) {
    sc_ = srcChannels;
    sb_ = srcBits;
    oc_ = outChannels;
    ob_ = outBits;
    xf_ = xf;
    alpha_ = srcAlpha;
    identity_ = !xf_ && sc_ == oc_ && sb_ == ob_;
    return {};
}

void RowConverter::convert(const uint8_t* in, uint8_t* out, int64_t n) const {
    if (identity_) {
        std::memcpy(out, in, static_cast<size_t>(n) * sc_ * (sb_ / 8));
        return;
    }
    const int sColor = alpha_ ? sc_ - 1 : sc_;
    const int oColor = (oc_ == 2 || oc_ == 4) ? oc_ - 1 : oc_;
    const bool outAlpha = oc_ == 2 || oc_ == 4;
    if (xf_) {
        // transform handles colour channels + depth; alpha (if kept) copied by lcms (COPY_ALPHA)
        if (sc_ == oc_ || (!alpha_ && !outAlpha)) {
            xf_->apply(in, out, static_cast<size_t>(n));
            return;
        }
        // drop alpha first into a temporary colour-only buffer
        std::vector<uint8_t> tmp(static_cast<size_t>(n) * sColor * (sb_ / 8));
        const int bs = sb_ / 8;
        for (int64_t i = 0; i < n; ++i)
            std::memcpy(&tmp[(i * sColor) * bs], in + i * sc_ * bs, sColor * bs);
        xf_->apply(tmp.data(), out, static_cast<size_t>(n));
        return;
    }
    const int bs = sb_ / 8, bo = ob_ / 8;
    for (int64_t i = 0; i < n; ++i) {
        const uint8_t* ip = in + i * sc_ * bs;
        uint8_t* op = out + i * oc_ * bo;
        for (int c = 0; c < oColor; ++c) {
            const int scIdx = sColor == 1 ? 0 : std::min(c, sColor - 1);
            convertDepth(ip + scIdx * bs, sb_, op + c * bo, ob_, 1);
        }
        if (outAlpha) {
            if (alpha_)
                convertDepth(ip + (sc_ - 1) * bs, sb_, op + (oc_ - 1) * bo, ob_, 1);
            else
                storeSample(op + (oc_ - 1) * bo, ob_, 1.0f);
        }
    }
}

} // namespace fk::detail
