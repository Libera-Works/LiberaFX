#ifndef LIBERAFX_CONSTRAINTS_H
#define LIBERAFX_CONSTRAINTS_H

/* LIBERA FX C interface: Constraints: the constraint data of a GPU program. */

#include "liberafx/Base.h"
#include "liberafx/Gpu.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

/* #193, #469: one Constraint of the program; the Constraints run in order, each after its own link topologies
   (LIBERA_GPU_TOPOLOGY_LINKS, whose `constraint` is the index); restScaleOffset and tensionOffset
   are 0xffffffff when the program has no RestScale or Tension attribute. shapes: shapeCount Constraint
   Shapes of eight floats as GpuConstraint.lsl reads them (center and kind, size and 0); collideRadius (metres) and
   collideFriction (the share of the sliding a substep takes) count for all of them.
   tetherLength: the most a tether lets its particles go apart, as a share of the distance at which its topology joined them. linkWordsPerParticle: the Links buffer holds 4 header words, then this many a slot. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuConstraints {
    uint32_t structSize;
    uint32_t iterations, substeps;
    float compliance, bendCompliance, damping, breakStretch;
    float collideRadius, collideFriction, tetherLength;
    uint32_t shapeCount;
    float shapes[64];
    uint32_t idOffset, prevOffset, linkOffset, restOffset, invMassOffset, restScaleOffset, tensionOffset;
    uint32_t scratchFloat4PerParticle, linkWordsPerParticle;
} LiberaGpuConstraints;
/* constraint: 0 .. constraintCount - 1 of LiberaGpuProgramInfo. LIBERA_INVALID_ARGUMENT outside it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_constraints(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t constraint, LiberaGpuConstraints* outConstraints);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_CONSTRAINTS_H */
