#pragma once

#include "liberafx/LbSpawnablePackage.h"

#include <array>
#include <cstdint>
#include <vector>

namespace liberafx::package_libraries {

// #215/#227 (docs/design/shared-libraries.md §3): one entry of a package's library block.
struct Entry final {
    std::uint8_t kind = 0;
    std::array<std::uint8_t, 16> key{};
    std::vector<std::uint8_t> payload;
};

// True when every entry's key is the first 16 bytes of SHA-256(kind ‖ payload), and no key repeats.
auto validEntries(const std::vector<Entry>& entries) -> bool;

// Replaces every {"$library":"<32 hex>"} in the package's render configurations and GPU programs with its entry's
// payload. False when a reference names no entry (or an entry of another kind), or when an entry is never used.
auto expand(const std::vector<Entry>& entries, SpawnablePackage& package) -> bool;

// The same expansion over one JSON blob; used marks the entries it referenced.
auto expandBlob(const std::vector<Entry>& entries, std::vector<std::uint8_t>& json, std::vector<bool>& used) -> bool;

} // namespace liberafx::package_libraries
