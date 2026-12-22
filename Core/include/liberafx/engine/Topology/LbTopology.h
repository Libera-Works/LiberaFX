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

struct Cell final {
    std::int64_t x = 0, y = 0, z = 0;
    std::size_t node = 0;
};
struct Candidate final {
    std::size_t node = 0;
    double distance = 0;
};

enum class Direction : std::uint8_t { Outgoing, Incoming, Either };
enum class Metric : std::uint8_t { Hops, Weighted };
enum class Aggregate : std::uint8_t { Sum, Average, Minimum, Maximum };
enum class Falloff : std::uint8_t { Linear, Smoothstep, Constant };
enum class EmptyNeighbors : std::uint8_t { Error, KeepInput, Zero };

struct Distance final {
    double value = 0;
    std::size_t source = 0;
    bool reachable = false;
};

// All buffers are caller-owned, non-overlapping, and must remain unchanged
// during read operations. Nodes must be sorted by NodeRef, without duplicates.
// Calls are not synchronized. On failure, builder output count is zero and
// output buffers are unspecified. Coordinate space and units belong to caller.
LIBERA_RUNTIME_CORE_API int compare(NodeRef a, NodeRef b) noexcept;
LIBERA_RUNTIME_CORE_API Result validateNodes(const Node* nodes, std::size_t count) noexcept;
LIBERA_RUNTIME_CORE_API Result validate(View view) noexcept;
LIBERA_RUNTIME_CORE_API Result findNode(View view, NodeRef ref, std::size_t& index) noexcept;

// Group is a single ordering key, not exclusive membership. Equal order uses
// stable NodeRef as tie-break. Edges connect adjacent group members.
LIBERA_RUNTIME_CORE_API Result buildSequential(const Node* nodes, std::size_t count, std::size_t* scratch,
    std::size_t scratchCount, Edge* edges, std::size_t capacity,
    std::size_t& written, std::uint32_t relation, bool directed) noexcept;

// Copies validated edges in input order. Self edges and duplicate (same
// endpoints, relation, direction; reverse endpoints for undirected) are
// rejected. scratch needs inputCount indices; duplicate detection sorts it in
// O(E log E), without modifying input.
LIBERA_RUNTIME_CORE_API Result buildExplicit(const Node* nodes, std::size_t count, const Edge* input,
    std::size_t inputCount, std::size_t* scratch, std::size_t scratchCount,
    Edge* edges, std::size_t capacity,
    std::size_t& written) noexcept;

// Remove/break policy: drop dead members and their incident edges, without
// reconnecting. nextNodes is the complete, sorted live membership snapshot.
// History, reconnect and transfer are not implied. Buffers must not overlap.
LIBERA_RUNTIME_CORE_API Result rebindSurvivors(View previous, const Node* nextNodes, std::size_t nextCount,
    Edge* edges, std::size_t capacity, std::size_t& written) noexcept;

// Rebuilds a uniform grid using radius-sized cells. Per-node nearest K ties
// use NodeRef order. Directed edges only, with Euclidean length as cost.
// Candidate checks are bounded by budget; exceeding it fails the whole build.
// Dense cells can be quadratic but cannot exceed the explicit budget.
LIBERA_RUNTIME_CORE_API Result buildSpatial(const Node* nodes, std::size_t count, double radius,
    std::size_t maxNeighbors, std::size_t budget, Cell* cells,
    std::size_t cellCapacity, Candidate* candidates, std::size_t candidateCapacity,
    Edge* edges, std::size_t edgeCapacity, std::size_t& written,
    std::uint32_t relation) noexcept;

// Results are unique neighbors sorted by snapshot index (thus NodeRef).
// scratch needs one index per matching edge, including duplicates. Relation
// filter is optional. Scratch and output capacity overflow are reported,
// not truncated. Work is O(V + E log E); buffers must not overlap.
LIBERA_RUNTIME_CORE_API Result neighbors(View view, std::size_t node, Direction direction,
    bool filterRelation, std::uint32_t relation, std::size_t* scratch,
    std::size_t scratchCount, std::size_t* output,
    std::size_t capacity, std::size_t& written) noexcept;
LIBERA_RUNTIME_CORE_API Result groupMembers(View view, std::uint64_t group, std::size_t* output,
    std::size_t capacity, std::size_t& written) noexcept;
