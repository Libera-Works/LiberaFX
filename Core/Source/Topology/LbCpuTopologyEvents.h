#pragma once

#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Topology/LbTopologySequential.h"

namespace liberafx::topology {

// Convert the complete, ordered journal for one CPU system to sequential
// events. Domain is the same scope/owner/instance/generation/system prefix
// used by its topologySnapshot, with particle=0. Births use simulation-space
// position, group=0 and order=particle ID; deaths carry only NodeRef.
// IDs must fit int64, as required by CpuParticleWorld::topologySnapshot.
//
// The caller must guarantee journal provenance, ordering and completeness:
// journal entries themselves do not contain a system or scope identity.
// Drained events must be retained until the matching sequential update commits;
// this function does not consume, acknowledge, or read the journal.
// If updateSequential reports InsufficientWork, retain the previous state,
// drained events and their matching final snapshot and retry with sufficient
// storage; failed output storage is unspecified. After a non-retryable
// updateSequential failure, such as irrecoverably invalid or incomplete event
// history or snapshot, do not advance from that state: discard it and call
// resetSequential for a new domain/lifetime, supplying a complete ordered
// birth/death history for the new lifetime. A reset alone cannot reconstruct
// missing history from the current snapshot.
// All buffers and written must be caller-owned and non-overlapping. On failure
// written is zero and output is unchanged. No allocation, retained pointers,
// simulation access, synchronization or renderer submission.
LIBERA_RUNTIME_CORE_API Result convertCpuTopologyEvents(NodeRef domain,
    const CpuParticleLifecycleEvent* events, std::size_t eventCount,
    SequentialEvent* output, std::size_t outputCapacity,
    std::size_t& written) noexcept;

}
