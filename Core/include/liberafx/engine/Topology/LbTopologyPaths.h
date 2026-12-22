#pragma once

#include "liberafx/engine/Topology/LbTopology.h"

namespace liberafx::topology {

// A path is an open sequence of snapshot-local node indices. Every selected
// edge occurs exactly once; junction nodes are repeated between paths.
struct Path final {
    std::size_t offset = 0;
    std::size_t count = 0;
};

struct PathNodeWork final {
    std::size_t incoming = 0;
    std::size_t outgoing = 0;
    std::size_t firstEdge = 0;
    std::size_t remaining = 0;
};

enum class PathDiagnostic : std::uint8_t {
    None,
    UndirectedEdge,
    DuplicateEdge,
    Cycle
};

// Select one relation; require directed edges and a DAG. Split at every node
// with incoming != 1 or outgoing != 1. Isolated nodes emit no path. Paths
// start in NodeRef order, then target NodeRef order, regardless of edge input
// order. No implicit reconnection, smoothing, position collapse, UV, or mesh.
//
// Work requires nodeCount PathNodeWork entries, nodeCount queue entries and
// edgeCount edge-order entries, even if a relation selects fewer edges.
// Caller owns all input, work and output arrays; they must not overlap and
// input must remain unchanged through the call and while output is consumed.
// Output indices are valid only for this exact snapshot, not persistent IDs.
// Paths need at most selectedEdgeCount entries and indices need
// selectedEdgeCount + pathCount entries. On failure counts are zero, work and
// output are unspecified; InvalidArgument + diagnostic describes unsupported
// selected graph shapes. Other validation errors come from topology::validate.
LIBERA_RUNTIME_CORE_API Result buildPaths(View view, std::uint32_t relation,
    PathNodeWork* nodeWork, std::size_t nodeWorkCapacity,
    std::size_t* edgeWork, std::size_t edgeWorkCapacity,
    std::size_t* queue, std::size_t queueCapacity,
    Path* paths, std::size_t pathCapacity,
    std::size_t* indices, std::size_t indexCapacity,
    std::size_t& pathCount, std::size_t& indexCount,
    PathDiagnostic& diagnostic) noexcept;

}
