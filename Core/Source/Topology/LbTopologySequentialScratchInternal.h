#pragma once

#include "liberafx/engine/Topology/LbTopologySequential.h"

namespace liberafx::topology::internal {

// Equivalent to updateSequential, including ordered journal semantics and
// peak output capacities. The caller supplies nodeCapacity non-overlapping
// size_t scratch entries. Scratch is unspecified after every call. Consecutive
// deaths are validated in journal order, then their physical node/edge arrays
// are compacted once, before the next event. No allocation or synchronization.
LIBERA_RUNTIME_CORE_API Result updateSequentialWithScratch(const SequentialState& previous,
    const SequentialEvent* events, std::size_t eventCount,
    const Node* finalNodes, std::size_t finalCount, SequentialStorage output,
    std::size_t* scratch, std::size_t scratchCapacity, SequentialState& next) noexcept;

}
