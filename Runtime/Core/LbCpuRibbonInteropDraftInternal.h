#pragma once
#include "liberafx/LbCpuRibbonInteropDraft.h"
#include "liberafx/LbSpawnableHostPool.h"
#include <memory>

namespace liberafx::ribbon_interop_draft {
// Disabled prototype only. The accompanying translation unit deliberately
// fails compilation: the registry guard does not serialize workers, prevents
// safe callback reentrancy, and cannot prove pool/host ownership. Do not call
// or register this bridge until it is redesigned. Never pass an aliasing
// shared pointer to a pool-owned host.
auto registerHost(std::shared_ptr<SpawnableHost> host, std::size_t scopeCapacity,
    std::uint64_t& context) noexcept -> Result;
auto registerPool(std::shared_ptr<SpawnableHostPool> pool, SpawnableHostLease lease,
    std::size_t scopeCapacity, std::uint64_t& context) noexcept -> Result;
// This function itself performs the host stop under the serialized boundary.
// The adapter must not call host.stop() separately: debugTarget does not
// distinguish a stopped root. Failure never claims that teardown completed.
auto stopAndRetire(std::uint64_t context) noexcept -> Result;
}
