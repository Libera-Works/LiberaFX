#pragma once

#include "liberafx/engine/Package/LbSpawnablePackage.h"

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
    bool soft = false; // #215: a soft Point Set library slot (payload: the slot; the engine registers its .lfxpts file)
};

// The first 16 bytes of SHA-256(kind ‖ payload).
auto key(std::uint8_t kind, const std::uint8_t* payload, std::size_t size) -> std::array<std::uint8_t, 16>;

// True when every entry's key is the first 16 bytes of SHA-256(kind ‖ payload) (soft entries: a valid slot), and no
// key repeats. Without checkKeys a key is taken as it is (loadImportedPackage).
auto validEntries(const std::vector<Entry>& entries, bool checkKeys = true) -> bool;

// Gives every sprite animation of the package's blocks that names an entry its values. False when a key names no entry (or an entry of
// another kind), or when an entry for a block is never used.
// #351: the key of a Vertex Animation stays; the package gets its frames, read, by key.
// #215: Point Set entries go to the package (held in the registry below); soft ones by key only.
// False too when an effect that is in use has other data under the same key; reading.problem names both.
auto expand(const std::vector<Entry>& entries, SpawnablePackage& package, const PackageReading& reading = {}) -> bool;

// The same for one block, a render configuration (LFDR) or a GPU block (LFGE); used marks the entries it named.
auto expandDraws(const std::vector<Entry>& entries, std::vector<std::uint8_t>& draws, std::vector<bool>& used) -> bool;
auto expandGpu(const std::vector<Entry>& entries, std::vector<std::uint8_t>& gpu, std::vector<bool>& used) -> bool;

// #215 (shared-libraries.md §5.2/§5.3): the process library registry. A Point Set table entry of kind 17 names its
// source by key; the source is a package's hard entry (held while a package that carries it lives) or a soft library
// the engine registered. Null when neither has it (the CPU world then refuses to start: NotReady).
using Payload = std::shared_ptr<const std::vector<std::uint8_t>>;
// #581: a slot bound to no library has a key of its own (emptyKey) and an empty source, so its Point Set has no points.
constexpr std::uint8_t kLbEmptyPointSetSource = 18;
auto emptyKey(std::uint32_t slot) -> std::array<std::uint8_t, 16>;
auto find(const std::array<std::uint8_t, 16>& key) -> Payload;
// Interns a hard entry's payload: the one already held for the key, or this one. Null: the one held has other bytes.
auto hold(const std::array<std::uint8_t, 16>& key, std::vector<std::uint8_t> payload, const PackageReading& reading = {}) -> Payload;

// #244: a soft entry's slot (kLbLibraryPointKind..., library id, library name, output name, the attribute columns the
// effect reads); key not set.
auto readSlot(const std::uint8_t* bytes, std::size_t size, SpawnablePackageLibrarySlot& out) -> bool;
// The point kind of a Point Set table source (a curve for a Procedural Spline, else points).
auto pointKind(const std::vector<std::uint8_t>& payload) -> std::uint8_t;

// A soft library file (.lfxpts, #244): "LFPT", u32 version 1, 16-byte library id, u32 + UTF-8 library name,
// u32 + UTF-8 output name (each 1..1024), u8 kind 2, u8[3] 0, u64 revision, the attribute columns the output gives,
// u32 + payload (1 byte .. 64 MiB, the rest of the file: one Point Set Output's table source).
// Columns: u8 count (0..32), per column u8 width (1..4 floats), u8 name length (1..64), ASCII name.
struct Container final {
    std::array<std::uint8_t, 16> id{};
    std::string name;
    std::string output;
    std::uint8_t kind = 0;
    std::uint8_t pointKind = 0;
    std::uint64_t revision = 0;
    std::vector<LibraryColumn> columns;
    std::array<std::uint8_t, 16> key{};
    std::vector<std::uint8_t> payload;
};
auto readContainer(const std::uint8_t* bytes, std::size_t size, Container& out) -> bool;
// The same without the payload and its key, which cost its whole length.
auto readContainerHead(const std::uint8_t* bytes, std::size_t size, Container& out) -> bool;

// #244: whether a library file fits a slot: the same output name and point kind, and every attribute column the slot
// lists with the same width (extra columns are fine; the content and the library may differ: that is how an engine
// swaps in another shape). Values match liberafx::LibraryFit. For Fit::Attribute, column (when given) names the first
// column the file lacks or types otherwise.
enum class Fit : std::uint8_t { Ok = 0, Output = 1, PointKind = 2, NotALibrary = 3, Attribute = 4 };
auto compatibility(const SpawnablePackageLibrarySlot& slot, const Container& library, LibraryColumn* column = nullptr) -> Fit;
// The package with the slot bound to the library file: every copy of the slot's key becomes the file's content key
// (same length). InvalidArgument (fit says why) for a slot index past the package's slots, a file that is not a
// library or one that does not fit. #581: library null and librarySize 0: the slot reads an empty Point Set.
auto bind(const std::uint8_t* package, std::size_t size, std::uint32_t slot, const std::uint8_t* library, std::size_t librarySize,
    std::vector<std::uint8_t>& out, Fit& fit, LibraryColumn* column = nullptr) -> Result;

// The package with each key of from, one for a slot, replaced by that of to at the same index.
auto withKeys(const std::uint8_t* package, std::size_t size, const std::vector<std::array<std::uint8_t, 16>>& from,
    const std::vector<std::array<std::uint8_t, 16>>& to) -> std::vector<std::uint8_t>;

// #244 (shared-libraries.md §5.4): one file of a .lfxbundle. "LFXB", u32 version 1, u32 count (1..4097), per entry u8 kind
// (1 the effect, first and once; 2 a library), u8[3] 0, u32 slot (0xFFFFFFFF for the effect), u32 + UTF-8 file name
// (1..1024 bytes, no folders), u32 + bytes. offset/size point into the bundle.
struct BundleEntry final {
    std::uint8_t kind = 0;
    std::uint32_t slot = 0;
    std::string name;
    std::size_t offset = 0;
    std::size_t size = 0;
};
// The bundle's entries; false (out unchanged) when it is not a valid bundle.
auto readBundle(const std::uint8_t* bytes, std::size_t size, std::vector<BundleEntry>& out) -> bool;
// Registers a soft library (counted: each register needs one unregister). False for an invalid file.
auto registerContainer(const std::uint8_t* bytes, std::size_t size, std::array<std::uint8_t, 16>& key) -> bool;
// False when the key is not registered.
auto unregisterKey(const std::array<std::uint8_t, 16>& key) -> bool;
// The package's soft libraries that are not registered.
auto missing(const SpawnablePackage& package) -> std::uint32_t;

} // namespace liberafx::package_libraries
