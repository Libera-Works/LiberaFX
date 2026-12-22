#ifndef LIBERAFX_TOPOLOGY_H
#define LIBERAFX_TOPOLOGY_H

/* LIBERA FX C interface: Topology: the CPU topology journal (nodes, links and their lifecycle events). */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
/* Explicit journal opt-in. Version must be 1, reserved must be zero.
   Capacities are per CPU system and per host respectively; zero is allowed
   and fails closed on the first event/stream. See the C++ host options for
   memory budgeting across all systems, worlds and prepared pool slots. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaCpuTopologyJournalOptions {
    uint32_t version, eventCapacityPerSystem, maxStreamsPerEpoch, reserved;
} LiberaCpuTopologyJournalOptions;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuTopologyNode {
    uint64_t scope;
    uint8_t owner[16];
    uint64_t instance;
    uint64_t generation;
    uint8_t system[16];
    uint64_t particle;
    double position[3];
    uint64_t group;
    int64_t order;
} LiberaCpuTopologyNode;

/* Complete per-system lifecycle records; Birth=0, Death=1. Death position is
   zero and unused. UUIDs are supplied separately, in canonical network byte
   order as for LiberaCpuTopologyNode and other scoped calls. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuTopologyLifecycleEvent {
    uint32_t kind, reserved;
    uint64_t particle;
    double position[3];
} LiberaCpuTopologyLifecycleEvent;

/* Explicitly opt in at construction; the legacy constructor is unchanged. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_create_with_cpu_topology(
    const uint8_t* bytes, uint64_t byteCount, uint32_t maxActivePerTemplate,
    uint64_t memoryBudgetBytesPerTemplate, uint32_t eventCapacity,
    uint32_t instructionBudget, const LiberaCpuTopologyJournalOptions* journal,
    LiberaSpawnableHostHandle* outHost);

/* One coordinator per scope/system captures once per epoch. Each output buffer
   and scratch buffer is caller-owned, aligned to 8, distinct and nonoverlapping
   with all other buffers and scalar outputs. The system UUID may overlap
   scratch: it is copied before scratch construction. Other input/output alias
   combinations remain prohibited. Scratch storage is raw,
   writable, at least eventCapacity*40 and nodeCapacity*104 bytes respectively.
   Zero capacity allows NULL for the corresponding output and scratch. Buffers
   are borrowed only for this call and no topology is built. On error counts,
   epoch and token are zero, outputs unchanged, scratch unspecified. Short
   output/scratch capacity never drains. A successful capture blocks stepping
   and other captures until commit/abort. Retain the batch and matching nodes
   during sequential-update retries; commit only after the update succeeds.
   Abort marks the host NotReady. Each Draw validates the shared capture's
   epoch before submitting; Busy or any error forbids old geometry. Retirement,
   reset, stop, force, failure and generation changes invalidate old state.
   The host does not expose a non-draining pending event count here: temporary
   C++ objects are constructed and destroyed for the full output capacities,
   so each call costs O(eventCapacity + nodeCapacity) in addition to host work.
   Owner thread/job boundary only; no concurrent direct native host access. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_capture(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16],
    LiberaCpuTopologyLifecycleEvent* events, uint32_t eventCapacity,
    void* eventScratch, uint64_t eventScratchBytes, uint32_t* eventCount,
    LiberaCpuTopologyNode* nodes, uint32_t nodeCapacity,
    void* nodeScratch, uint64_t nodeScratchBytes, uint32_t* nodeCount,
    uint64_t* epoch, uint64_t* token);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_commit(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], uint64_t token);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_abort(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], uint64_t token);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_validate(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], uint64_t epoch);

/* Opt-in complete topology snapshot, sorted by identity. Call only at an
   owner/job boundary, with no concurrent direct native host access.
   The ABI owner/registry guard covers generation validation, live-count
   lookup and snapshot copy as one operation; pending debug jobs are rejected.
   hostGeneration must be the value obtained from
   libera_spawnable_debug_generation for this host lifetime. Zero container and
   instance select root; a child requires both nonzero. No fallback is made
   for stale generations or missing scopes/systems.

   Caller owns distinct, non-overlapping nodes, scratch, input UUIDs and
   written storage throughout the call, except systemId may overlap scratch.
   For capacity > 0, scratch must be
   writable raw storage suitable for C++17 placement objects, aligned to 8
   bytes, and contain
   at least capacity * sizeof(LiberaCpuTopologyNode) bytes. NULL nodes/scratch
   are allowed only at capacity=0. Capacity must cover the entire live system;
   this is not a paginated read. On any failure *written=0 and nodes is
   unchanged. Scratch is always unspecified after the call; temporary C++
   objects are constructed only for the live count after host validation and
   are destroyed before return. The snapshot is
   historical after a simulation step; rebind/rebuild before consuming it and
   discard it on reset/release or scope retirement. Position is simulation
   space, group=0, order=particle spawn ID. No memory is retained by the host. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_snapshot(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], LiberaCpuTopologyNode* nodes,
    uint32_t capacity, void* scratch, uint64_t scratchBytes, uint32_t* written);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuTopologyJournalOptions) == 16 &&
    LIBERA_INTEROP_ALIGNOF(LiberaCpuTopologyJournalOptions) == 4 &&
    offsetof(LiberaCpuTopologyJournalOptions, version) == 0 &&
    offsetof(LiberaCpuTopologyJournalOptions, eventCapacityPerSystem) == 4 &&
    offsetof(LiberaCpuTopologyJournalOptions, maxStreamsPerEpoch) == 8 &&
    offsetof(LiberaCpuTopologyJournalOptions, reserved) == 12);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuTopologyLifecycleEvent) == 40 &&
    LIBERA_INTEROP_ALIGNOF(LiberaCpuTopologyLifecycleEvent) == 8 &&
    offsetof(LiberaCpuTopologyLifecycleEvent, kind) == 0 &&
    offsetof(LiberaCpuTopologyLifecycleEvent, reserved) == 4 &&
    offsetof(LiberaCpuTopologyLifecycleEvent, particle) == 8 &&
    offsetof(LiberaCpuTopologyLifecycleEvent, position) == 16);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuTopologyNode) == 104 &&
    LIBERA_INTEROP_ALIGNOF(LiberaCpuTopologyNode) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaCpuTopologyNode, scope) == 0 &&
    offsetof(LiberaCpuTopologyNode, owner) == 8 &&
    offsetof(LiberaCpuTopologyNode, instance) == 24 &&
    offsetof(LiberaCpuTopologyNode, generation) == 32 &&
    offsetof(LiberaCpuTopologyNode, system) == 40 &&
    offsetof(LiberaCpuTopologyNode, particle) == 56 &&
    offsetof(LiberaCpuTopologyNode, position) == 64 &&
    offsetof(LiberaCpuTopologyNode, group) == 88 &&
    offsetof(LiberaCpuTopologyNode, order) == 96);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_TOPOLOGY_H */
