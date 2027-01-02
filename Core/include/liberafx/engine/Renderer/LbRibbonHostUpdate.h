#pragma once

// #574: one update of a CPU ribbon from the host that plays it: everything ribbon_adapter::Geometry::update reads (values, particles or
// a Field's points, their values, broken links, surface edges), for every engine and the C ABI (libera_ribbon_adapter_update).

#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Renderer/LbRibbonAdapter.h"
#include "liberafx/engine/Renderer/LbRibbonParticleValues.h"

namespace liberafx::ribbon_adapter {

// Every number is the same but that of an overflow.
inline auto hostResult(Result result) noexcept -> LiberaResult
{
    return result == Result::ArithmeticOverflow ? LIBERA_ARITHMETIC_OVERFLOW : static_cast<LiberaResult>(result);
}

// A node's output in the scope. host and scope have to outlive the reader.
inline auto hostRead(const SpawnableHost& host, const SpawnableScope& scope) -> Read
{
    return [&host, &scope](const Id& source, double* values, std::uint8_t& width) -> LiberaResult {
        return hostResult(scope.kind == SpawnableScopeKind::Instance
            ? host.childValue(scope.containerId, scope.instanceId, source.data(), values, width)
            : host.rootValue(source.data(), values, width));
    };
}

// Whether the ribbon's topology runs on the engine's compute executor (#88; backend: the host's topologyBackend): the engine gives it one before the first update
// (Geometry::setTopologyCompute), or none when it has no compute.
inline auto wantsTopologyCompute(TopologyBackend backend, const Definition& definition) noexcept -> bool
{
    return definition.particles && backend == TopologyBackend::ComputeOnly;
}

inline auto updateFromHost(Geometry& geometry, const Definition& definition, HistoryScope& history, const SpawnableHost& host,
    const SpawnableScope& scope, const HostQualitySnapshot& quality, double time, const Camera& camera) -> LiberaResult
{
    static_assert(sizeof(LiberaCpuParticleSnapshot) == sizeof(CpuParticleSnapshot));
    // The readers hold one reference, which no std::function allocates for.
    const struct {
        const SpawnableHost& host;
        const SpawnableScope& scope;
        const Definition& definition;
    } from{host, scope, definition};
    const auto readParticles = from.definition.particles
        ? ReadParticles([&from](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t capacity, std::uint32_t& written) {
              auto* snapshots = reinterpret_cast<CpuParticleSnapshot*>(output);
              auto count = std::size_t{};
              const auto result = from.definition.field >= 0
                  ? from.host.cpuFieldRead(from.scope, static_cast<std::size_t>(from.definition.field), first, snapshots, nullptr, capacity, count)
                  : from.host.cpuParticleRead(from.scope, from.definition.source.data(), first, snapshots, nullptr, capacity, count);
              written = static_cast<std::uint32_t>(count);
              return hostResult(result);
          })
        : ReadParticles{};
    const auto readValues = from.definition.valueFloats() != 0 // the material's (#341) and the Render Graph's (#494)
        ? ReadParticleValues([&from](std::uint32_t first, float* output, std::uint32_t capacity, std::uint32_t& written) {
              return hostResult(readRibbonParticleValues(from.host, from.scope, from.definition, first, output, capacity, written));
          })
        : ReadParticleValues{};
    const auto readBrokenLinks = [&from](std::vector<std::uint64_t>& pairs) { // #193
        return hostResult(from.host.cpuBrokenLinks(from.scope, from.definition.source.data(), from.definition.field, from.definition.tear, pairs));
    };
    const auto readSurface = [&from](std::shared_ptr<const point_set::SurfaceEdges>& edges) { // #479
        return hostResult(from.host.cpuSurfaceEdges(from.scope, static_cast<std::size_t>(from.definition.surface), edges));
    };
    const auto readGroups = from.definition.topology.joinGroup != 0 // #524
        ? ReadParticleGroups([&from](std::uint32_t first, float* output, std::uint32_t capacity, std::uint32_t& written) {
              auto count = std::size_t{};
              const auto result = from.host.cpuParticleReadMaterialCustom(from.scope, from.definition.source.data(), first,
                  &from.definition.joinSlot, 1, output, capacity, count);
              written = static_cast<std::uint32_t>(count);
              return hostResult(result);
          })
        : ReadParticleGroups{};
    const auto readTiming = ReadParticleTiming([&from](std::uint32_t first, LiberaCpuParticleTiming* output, std::uint32_t capacity, std::uint32_t& written) { // #98
        return hostResult(readRibbonParticleTiming(from.host, from.scope, from.definition, first, output, capacity, written));
    });
    geometry.setQuality(quality); // #109
    if (definition.renderGraph && definition.renderGraph->readsTime()) // #562
    {
        auto clock = ScopeClock{};
        if (const auto result = host.scopeClock(scope, clock); result != Result::Ok) return hostResult(result);
        geometry.setClock(clock);
    }
    geometry.setTopologyBackend(static_cast<std::uint32_t>(host.topologyBackend()));
    return geometry.update(definition, history, hostRead(host, scope), time, camera, readParticles, readValues, readBrokenLinks, readSurface, readGroups,
        readTiming);
}

}
