#pragma once

#include "liberafx/LbSpawnablePackage.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace liberafx::package_libraries {

// #215/#227 (docs/design/shared-libraries.md §3): one entry of a package's library block.
struct Entry final {
    std::uint8_t kind = 0;
    std::array<std::uint8_t, 16> key{};
    std::vector<std::uint8_t> payload;
    bool soft = false; // #215: a soft Point Set library (key only; the engine registers its .lfxlib file)
};

// The first 16 bytes of SHA-256(kind ‖ payload).
auto key(std::uint8_t kind, const std::uint8_t* payload, std::size_t size) -> std::array<std::uint8_t, 16>;

// True when every entry's key is the first 16 bytes of SHA-256(kind ‖ payload) (soft entries: key only), and no key
// repeats.
auto validEntries(const std::vector<Entry>& entries) -> bool;

// Replaces every {"$library":"<32 hex>"} in the package's render configurations and GPU programs with its entry's
// payload. False when a reference names no entry (or an entry of another kind), or when a sprite entry is never used.
// #215: Point Set entries go to the package (held in the registry below); soft ones by key only.
auto expand(const std::vector<Entry>& entries, SpawnablePackage& package) -> bool;

// The same expansion over one JSON blob; used marks the entries it referenced.
auto expandBlob(const std::vector<Entry>& entries, std::vector<std::uint8_t>& json, std::vector<bool>& used) -> bool;

// #215 (shared-libraries.md §5.2/§5.3): the process library registry. A Point Set table entry of kind 13 names its
// source by key; the source is a package's hard entry (held while a package that carries it lives) or a soft library
// the engine registered. Null when neither has it (the CPU world then refuses to start: NotReady).
using Payload = std::shared_ptr<const std::vector<std::uint8_t>>;
auto find(const std::array<std::uint8_t, 16>& key) -> Payload;
// Interns a hard entry's payload: the one already held for the key, or this one.
auto hold(const std::array<std::uint8_t, 16>& key, std::vector<std::uint8_t> payload) -> Payload;

// A soft library file (.lfxlib): "LFXL", u32 version 1, 16-byte id, u32 + UTF-8 name (1..1024), u8 kind 2, u8[3] 0,
// u64 revision, u32 + payload (1 byte .. 64 MiB, the rest of the file).
struct Container final {
    std::array<std::uint8_t, 16> id{};
    std::string name;
    std::uint8_t kind = 0;
    std::uint64_t revision = 0;
    std::array<std::uint8_t, 16> key{};
    std::vector<std::uint8_t> payload;
};
auto readContainer(const std::uint8_t* bytes, std::size_t size, Container& out) -> bool;
// Registers a soft library (counted: each register needs one unregister). False for an invalid file.
auto registerContainer(const std::uint8_t* bytes, std::size_t size, std::array<std::uint8_t, 16>& key) -> bool;
// False when the key is not registered.
auto unregisterKey(const std::array<std::uint8_t, 16>& key) -> bool;
// The package's soft libraries that are not registered.
auto missing(const SpawnablePackage& package) -> std::uint32_t;

} // namespace liberafx::package_libraries
