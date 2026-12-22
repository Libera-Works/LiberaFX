#pragma once

#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Package/LbFormatVersions.h"

namespace liberafx::host {

// Transactional restart is intentionally narrower than package playback.
// No children, queued signals, external I/O, GPU state or destroy side effects
// may be lost by the atomic replacement of a root-render-only instance.
inline auto validateLiveRestart(const std::uint8_t* bytes, std::size_t count) noexcept -> Result
{
    auto package = SpawnablePackage{};
    auto result = loadSpawnablePackage(bytes, count, package);
    if (result != Result::Ok) return result;
    // On Start alone is kept: the restarted instance plays from age zero and fires it again (a Direct Draw
    // lowers to a one-particle burst on start). With templates it could spawn children, which are rejected.
    if (package.hasDeferredSignals || package.hasChildDeferredSignals ||
        (package.onStartNodeId && !package.templates.empty()) || package.onDestroyNodeId ||
        !package.destroyRoutes.empty() || !package.signalRoutes.empty() || !package.gameIoPorts.empty())
        return Result::UnsupportedBinary;
    // Programs with custom nodes need binding storage; built-ins resolve without a registry. Matrix nodes are VM
    // operations since #144, so a Direct Draw's Draw Matrix needs no custom node.
    const auto& code = package.parentBytecode;
    if (code.size() < 32) return Result::InvalidBinary;
    auto nodes = std::uint32_t{};
    for (auto index = 0u; index < 4; ++index) nodes |= std::uint32_t{code[8 + index]} << (index * 8);
    if (nodes > 10000) return Result::InvalidBinary;
    auto bindings = std::vector<CustomNodeBinding>(nodes);
    auto program = Program{};
    result = Program::load(code.data(), code.size(), nullptr, 0, bindings.data(), bindings.size(), program);
    if (result != Result::Ok) return result;
    return program.version() == formatVersions::kLbVfxProgram ? Result::Ok : Result::UnsupportedBinary;
}

}
