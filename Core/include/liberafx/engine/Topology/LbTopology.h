#pragma once

#include "liberafx/engine/Host/LbRuntimeResult.h"
#include <cstddef>
#include <cstdint>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::topology {

// Scope is a nonzero host-lifetime identity; owner and instance distinguish
// nested simulation owners in that host. Generation must not repeat for an
// owner within a scope after particle IDs restart. These are not supplied by
// CpuParticleWorld. Retire the scope before generation wraps and do not reuse
// it while references may live.
struct NodeRef final {
    std::uint64_t scope = 0;
    std::uint8_t owner[16]{};
    std::uint64_t instance = 0;
    std::uint64_t generation = 0;
    std::uint8_t system[16]{};
    std::uint64_t particle = 0;
};

struct Node final {
    NodeRef ref{};
    double position[3]{};
    std::uint64_t group = 0;
    std::int64_t order = 0;
};

// Edge endpoints are snapshot-local indices, never persistent particle IDs.
// Edges retain the endpoint references and validation rejects index reuse after
// a snapshot change. Rebuild whenever the node array/order changes.
// Relation IDs are application-defined. Weight is a finite nonnegative cost.
struct Edge final {
    std::size_t source = 0;
    std::size_t target = 0;
    std::uint32_t relation = 0;
    double weight = 1;
    bool directed = true;
    NodeRef sourceRef{};
    NodeRef targetRef{};
};

struct View final {
    const Node* nodes = nullptr;
    std::size_t nodeCount = 0;
    const Edge* edges = nullptr;
    std::size_t edgeCount = 0;
};

// Nodes must be sorted by NodeRef, without duplicates. Calls are not
// synchronized. Coordinate space and units belong to the caller.
LIBERA_RUNTIME_CORE_API int compare(NodeRef a, NodeRef b) noexcept;
LIBERA_RUNTIME_CORE_API Result validateNodes(const Node* nodes, std::size_t count) noexcept;
LIBERA_RUNTIME_CORE_API Result validate(View view) noexcept;

}
