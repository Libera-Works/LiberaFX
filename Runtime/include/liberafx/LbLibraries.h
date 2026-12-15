#pragma once

#include "liberafx/LbSpawnablePackage.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace liberafx {

// #215 (docs/design/shared-libraries.md §5.3): soft Point Set libraries for engines that call Core directly (the C ABI
// is libera_library_register / libera_library_unregister in LbInteropPackage.h).
struct LibraryFileInfo final {
    std::array<std::uint8_t, 16> id{};  // the library asset id (big-endian GUID bytes; the dependency table's id)
    std::array<std::uint8_t, 16> key{}; // the content key packages name
    std::string name;
    std::uint64_t revision = 0;
};

// Reads a .lfxlib file's header. False when it is not a valid library file.
LIBERA_RUNTIME_CORE_API auto readLibraryFile(const std::uint8_t* bytes, std::size_t size, LibraryFileInfo& info) -> bool;
// Registers the file's content with the process (counted: unregister once per register).
LIBERA_RUNTIME_CORE_API auto registerLibraryFile(const std::uint8_t* bytes, std::size_t size, std::array<std::uint8_t, 16>& key) -> bool;
LIBERA_RUNTIME_CORE_API auto unregisterLibrary(const std::array<std::uint8_t, 16>& key) -> bool;
// The package's soft libraries not registered right now (an instance starts only when this is 0).
LIBERA_RUNTIME_CORE_API auto missingLibraries(const SpawnablePackage& package) -> std::uint32_t;

} // namespace liberafx
