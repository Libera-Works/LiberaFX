#pragma once
#include "liberafx/LbInterop.h"

/* INTERNAL clock / exact lifecycle fixture verification, NOT a general Host API.
   No package/callback pointers are accepted. Calls except release require the
   creating thread. Handles never recycle. Validation is CPU preflight only:
   adapters must supply actual fence-completed GPU readback, not a success flag.
   claim/ACK may only target the adapter's CURRENT selected cohort. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuVerificationHostSnapshot {
    uint64_t generation, revision, inputRevision, scopeRevision;
    double realTime, realDelta, effectTime, effectDelta, timeScale;
    uint32_t pendingEvents, flags; /* ABI 3: bit0 terminal; bit1 lifecycle fixture; bit2 root-control ABI1. */
} LiberaGpuVerificationHostSnapshot;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGpuVerificationEventCursor {
    uint64_t generation, revision, inputRevision, scopeRevision, sequence;
} LiberaGpuVerificationEventCursor;

#ifdef __cplusplus
static_assert(sizeof(LiberaGpuVerificationHostSnapshot) == 80);
static_assert(sizeof(LiberaGpuVerificationEventCursor) == 40);
static_assert(sizeof(LiberaSpriteVertex) == 36);
extern "C" {
#endif
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_abi_version(void);
/* Additive control ABI 1, independent of existing verification ABI 3.
   Clock-fixture ONLY, empty events; NOT CPU topology verification.
   actual16 is a real asynchronous GPU control receipt, never particle/vertex/
   image data. expected8 = scope2,nonce2,source,target,timeBits,policy.
   The adapter owns GPU receipt provenance/completion and current-cohort gate. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_gpu_control_clock_abi_version(void);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_control_clock_validate(
    uint64_t candidate, uint64_t source, uint64_t inputRevision,
    const uint32_t* actual16, const uint32_t* expected8);
/* Additive ROOT ABI1. Explicit fresh, owned real Host from authored v11 ROOT
   bytecode (not an LFXP, not a borrowed ordinary Host). Only audited time/
   lifetime query nodes; no children/ports/callbacks/particle-dependent events.
   Fixed scale1, no automatic idle destroy. Zero-time ForceRoot may stage ONE
   real ForceTerminated event. Receipt policy bit15 attests GPU terminal clear.
   CURRENT selected cohort only may claim/ACK via the existing event functions. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_gpu_control_root_abi_version(void);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_control_root_create(
    const uint8_t* bytecode, uint32_t byteCount, uint64_t inputRevision,
    uint64_t* outHandle, LiberaGpuVerificationHostSnapshot* outSnapshot);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_control_root_validate(
    uint64_t candidate, uint64_t source, uint64_t inputRevision,
    const uint32_t* actual16, const uint32_t* expected8);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_create_events(
    uint64_t inputRevision, uint64_t* outHandle, LiberaGpuVerificationHostSnapshot* outSnapshot);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_prepare_event(
    uint64_t source, double time, double delta, uint64_t inputRevision,
    uint64_t* outHandle, LiberaGpuVerificationHostSnapshot* outSnapshot);
/* Borrowed spans: particles capacity records of LbGpuLayout.generated.h, IDs capacity*2 uints, plan capacity uints.
   Actual fence-completed GPU readback only; this function is NOT GPU proof.
   Candidate topology is write-once and must precede selected publication. */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_topology_prepare(
    uint64_t candidate, uint64_t source, const uint8_t* sourceParticles,
    const uint8_t* candidateParticles, const uint32_t* ids, const uint32_t* planned,
    uint32_t capacity, uint32_t start, uint32_t count, uint32_t sourceSelector,
    const uint32_t* receipt9);
/* CURRENT selected, nonterminal Host only (adapter obligation).
   CPU geometry copy, NEVER render/GPU completion. Counts changed on shortage;
   vertex/index output is untouched on failure. */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_ribbon_copy(
    uint64_t selected, LiberaSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, uint32_t* vertexCount, uint32_t* indexCount);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_create(
    double time, double delta, uint64_t inputRevision, uint64_t* outHandle,
    LiberaGpuVerificationHostSnapshot* outSnapshot);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_prepare(
    uint64_t source, double time, double delta, uint64_t inputRevision, uint64_t* outHandle,
    LiberaGpuVerificationHostSnapshot* outSnapshot);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_prepare_force(
    uint64_t source, uint64_t inputRevision, uint64_t* outHandle,
    LiberaGpuVerificationHostSnapshot* outSnapshot);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_validate(
    uint64_t candidate, uint64_t selected, uint64_t inputRevision, uint32_t sourceSelector,
    const uint32_t* actualReceipt9, const uint32_t* expectedReceipt9, uint32_t targetSelector);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_cancel(uint64_t handle);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_release(uint64_t handle);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_claim(
    uint64_t selected, LiberaGpuVerificationEventCursor* outCursor, LiberaSpawnableHostEvent* outEvent);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_ack(
    uint64_t selected, const LiberaGpuVerificationEventCursor* cursor);
#ifdef __cplusplus
}
#endif
