#ifndef LIBERAFX_CPU_RIBBON_INTEROP_DRAFT_H
#define LIBERAFX_CPU_RIBBON_INTEROP_DRAFT_H

/* Internal draft ABI v1 only. Not registered in the production native plugin.
   Layouts and enum values are not yet a production compatibility promise. */
#include "liberafx/LbFlexiblePlaneDraw.h"

#ifdef __cplusplus
extern "C" {
#endif

#pragma pack(push, 8)
typedef struct LibraRibbonDraftLimits {
    uint64_t events, nodes, edges, groups, paths, pathIndices, points, vertices, indices;
    uint64_t profileKeys, preparedPoints;
} LibraRibbonDraftLimits;
typedef struct LibraRibbonDraftScope {
    uint64_t instance;
    uint8_t container[16], system[16];
} LibraRibbonDraftScope;
typedef struct LibraRibbonDraftKey {
    double distance, value, inSlope, outSlope, inWeight, outWeight;
    uint32_t interpolation, reserved;
} LibraRibbonDraftKey;
typedef struct LibraRibbonDraftPath {
    uint32_t vertexOffset, vertexCount, indexOffset, indexCount;
} LibraRibbonDraftPath;
typedef struct LibraRibbonDraftPacket {
    uint64_t epoch, revision;
    double effectTime;
    uint32_t mode, pathCount, vertexCount, indexCount;
} LibraRibbonDraftPacket;
typedef struct LibraRibbonDraftDiagnostic {
    uint32_t cause, stage, shortages, flags;
    uint64_t pendingEvents, liveNodes, streamsUsed, streamCapacity, streamsRequired;
    uint64_t firstRequiredPreparedPoints;
    LibraRibbonDraftLimits available, required;
    uint32_t profile, reserved;
} LibraRibbonDraftDiagnostic;
#pragma pack(pop)

LIBRA_INTEROP_API uint32_t LIBRA_INTEROP_CALL libra_ribbon_draft_abi_version(void);
/* Contexts are created ONLY by the C++ owner bridge, never by managed code.
   The context is playback-owned; a returned scope lease is not a renderer
   attachment. Repeated acquire of the same scope/system/relation returns the
   same lease and does not recreate or drain it. Limits apply on first create. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_acquire(
    uint64_t context, const LibraRibbonDraftScope* scope, uint32_t relation,
    const LibraRibbonDraftLimits* limits, uint64_t* lease);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_update(
    uint64_t context, uint64_t lease, double width, const LibraFlexiblePlaneOptions* plane,
    uint32_t mode, const LibraRibbonDraftKey* keys, uint32_t keyCount,
    uint32_t minimumSegments, double maxNormalizedStep);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_grow(
    uint64_t context, uint64_t lease, const LibraRibbonDraftLimits* limits);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_retry(uint64_t context, uint64_t lease);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_diagnostic(
    uint64_t context, uint64_t lease, LibraRibbonDraftDiagnostic* diagnostic);
/* Info and copy validate the live owner at the serialized host boundary.
   Copy requires the exact info epoch/revision. Outputs are disjoint, aligned,
   caller-owned and not retained. On error all arrays and packet are unchanged.
   Empty packet is successful with zero counts. GPU/in-flight copies are the
   adapter's responsibility, including cancellation and fence-based retirement. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_info(
    uint64_t context, uint64_t lease, LibraRibbonDraftPacket* packet);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_copy(
    uint64_t context, uint64_t lease, uint64_t epoch, uint64_t revision,
    LibraRibbonDraftPath* paths, uint32_t pathCapacity,
    LibraSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LibraRibbonDraftPacket* packet);
/* Retirement is accepted only after the actual scope/generation has retired;
   renderer detachment alone must never call this. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_retire(
    uint64_t context, uint64_t lease);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_draft_close(uint64_t context);

#ifdef __cplusplus
}
#endif
#endif
