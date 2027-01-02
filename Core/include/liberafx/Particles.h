#ifndef LIBERAFX_PARTICLES_H
#define LIBERAFX_PARTICLES_H

/* LIBERA FX C interface: CPU particles: counts, reads, events, sorting and custom textures. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
/* #144: particle values are float (binary32), as the simulation stores them. 48 bytes. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuParticleSnapshot {
    uint64_t id;
    float position[3];
    float color[4];
    float size[2];
    float random; /* #416: the particle's own random value, 0 to 1, as LiberaRenderParticle has it */
} LiberaCpuParticleSnapshot;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuParticleTiming { double age, life; } LiberaCpuParticleTiming;
/* Caller-owned arrays, capacity 1..256. timings may be NULL. Root scope uses a
   zero container and instanceId=0. written may be shorter at the live range end. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaCpuParticleSnapshot snapshots[],
    LiberaCpuParticleTiming timings[], uint32_t capacity, uint32_t* outWritten);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_count(
    LiberaSpawnableHostHandle host, const uint8_t systemId[16], uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_at(
    LiberaSpawnableHostHandle host, const uint8_t systemId[16], uint32_t index, LiberaCpuParticleSnapshot* out);
/* Optional animation timing. The existing 80-byte particle snapshot is unchanged.
   A zero container UUID and instanceId=0 select the root effect. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_timing(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t index, double* outAge, double* outLife);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_count(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_at(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t index, LiberaCpuParticleSnapshot* out);

/* #109 counted drops: CPU particle spawns beyond capacity, Event Points beyond their limit and signals beyond
   their queue since the host started. The effect keeps running; engines report a warning when a count grows. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_drops(
    LiberaSpawnableHostHandle host, uint64_t* outSpawns, uint64_t* outEvents, uint64_t* outSignals);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuParticleSnapshot) == 48 &&
    offsetof(LiberaCpuParticleSnapshot, color) == 20);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuParticleTiming) == 16 &&
    LIBERA_INTEROP_ALIGNOF(LiberaCpuParticleTiming) == 8);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_PARTICLES_H */
