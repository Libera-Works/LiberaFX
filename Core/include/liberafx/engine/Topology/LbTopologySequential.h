#pragma once

#include "liberafx/engine/Topology/LbTopology.h"

namespace liberafx::topology {

// One system lifetime. particle must be zero; all other fields identify the
// scope, owner, instance, generation and system of every event and node.
struct SequentialTail final {
    std::uint64_t group = 0;
    std::int64_t order = 0;
    NodeRef ref{};
};

struct SequentialState final {
    NodeRef domain{};
    std::uint32_t relation = 0;
    std::uint64_t lastParticle = 0;
    View view{};
    const SequentialTail* tails = nullptr;
    std::size_t tailCount = 0;
};

enum class SequentialEventKind : std::uint8_t { Spawn, Death };

struct SequentialEvent final {
    SequentialEventKind kind = SequentialEventKind::Spawn;
    // Spawn: full Node. Death: only node.ref is used.
    Node node{};
};

struct SequentialStorage final {
    Node* nodes = nullptr;
    std::size_t nodeCapacity = 0;
    Edge* edges = nullptr;
    std::size_t edgeCapacity = 0;
    SequentialTail* tails = nullptr;
    std::size_t tailCapacity = 0;
};

// Initializes an empty state for a new lifetime. Domain particle must be zero,
// scope and generation nonzero. Discard old snapshots separately; reset does
// not modify their storage or synchronize readers.
LIBERA_RUNTIME_CORE_API Result resetSequential(NodeRef domain, std::uint32_t relation,
    SequentialState& state) noexcept;

// Apply every spawn and death in actual order, including particles both born
// and dead since the prior snapshot. Spawn IDs must strictly increase within
// the lifetime, even across groups and deaths. Within each group, new
// (order, NodeRef) keys must increase strictly; equal order is resolved by
// NodeRef. A surviving member cannot change group or order.
//
// Death deletes incident edges. If the current group tail dies, a subsequent
// spawn begins a new segment; it never reconnects to an older survivor.
// Tombstone tails retain the ordering watermark until reset. Initial live
// members must all be supplied as Spawn events. A snapshot alone cannot
// reconstruct missing transient events; completeness is the caller's duty.
//
// previous must be an unmodified successful output of this API (or reset).
// finalNodes is the complete, sorted, current simulation snapshot; identities,
// groups and orders must match the event result. Positions are taken from it.
// All inputs, previous storage, output storage and the distinct next object
// must not overlap. On failure next is empty and output storage unspecified;
// previous remains valid. Passing the same state object is invalid and leaves
// it unchanged. A successful next retains pointers to both next.view's node
// and edge arrays and next.tails; all three arrays must remain valid and
// immutable while next is used, including as input to a later update. No
// allocation or internal synchronization. Keep old storage immutable until
// every renderer/reader has finished; then it may be reused. Runtime is
// O((events + 1) * (nodes + edges + groups)); caller must bound work.
LIBERA_RUNTIME_CORE_API Result updateSequential(const SequentialState& previous,
    const SequentialEvent* events, std::size_t eventCount,
    const Node* finalNodes, std::size_t finalCount, SequentialStorage output,
    SequentialState& next) noexcept;

}
