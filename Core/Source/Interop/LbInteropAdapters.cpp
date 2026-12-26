// #139 render adapters through the C ABI (liberafx/Renderer.h): ribbon geometry and procedural resources
// built by Core from a render description and a playing host.
#include "LbInteropInternal.h"
#include "LbInteropDrawDescriptionInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbRibbonParticleValues.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>

struct LiberaRibbonAdapter final {
    std::thread::id owner = std::this_thread::get_id();
    liberafx::ribbon_adapter::Definition definition;
    liberafx::ribbon_adapter::Geometry geometry;
    liberafx::ribbon_adapter::HistoryScope history;
    // #285: the last update's strip for further cameras (libera_ribbon_adapter_build_view).
    std::array<liberafx::ribbon_adapter::Geometry::Mesh, LIBERA_RIBBON_MAX_FURTHER_VIEWS> views;
    bool particleValues = false; // #341 libera_ribbon_adapter_set_particle_values
    explicit LiberaRibbonAdapter(const liberafx::ribbon_adapter::Definition& source)
        : definition(source), geometry(definition) {}
};

struct LiberaProceduralAdapter final {
    std::thread::id owner = std::this_thread::get_id();
    liberafx::procedural_adapter::Resource resource;
    std::string message; // asked for, not copied yet
    explicit LiberaProceduralAdapter(const liberafx::procedural_adapter::Definition& source) : resource(source) {}
};

namespace liberafx::interop_detail {
namespace interop_adapters_detail {

auto readScope(const LiberaAdapterScope* scope, SpawnableScope& out) -> bool
{
    out = {};
    if (!scope || scope->kind == 0) return !scope || scope->reserved == 0;
    if (scope->kind != 1 || scope->reserved) return false;
    out.kind = SpawnableScopeKind::Instance;
    std::memcpy(out.containerId, scope->container, sizeof(out.containerId));
    out.instanceId = scope->instance;
    return true;
}

auto cameraOf(const LiberaRibbonCamera& camera) -> ribbon_adapter::Camera
{
    auto result = ribbon_adapter::Camera{};
    std::copy(camera.position, camera.position + 3, result.position);
    std::copy(camera.back, camera.back + 3, result.back);
    std::copy(camera.projection, camera.projection + 4, result.projection);
    return result;
}

// The value reader the adapters share: a node's output in the scope.
auto valueReader(SpawnableHost& host, const SpawnableScope& scope) -> ribbon_adapter::Read
{
    return [&host, &scope](const ribbon_adapter::Id& source, double* values, std::uint8_t& width) -> LiberaResult {
        const auto result = scope.kind == SpawnableScopeKind::Instance
            ? host.childValue(scope.containerId, scope.instanceId, source.data(), values, width)
            : host.rootValue(source.data(), values, width);
        return toLiberaResult(result);
    };
}

} // namespace interop_adapters_detail
using namespace interop_adapters_detail;
} // namespace liberafx::interop_detail

using namespace liberafx::interop_detail;

namespace interop_adapters_c_detail {

template <class Function>
auto guardedAdapter(Function function) noexcept -> LiberaResult
{
    try {
        return function();
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    } catch (...) {
        return LIBERA_INTERNAL_ERROR;
    }
}

auto procedural(LiberaRenderDescriptionHandle description, uint32_t index) -> const liberafx::draw::ProceduralResource*
{
    return description && index < description->description.procedural.size()
        ? &description->description.procedural[index] : nullptr;
}

} // namespace interop_adapters_c_detail
using namespace interop_adapters_c_detail;

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_create(LiberaRenderDescriptionHandle description, uint32_t draw,
    LiberaRibbonAdapterHandle* outAdapter)
{
    if (!outAdapter) return LIBERA_INVALID_ARGUMENT;
    *outAdapter = nullptr;
    if (!description || draw >= description->description.draws.size()) return LIBERA_INVALID_ARGUMENT;
    const auto& ribbon = description->description.draws[draw].ribbon;
    if (!ribbon) return LIBERA_INVALID_ARGUMENT;
    return guardedAdapter([&]() -> LiberaResult {
        auto adapter = std::make_unique<LiberaRibbonAdapter>(*ribbon);
        *outAdapter = adapter.release();
        return LIBERA_OK;
    });
}

