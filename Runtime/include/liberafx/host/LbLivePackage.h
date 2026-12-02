#pragma once

#include "liberafx/LbSpawnablePackage.h"

namespace liberafx::host {

// Transactional restart is intentionally narrower than package playback.
// No children, queued signals, external I/O, GPU state or destroy side effects
// may be lost by the atomic replacement of a root-render-only instance.
inline auto validateLiveRestart(const std::uint8_t* bytes, std::size_t count) noexcept -> Result
{
    auto package = SpawnablePackage{};
    auto result = loadSpawnablePackage(bytes, count, package);
    if (result != Result::Ok) return result;
    if (package.hasDeferredSignals || package.hasChildDeferredSignals ||
        package.onStartNodeId || package.onDestroyNodeId ||
        !package.destroyRoutes.empty() || !package.signalRoutes.empty() || !package.gameIoPorts.empty())
        return Result::UnsupportedBinary;
    auto program = Program{};
    result = Program::load(package.parentBytecode.data(), package.parentBytecode.size(), program);
    if (result != Result::Ok) return result;
    return program.version() == 11 ? Result::Ok : Result::UnsupportedBinary;
}

}
