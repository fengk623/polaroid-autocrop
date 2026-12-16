// Internal: SHA-256 compression back ends (portable C++, x86 SHA-NI, ARMv8 SHA2), chosen at run time.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace fk::detail {

/// Compresses `blocks` consecutive 64-byte blocks into `state` (8 words, FIPS 180-4 order a..h).
using Sha256Compress = void (*)(uint32_t* state, const uint8_t* data, size_t blocks);

struct Sha256Backend {
    const char* name; ///< "portable", "x86-sha-ni", "armv8-sha2"
    Sha256Compress compress;
};

/// Back ends usable on this CPU, portable first.
std::vector<Sha256Backend> sha256Backends();
/// The back end Sha256 uses now (the fastest usable one unless overridden).
Sha256Backend sha256ActiveBackend();
/// Tests and benchmarks: forces a back end by name ("" = automatic). Returns false if it is not usable here.
/// Not for concurrent use with hashing.
bool sha256ForceBackend(const char* name);

} // namespace fk::detail