void LIBERA_INTEROP_CALL libera_ribbon_adapter_destroy(LiberaRibbonAdapterHandle adapter)
{
    delete adapter;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_reset(LiberaRibbonAdapterHandle adapter)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (adapter->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    adapter->geometry.reset();
    adapter->history.reset();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_update(LiberaRibbonAdapterHandle adapter,
    LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, double time, const LiberaRibbonCamera* camera)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (adapter->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    if (!camera || camera->structSize < sizeof(LiberaRibbonCamera)) return LIBERA_INVALID_ARGUMENT;
    auto readFrom = liberafx::SpawnableScope{};
    if (!readScope(scope, readFrom)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto& native = *findSpawnableHost(host);
        const auto view = cameraOf(*camera);
        const auto& definition = adapter->definition;
        const auto readParticles = definition.particles
            ? liberafx::ribbon_adapter::ReadParticles([&](std::uint32_t first, LiberaCpuParticleSnapshot* output,
                  std::uint32_t capacity, std::uint32_t& written) -> LiberaResult {
                  static_assert(sizeof(LiberaCpuParticleSnapshot) == sizeof(liberafx::CpuParticleSnapshot));
                  auto* snapshots = reinterpret_cast<liberafx::CpuParticleSnapshot*>(output);
                  auto count = std::size_t{};
                  const auto result = definition.field >= 0
                      ? native.cpuFieldRead(readFrom, static_cast<std::size_t>(definition.field), first, snapshots,
                            nullptr, capacity, count)
                      : native.cpuParticleRead(readFrom, definition.source.data(), first, snapshots, nullptr, capacity,
                            count);
                  written = static_cast<std::uint32_t>(count);
                  return toLiberaResult(result);
              })
            : liberafx::ribbon_adapter::ReadParticles{};
        const auto readValues = definition.valueFloats()
            ? liberafx::ribbon_adapter::ReadParticleValues([&](std::uint32_t first, float* output, std::uint32_t capacity,
                  std::uint32_t& written) -> LiberaResult {
                  return toLiberaResult(liberafx::ribbon_adapter::readRibbonParticleValues(native, readFrom, definition, first,
                      output, capacity, written));
              })
            : liberafx::ribbon_adapter::ReadParticleValues{};
        const auto readBrokenLinks = [&](std::vector<std::uint64_t>& pairs) -> LiberaResult {
            return toLiberaResult(native.cpuBrokenLinks(readFrom, definition.source.data(), definition.field, definition.tear, pairs));
        };
        const auto readSurface = [&](std::shared_ptr<const liberafx::point_set::SurfaceEdges>& edges) -> LiberaResult {
            return toLiberaResult(native.cpuSurfaceEdges(readFrom, static_cast<std::size_t>(definition.surface), edges));
        };
        adapter->geometry.setMaterialRows(adapter->particleValues);
        adapter->geometry.setQuality(native.hostQuality());
        adapter->geometry.setTopologyBackend(static_cast<std::uint32_t>(native.topologyBackend()));
        adapter->history.beginUpdate();
        return adapter->geometry.update(definition, adapter->history, valueReader(native, readFrom), time, view,
            readParticles, readValues, readBrokenLinks, readSurface);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_geometry(LiberaRibbonAdapterHandle adapter,
    const LiberaSpriteVertex** outVertices, const uint32_t** outIndices, LiberaRibbonCounts* outCounts)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!outVertices || !outIndices || !outCounts) return LIBERA_INVALID_ARGUMENT;
    *outVertices = adapter->geometry.vertices().data();
    *outIndices = adapter->geometry.indices().data();
    *outCounts = adapter->geometry.counts();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_build_view(LiberaRibbonAdapterHandle adapter, uint32_t slot,
    const LiberaRibbonCamera* camera, const LiberaSpriteVertex** outVertices, const uint32_t** outIndices,
    LiberaRibbonCounts* outCounts)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (adapter->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    if (!camera || camera->structSize < sizeof(LiberaRibbonCamera) || !outVertices || !outIndices || !outCounts ||
        slot >= adapter->views.size())
        return LIBERA_INVALID_ARGUMENT;
    return guardedAdapter([&]() -> LiberaResult {
        auto& mesh = adapter->views[slot];
        const auto result = adapter->geometry.buildView(cameraOf(*camera), mesh);
        *outVertices = mesh.vertices.data();
        *outIndices = mesh.indices.data();
        *outCounts = mesh.counts;
        return result;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_build_mesh(LiberaRibbonAdapterHandle adapter, uint8_t build)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (adapter->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    adapter->geometry.setBuildMesh(build != 0);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_build_pending(LiberaRibbonAdapterHandle adapter,
    LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, const LiberaRibbonCamera* camera)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (adapter->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    if (!camera || camera->structSize < sizeof(LiberaRibbonCamera)) return LIBERA_INVALID_ARGUMENT;
    auto readFrom = liberafx::SpawnableScope{};
    if (!readScope(scope, readFrom)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto& native = *findSpawnableHost(host);
        return adapter->geometry.buildPending(adapter->definition, valueReader(native, readFrom), cameraOf(*camera));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_particle_values(LiberaRibbonAdapterHandle adapter, uint8_t enabled)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (adapter->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    adapter->particleValues = enabled != 0;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_particle_values(LiberaRibbonAdapterHandle adapter, uint32_t slot,
    LiberaRibbonParticleValues* outValues)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!outValues || outValues->structSize < sizeof(LiberaRibbonParticleValues) ||
        (slot != LIBERA_RIBBON_OWN_STRIP && slot >= adapter->views.size()))
        return LIBERA_INVALID_ARGUMENT;
    const auto& rows = slot == LIBERA_RIBBON_OWN_STRIP ? adapter->geometry.materialRows() : adapter->views[slot].material;
    const auto structSize = outValues->structSize;
    *outValues = {};
    outValues->structSize = structSize;
    outValues->rowCount = static_cast<std::uint32_t>(rows.values.size());
    outValues->extraCount = rows.extraCount;
    outValues->vertexCount = static_cast<std::uint32_t>(rows.rows.size() / 2);
    outValues->values = rows.values.data();
    outValues->extra = rows.extra.data();
    outValues->vertexRows = rows.rows.data();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_surface_normals(LiberaRibbonAdapterHandle adapter, uint8_t enabled)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (adapter->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    adapter->geometry.setSurfaceNormals(enabled != 0);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_surface_normals(LiberaRibbonAdapterHandle adapter, uint32_t slot,
    const float** outNormals, uint32_t* outVertexCount)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!outNormals || !outVertexCount || (slot != LIBERA_RIBBON_OWN_STRIP && slot >= adapter->views.size())) return LIBERA_INVALID_ARGUMENT;
    const auto own = slot == LIBERA_RIBBON_OWN_STRIP;
    const auto& normals = own ? adapter->geometry.surfaceNormals() : adapter->views[slot].normals;
    const auto count = own ? adapter->geometry.counts().vertices : adapter->views[slot].counts.vertices;
    *outNormals = normals.empty() ? nullptr : normals.data();
    *outVertexCount = normals.empty() ? 0u : count;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_topology_compute(LiberaRibbonAdapterHandle adapter,
    const LiberaTopologyComputeExecutor* executor)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (adapter->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    if (executor && (executor->structSize < sizeof(LiberaTopologyComputeExecutor) || !executor->run))
        return LIBERA_INVALID_ARGUMENT;
    return guardedAdapter([&]() -> LiberaResult {
        if (!executor)
        {
            adapter->geometry.setTopologyCompute({});
            return LIBERA_OK;
        }
        const auto run = executor->run;
        auto* const user = executor->user;
        adapter->geometry.setTopologyCompute([run, user](const LiberaTopologyComputeFrame& frame,
                                                 LiberaTopologyComputeReadback& readback) {
            return run(user, &frame, &readback);
        });
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_topology_status(LiberaRibbonAdapterHandle adapter,
    LiberaTopologyStatus* outStatus)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!outStatus || outStatus->structSize < sizeof(LiberaTopologyStatus)) return LIBERA_INVALID_ARGUMENT;
    const auto& status = adapter->geometry.topologyStatus();
    auto out = LiberaTopologyStatus{};
    out.structSize = sizeof out;
    out.backend = status.backend;
    out.lastOnCompute = status.lastOnCompute ? 1u : 0u;
    out.fallback = status.fallback;
    out.computeUpdates = status.computeUpdates;
    out.cpuUpdates = status.cpuUpdates;
    *outStatus = out;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_topology_backend(LiberaSpawnableHostHandle host,
    uint32_t* outBackend)
{
    if (!outBackend) return LIBERA_INVALID_ARGUMENT;
    *outBackend = LIBERA_TOPOLOGY_BACKEND_PARENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        *outBackend = static_cast<uint32_t>(findSpawnableHost(host)->topologyBackend());
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_count(LiberaRenderDescriptionHandle description,
    uint32_t* outCount)
{
    if (!description || !outCount) return LIBERA_INVALID_ARGUMENT;
    *outCount = static_cast<uint32_t>(description->description.procedural.size());
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural(LiberaRenderDescriptionHandle description,
    uint32_t index, LiberaProceduralResource* out)
{
    const auto* resource = procedural(description, index);
    if (!resource || !out || out->structSize < offsetof(LiberaProceduralResource, textureOutputs)) return LIBERA_INVALID_ARGUMENT;
    const auto& definition = resource->definition;
    auto full = LiberaProceduralResource{};
    full.structSize = sizeof(full);
    full.kind = definition.kind;
    std::memcpy(full.nodeId, resource->nodeId.data(), 16);
    full.resolution = definition.resolution;
    full.blend = static_cast<std::uint32_t>(definition.blend);
    full.doubleSided = definition.doubleSided ? 1u : 0u;
    full.emission = definition.emission;
    full.cutoff = definition.cutoff;
    full.textureCount = static_cast<uint32_t>(resource->textures.size());
    full.inputCount = static_cast<uint32_t>(definition.inputs.size());
    static_assert(sizeof(liberafx::draw::Id) == sizeof(*full.textureProducers));
    full.textureProducers = reinterpret_cast<const uint8_t(*)[16]>(resource->textures.data());
    full.constant = resource->identity.empty() ? 0u : 1u;
    full.retainedBytes = resource->retainedBytes;
    static_assert(sizeof(liberafx::draw::TextureOutput) == sizeof(*full.textureOutputs));
    full.textureOutputs = reinterpret_cast<const uint32_t*>(resource->textureOutputs.data());
    // A host built against an older header gets what its structure holds.
    full.structSize = std::min<uint32_t>(out->structSize, sizeof(full));
    std::memcpy(out, &full, full.structSize);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_identity(
    LiberaRenderDescriptionHandle description, uint32_t index, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount)
{
    const auto* resource = procedural(description, index);
    if (!resource || !outByteCount) return LIBERA_INVALID_ARGUMENT;
    const auto& identity = resource->identity;
    *outByteCount = identity.size();
    if (identity.empty()) return LIBERA_OK;
    if (!destination || capacity < identity.size()) return LIBERA_INSUFFICIENT_WORK;
    std::memcpy(destination, identity.data(), identity.size());
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_asset_name(
    LiberaRenderDescriptionHandle description, uint32_t index, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount)
{
    const auto* resource = procedural(description, index);
    if (!resource || !outByteCount) return LIBERA_INVALID_ARGUMENT;
    return guardedAdapter([&]() -> LiberaResult {
        const auto name = liberafx::draw::assetName(*resource);
        *outByteCount = name.size();
        if (!destination || capacity < name.size()) return LIBERA_INSUFFICIENT_WORK;
        std::memcpy(destination, name.data(), name.size());
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_create(LiberaRenderDescriptionHandle description,
    uint32_t index, LiberaProceduralAdapterHandle* outAdapter)
{
    if (!outAdapter) return LIBERA_INVALID_ARGUMENT;
    *outAdapter = nullptr;
    const auto* resource = procedural(description, index);
    if (!resource) return LIBERA_INVALID_ARGUMENT;
    return guardedAdapter([&]() -> LiberaResult {
        auto adapter = std::make_unique<LiberaProceduralAdapter>(resource->definition);
        const auto result = adapter->resource.initialize();
        if (result != LIBERA_OK) return result;
        *outAdapter = adapter.release();
        return LIBERA_OK;
    });
}

void LIBERA_INTEROP_CALL libera_procedural_adapter_destroy(LiberaProceduralAdapterHandle adapter)
{
    delete adapter;
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_update(LiberaProceduralAdapterHandle adapter,
    LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, double time, uint32_t* outDirty)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (adapter->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    if (!outDirty) return LIBERA_INVALID_ARGUMENT;
    *outDirty = 0;
    auto readFrom = liberafx::SpawnableScope{};
    if (!readScope(scope, readFrom)) return LIBERA_INVALID_ARGUMENT;
    auto dirty = false;
    const auto finish = [&](LiberaResult result) {
        *outDirty = dirty ? 1u : 0u;
        return result;
    };
    if (!host) {
        // No host: unconnected inputs only (their defaults).
        const auto read = liberafx::ribbon_adapter::Read(
            [](const liberafx::ribbon_adapter::Id&, double*, std::uint8_t&) -> LiberaResult { return LIBERA_NOT_READY; });
        return guardedAdapter([&]() { return finish(adapter->resource.update(read, time, dirty)); });
    }
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto& native = *findSpawnableHost(host);
        const auto points = [&](std::uint32_t index, liberafx::point_set::PointSet& set) {
            return native.pointSet(readFrom, index, set) == liberafx::Result::Ok;
        };
        return finish(adapter->resource.update(valueReader(native, readFrom), time, dirty, points));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_model(LiberaProceduralAdapterHandle adapter,
    LiberaProceduralModelView* outView)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!outView) return LIBERA_INVALID_ARGUMENT;
    if (adapter->resource.definition().kind != LIBERA_PROCEDURAL_KIND_MODEL) return LIBERA_INVALID_ARGUMENT;
    return adapter->resource.view(*outView);
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_message(LiberaProceduralAdapterHandle adapter,
    char* destination, uint64_t capacity, uint64_t* outByteCount)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!outByteCount || (!destination && capacity != 0)) return LIBERA_INVALID_ARGUMENT;
    return guardedAdapter([&]() -> LiberaResult {
        if (adapter->message.empty()) adapter->message = adapter->resource.takeMessage();
        *outByteCount = adapter->message.size();
        if (capacity < adapter->message.size()) return LIBERA_INSUFFICIENT_WORK;
        std::copy(adapter->message.begin(), adapter->message.end(), destination);
        adapter->message.clear();
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_pixel(LiberaProceduralAdapterHandle adapter,
    const LiberaProceduralPixelProgram** outProgram, const float** outRows, uint32_t* outRowCount)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!outProgram || !outRows || !outRowCount) return LIBERA_INVALID_ARGUMENT;
    if (adapter->resource.definition().kind == LIBERA_PROCEDURAL_KIND_MODEL) return LIBERA_INVALID_ARGUMENT;
    *outProgram = &adapter->resource.definition().pixel;
    *outRows = adapter->resource.rows().data();
    *outRowCount = static_cast<uint32_t>(adapter->resource.rows().size() / 4);
    return LIBERA_OK;
}

} // extern "C"