LIBERA_RUNTIME_CORE_API Result euclidean(View view, std::size_t a, std::size_t b, double& distance) noexcept;

// Multi-source shortest distances; sources and ties use lowest NodeRef.
// Every node selection and edge inspection consumes budget. Scratch and output
// contain nodeCount entries. Unreachable is represented by reachable=false.
// maxDistance is finite and nonnegative. Results are invalid after any failure.
LIBERA_RUNTIME_CORE_API Result distances(View view, const std::size_t* sources, std::size_t sourceCount,
    Metric metric, Direction direction, bool filterRelation, std::uint32_t relation,
    double maxDistance, std::size_t budget, Distance* output,
    std::uint8_t* visited, std::size_t capacity) noexcept;

LIBERA_RUNTIME_CORE_API Result influence(double distance, double range, Falloff mode, double& output) noexcept;
// Scalar weighted sum or normalized weighted average. Finite, nonnegative
// weights are required; normalization with zero total weight is invalid.
LIBERA_RUNTIME_CORE_API Result blend(const double* values, const double* weights,
    std::size_t count, bool normalize, double& output) noexcept;
// Snapshot input, scratch and output must not overlap. scratch must fit one
// index per matching edge plus one if includeSelf; parallel edges are
// deduplicated after sorting, O(E log E). Empty neighbor set is an error,
// never silently zero. Results are scalar; vector/color semantics are separate.
LIBERA_RUNTIME_CORE_API Result aggregateNeighbors(View view, const double* values, std::size_t valueCount,
    std::size_t node, Direction direction, Aggregate operation, bool includeSelf,
    std::size_t* scratch, std::size_t scratchCount, double& output) noexcept;

// One synchronous scalar pass: output[i] aggregates unique neighbors' input
// values, never earlier outputs. Direction is relative to i (Incoming reads
// predecessors); undirected edges work in either direction. Relation filtering
// is optional. Edge weights are ignored; parallel edges count a neighbor once.
// Self edges are invalid; includeSelf adds the current input exactly once.
// Empty sets follow the explicit policy, for every Aggregate.
//
// valueCount and capacity must be >= nodeCount (InsufficientWork otherwise).
// Only the first nodeCount values are read, and ALL must be finite (NonFinite).
// Scratch needs one index per matching edge for the largest neighborhood,
// plus one if includeSelf, before deduplication (InsufficientWork otherwise).
// Nonzero active spans require nonnull pointers. All active spans (nodes,
// edges, first nodeCount values/outputs, entire scratchCount) must be disjoint;
// overlap or unrepresentable byte ranges return InvalidArgument. written must
// also be separate. No buffers may be concurrently mutated; no memory retained.
//
// Each node begun and each edge logically inspected costs one budget unit,
// including filtered/nonincident edges. Success costs V*(E+1), without computing that
// possibly overflowing product. Exhaustion is InstructionBudgetExceeded.
// Validation, sorting and reduction are outside this search budget:
// worst-case O(V+E + V*E + sum(k_i log(k_i+1))) time, O(max k_i) caller scratch.
// For V,E >= 16, budget > E, and edges nondecreasing by both source and target,
// a no-allocation ordered scan skips nonincident ranges while charging their
// original budget units. Other snapshots use the per-node edge scan.
// Input validation occurs once, not once per node. No allocation or iteration
// to convergence. Empty graph succeeds with null buffers and zero budget.
//
// On success written=nodeCount. On ANY failure written=0; output may contain
// a partial prefix and must be discarded in full, scratch is unspecified.
// Preflight (view/options/scalar capacities/ranges/finite inputs) failures
// do not write output/scratch; scratch shortage is checked during the pass.
// Empty Error returns InvalidArgument; finite accumulation overflow returns
// ArithmeticOverflow.
// Multiple passes require caller ping-pong buffers and a fresh budget per call.
LIBERA_RUNTIME_CORE_API Result propagateNeighbors(View view, const double* values, std::size_t valueCount,
    Direction direction, bool filterRelation, std::uint32_t relation, Aggregate operation,
    bool includeSelf, EmptyNeighbors empty, std::size_t budget, std::size_t* scratch,
    std::size_t scratchCount, double* output, std::size_t capacity, std::size_t& written) noexcept;

}
