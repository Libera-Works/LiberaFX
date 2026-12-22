#pragma once

#include "liberafx/engine/Topology/LbTopology.h"

namespace liberafx::topology {

struct ComponentWork final {
    std::size_t parent = 0;
    std::size_t rank = 0;
    std::size_t minimum = 0;
};

// Weakly connected components: directed edges are treated as undirected.
// Each output label is the smallest snapshot node index in that component;
// isolated nodes label themselves. The labels are snapshot-local, not IDs.
// work and labels each require nodeCount entries. All input, work, labels and
// componentCount storage must be non-overlapping. Every edge inspection consumes one budget unit,
// including edges excluded by the optional relation filter. Validation and
// node initialization are outside that budget. No memory is retained.
// On failure componentCount is zero and work/labels are unspecified.
LIBERA_RUNTIME_CORE_API Result weakComponents(View view, bool filterRelation,
    std::uint32_t relation, std::size_t budget, ComponentWork* work,
    std::size_t workCapacity, std::size_t* labels, std::size_t labelCapacity,
    std::size_t& componentCount) noexcept;

}
