// Where models of CPU particles were drawn in the frame before (#573, docs/design/model-velocity.md). The rule is in LbDrawnPlaces.h.
#include "LbInteropInternal.h"
#include "liberafx/engine/Renderer/LbDrawnPlaces.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <new>

using namespace liberafx::interop_detail;

// Defined with the CPU particle interop (LbInteropCpuParticles.cpp): a zero container and instance 0 select the root.
auto readCpuParticleScope(const uint8_t containerId[16], uint64_t instanceId, liberafx::SpawnableScope& out) -> bool;

struct LiberaDrawnPlaces {
    liberafx::DrawnPlaces places;
};

static_assert(sizeof(LiberaCpuParticlePlace) == sizeof(liberafx::CpuParticlePlace) &&
    offsetof(LiberaCpuParticlePlace, mark) == offsetof(liberafx::CpuParticlePlace, mark) &&
    sizeof(LiberaCpuParticlePlaceEntry) == sizeof(liberafx::PlaceEntry) &&
    offsetof(LiberaCpuParticlePlaceEntry, mark) == offsetof(liberafx::PlaceEntry, mark) &&
    sizeof(LiberaCpuParticlePlaceMember) == sizeof(liberafx::PlaceMember) &&
    offsetof(LiberaCpuParticlePlaceMember, first) == offsetof(liberafx::PlaceMember, first));

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_places(LiberaSpawnableHostHandle host,
    const uint8_t containerId[16], uint64_t instanceId, const uint8_t systemId[16], uint32_t first, LiberaCpuParticlePlace places[],
    uint32_t capacity, uint32_t* outWritten)
{
    if (!containerId || !systemId || !places || capacity == 0 || !outWritten) return LIBERA_INVALID_ARGUMENT;
    *outWritten = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto written = std::size_t{};
        const auto result = findSpawnableHost(host)->cpuParticlePlaces(
            scope, systemId, first, capacity, reinterpret_cast<liberafx::CpuParticlePlace*>(places), written);
        *outWritten = static_cast<uint32_t>(written);
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_cpu_particle_place_entries(LiberaCpuParticlePlaceMember* inOutMember, uint32_t tables, uint64_t frame,
    const LiberaCpuParticlePlace* places, uint32_t count, LiberaCpuParticlePlaceEntry* entries, uint32_t* inOutFirst)
{
    if (!inOutMember || tables == 0 || !inOutFirst || (count != 0 && (!places || !entries))) return LIBERA_INVALID_ARGUMENT;
    auto member = liberafx::PlaceMember{};
    std::memcpy(&member, inOutMember, sizeof member);
    *inOutFirst = liberafx::addPlaceEntries(member, tables, frame, *inOutFirst, reinterpret_cast<const liberafx::CpuParticlePlace*>(places), count,
        reinterpret_cast<liberafx::PlaceEntry*>(entries));
    std::memcpy(inOutMember, &member, sizeof member);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_drawn_places_create(LiberaDrawnPlacesHandle* outPlaces)
{
    if (!outPlaces) return LIBERA_INVALID_ARGUMENT;
    *outPlaces = new (std::nothrow) LiberaDrawnPlaces{};
    return *outPlaces ? LIBERA_OK : LIBERA_OUT_OF_MEMORY;
}

void LIBERA_INTEROP_CALL libera_drawn_places_destroy(LiberaDrawnPlacesHandle places) { delete places; }

LiberaResult LIBERA_INTEROP_CALL libera_drawn_places_frame(LiberaDrawnPlacesHandle places, uint64_t frame, uint32_t discontinuity,
    const LiberaCpuParticlePlace* particles, const double* ages, const float* drawn, uint32_t count, float* before)
{
    if (!places || (count != 0 && (!particles || !ages || !drawn || !before))) return LIBERA_INVALID_ARGUMENT;
    try
    {
        places->places.frame(frame, discontinuity != 0);
        for (auto index = std::size_t{}; index < count; ++index)
        {
            double now[12], last[12];
            std::copy(drawn + index * 12, drawn + index * 12 + 12, now);
            places->places.move({particles[index].slot, particles[index].mark}, ages[index], now, last);
            for (auto value = 0; value < 12; ++value) before[index * 12 + value] = static_cast<float>(last[value]);
        }
    }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
    return LIBERA_OK;
}
