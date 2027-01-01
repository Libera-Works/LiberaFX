#pragma once

// #141 Tune while playing (docs/design/live-game-sessions.md, "Asset overrides"): the editor transfers the open effect
// asset to a running development game; Core keeps the package as an override for that asset until the process ends,
// and the next host the game creates from the asset plays the override instead. Running hosts are never touched.
//
// An asset is named by the 16-byte identity every exported package carries (SpawnablePackage::assetId, the
// .lfxproj's AssetId). The engine does not keep any name: when it is about to create a host from its asset's package
// bytes it asks find(bytes) and, when an override exists, creates the host from the override's bytes instead.
//
// Threads: every member is safe from any thread (one mutex; find is lock-free while no override exists). add calls
// the engine's asset check before it takes the lock, on the caller's thread. Overrides are process-wide on purpose:
// they outlive the Live Game session and the editor connection, and only revoke / revokeAll / process exit end them.
// Development builds only: an engine does not consult the registry in shipping builds.

#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx { struct SpawnablePackage; }

namespace liberafx::host {

using AssetId = std::array<std::uint8_t, 16>; // big-endian GUID bytes, as in packages; all zero = none

inline constexpr std::size_t kLbAssetOverrideMaxCount = 64;
inline constexpr std::size_t kLbAssetOverrideMaxPackageBytes = 16u * 1024u * 1024u;
inline constexpr std::uint64_t kLbAssetOverrideMaxTotalBytes = 256ull * 1024u * 1024u;
inline constexpr std::size_t kLbAssetOverrideMaxLabelBytes = 128;

// An engine asset a package's renderers name (never "builtin:" identities or procedural resources).
enum class EngineAssetKind : std::uint32_t { Model = 0, Texture = 1, Material = 2 };

struct EngineAssetReference final {
    EngineAssetKind kind = EngineAssetKind::Model;
    std::string path; // the engine's identity, as the package carries it
};

// Every engine asset the package's scopes reference (CPU draws, scene nodes and GPU programs; preview-only debug
// draws excluded), each (kind, path) once, in package order. error (when given) says why a scope did not read.
LIBERA_RUNTIME_CORE_API auto packageEngineAssets(const std::uint8_t* bytes, std::size_t count,
    std::vector<EngineAssetReference>& out, std::string* error = nullptr) -> Result;

// Which of them an engine has not, for the player of an effect that cannot start (#647); empty when it has them all.
LIBERA_RUNTIME_CORE_API auto missingEngineAssets(const SpawnablePackage& package,
    const std::function<bool(EngineAssetKind, std::string_view)>& hasAsset) -> std::string;

// Whether a game project may import the package (#647): it loads, it was exported for this engine, and every scope's draws and GPU
// work read. error says why not. The largest package is the one the editor writes at most.
inline constexpr std::size_t kLbMaxPackageBytes = 512u * 1024u * 1024u;
LIBERA_RUNTIME_CORE_API auto packageMayBeImported(const std::uint8_t* bytes, std::size_t count, std::string_view engine,
    std::string& error) -> Result;

// The asset identity from the package header, without loading the package: zero when it carries none.
// InvalidBinary when the bytes are not an LFXP package of this format.
LIBERA_RUNTIME_CORE_API auto packageAssetId(const std::uint8_t* bytes, std::size_t count, AssetId& out) noexcept
    -> Result;
// A copy of the package carrying asset (zero removes the identity). For tools and tests that stamp packages the
// editor did not export from a saved asset.
LIBERA_RUNTIME_CORE_API auto withAssetId(const std::uint8_t* bytes, std::size_t count, const AssetId& asset,
    std::vector<std::uint8_t>& out) -> Result;

// "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" in lower case (the editor's Guid "D" text of the same asset).
LIBERA_RUNTIME_CORE_API auto assetIdText(const AssetId& asset) -> std::string;
LIBERA_RUNTIME_CORE_API auto parseAssetId(std::string_view text, AssetId& out) noexcept -> bool;

struct AssetOverride final {
    AssetId asset{};
    std::string label;               // what the editor called it (the document name); display only
    std::vector<std::uint8_t> bytes; // the complete package
    std::uint64_t revision = 0;      // the registry revision that added it
};

struct AssetOverrideInfo final {
    AssetId asset{};
    std::string label;
    std::uint64_t byteCount = 0;
    std::uint64_t revision = 0;
};

class LIBERA_RUNTIME_CORE_API AssetOverrideRegistry final {
public:
    // True when the engine has the asset (path as the package names it). Called once per reference.
    using AssetCheck = std::function<bool(EngineAssetKind, std::string_view)>;

    AssetOverrideRegistry();
    ~AssetOverrideRegistry();
    AssetOverrideRegistry(const AssetOverrideRegistry&) = delete;
    auto operator=(const AssetOverrideRegistry&) -> AssetOverrideRegistry& = delete;

    // Checks the package as a host would before it plays any .lfxp: it loads (format and version), names no other
    // engine (engine: the game's engine id; an empty package target is accepted), its GPU scopes and render
    // configurations read, it carries an asset identity, every engine asset it references exists (hasAsset; null
    // skips the check), and the size and count limits hold. Then it replaces any override of the same asset.
    // On failure nothing changes and error says why: InvalidArgument (empty, too large, no identity),
    // InvalidBinary / UnsupportedBinary (does not load, another engine, a scope does not read), NodeNotFound (an
    // engine asset is missing), QueueRejected (count or byte budget).
    auto add(const std::uint8_t* bytes, std::size_t count, std::string_view engine, std::string_view label,
        const AssetCheck& hasAsset, AssetId& outAsset, std::string& error) -> Result;
    // The override of the asset, or null. Hosts created from the returned bytes do not depend on the registry.
    auto find(const AssetId& asset) const -> std::shared_ptr<const AssetOverride>;
    // The override of the asset these package bytes belong to (the engine's own asset), or null: null too when the
    // bytes carry no identity.
    auto find(const std::uint8_t* bytes, std::size_t count) const -> std::shared_ptr<const AssetOverride>;
    // NodeNotFound when the asset has no override.
    auto revoke(const AssetId& asset) -> Result;
    // How many overrides it removed.
    auto revokeAll() -> std::size_t;
    auto list() const -> std::vector<AssetOverrideInfo>;
    auto size() const noexcept -> std::size_t;
    // Changes on every add, revoke and revokeAll that changed something (an engine shows its marker from it).
    auto revision() const noexcept -> std::uint64_t;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The process's registry: the one the Live Game endpoint fills and engines consult.
LIBERA_RUNTIME_CORE_API auto processAssetOverrides() -> AssetOverrideRegistry&;

} // namespace liberafx::host
