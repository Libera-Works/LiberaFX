#include "LbInteropInternal.h"

using namespace liberafx::interop_detail;

// Particle Field (docs/design/field-kinds.md §10.6): GPU-gathered grids the engines read back.
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_particle_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t field, const uint32_t* dims, const uint32_t* cells)
{
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setParticleFieldSource(source, field, dims, cells));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_particle_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* collected)
{
    if (!collected) return LIBERA_INVALID_ARGUMENT;
    *collected = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        *collected = findSpawnableHost(host)->particleFieldSourceCollected(source) ? 1u : 0u;
        return LIBERA_OK;
    });
}
