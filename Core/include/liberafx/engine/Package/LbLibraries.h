#pragma once

#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace liberafx {

// #215/#244 (docs/design/shared-libraries.md §5.3): soft Point Set libraries (.lfxpts files) for engines that call Core
// directly (the C ABI is libera_library_* / libera_package_bind_library in Package.h).
struct LibraryFileInfo final {
    std::array<std::uint8_t, 16> id{};  // the library asset id (big-endian GUID bytes; the dependency table's id)
    std::array<std::uint8_t, 16> key{}; // the content key a package names once the file is bound to its slot
    std::string name;
    std::string output;                 // the library's Point Set Output this file holds
    std::uint8_t pointKind = 0;         // kLbLibraryPointKindPoints or kLbLibraryPointKindCurve
    std::uint64_t revision = 0;
    std::vector<LibraryColumn> columns; // the attribute columns the output gives (built-in, then user)
};

// Whether a library file fits a package's slot (SpawnablePackage::softLibraries).
enum class LibraryFit : std::uint8_t {
    Ok = 0,
    Output = 1,      // the file holds another Point Set Output than the slot reads
    PointKind = 2,   // points against a curve, or the other way round
    NotALibrary = 3, // not a valid .lfxpts file
    Attribute = 4    // the file lacks an attribute column the slot reads, or gives it another type
};

// Reads a .lfxpts file's header. False when it is not a valid library file.
LIBERA_RUNTIME_CORE_API auto readLibraryFile(const std::uint8_t* bytes, std::size_t size, LibraryFileInfo& info) -> bool;
// Registers the file's content with the process (counted: unregister once per register).
LIBERA_RUNTIME_CORE_API auto registerLibraryFile(const std::uint8_t* bytes, std::size_t size, std::array<std::uint8_t, 16>& key) -> bool;
LIBERA_RUNTIME_CORE_API auto unregisterLibrary(const std::array<std::uint8_t, 16>& key) -> bool;
// The package's soft libraries not registered right now (an instance starts only when this is 0).
LIBERA_RUNTIME_CORE_API auto missingLibraries(const SpawnablePackage& package) -> std::uint32_t;
// #244: whether the content the slot names is registered right now (messages name the slots that are not).
LIBERA_RUNTIME_CORE_API auto libraryRegistered(const SpawnablePackageLibrarySlot& slot) -> bool;
// #244 (shared-libraries.md §5.4): one file of a .lfxbundle: the effect (kind 1, first) or a library (kind 2) for slot.
struct BundleFile final {
    std::uint8_t kind = 0;
    std::uint32_t slot = 0;
    std::string name;
    std::size_t offset = 0;
    std::size_t size = 0;
};
// False when the bytes are not a valid .lfxbundle.
LIBERA_RUNTIME_CORE_API auto readBundle(const std::uint8_t* bytes, std::size_t size, std::vector<BundleFile>& out) -> bool;

// #244: whether the file fits the slot (same output name and point kind, and every attribute column the slot reads with
// the same type; any library, any content). For LibraryFit::Attribute, column (when given) is the slot's column.
LIBERA_RUNTIME_CORE_API auto libraryFits(const SpawnablePackageLibrarySlot& slot, const std::uint8_t* bytes, std::size_t size,
    LibraryColumn* column = nullptr) -> LibraryFit;
// What a soft slot reads, for EffectPlans::bind: a registered .lfxpts file with the key that registerLibraryFile gave. bytes null: an empty
// Point Set, for a library that the engine cannot load (#581).
struct BoundLibrary final {
    const std::uint8_t* bytes = nullptr;
    std::size_t size = 0;
    std::array<std::uint8_t, 16> key{};
};
// #244: the package bytes with soft slot `slot` bound to the library file (the package then names the file's content
// key; same length as the package). For tools and imports: it reads the package twice. A start takes EffectPlans::bind. InvalidArgument, with fit saying why, when the file does not fit.
// #581: library null and librarySize 0 bind the slot to an empty Point Set: for a library that the engine cannot load. The
// effect plays without those points, and the engine warns. Nothing has to be registered for it.
LIBERA_RUNTIME_CORE_API auto bindLibrary(const std::uint8_t* package, std::size_t size, std::uint32_t slot,
    const std::uint8_t* library, std::size_t librarySize, std::vector<std::uint8_t>& out, LibraryFit& fit,
    LibraryColumn* column = nullptr) -> Result;

} // namespace liberafx
