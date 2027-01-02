// #139 render adapters through the C ABI (liberafx/Renderer.h): ribbon geometry and procedural resources
// built by Core from a render description and a playing host.
#include "LbInteropInternal.h"
#include "LbInteropDrawDescriptionInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Procedural/LbModelBuffers.h"
#include "liberafx/engine/Renderer/LbRibbonHostUpdate.h"
#include "liberafx/engine/Renderer/LbRibbonStrip.h"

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
    return ribbon_adapter::hostRead(host, scope);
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

// The strip of the last update, or that of a further view.
auto stripIn(const LiberaRibbonAdapter& adapter, std::uint32_t slot) -> liberafx::ribbon_adapter::Strip
{
    return slot == LIBERA_RIBBON_OWN_STRIP ? liberafx::ribbon_adapter::stripOf(adapter.geometry)
        : liberafx::ribbon_adapter::stripOf(adapter.views[slot]);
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
        adapter->geometry.setMaterialRows(adapter->particleValues);
        adapter->history.beginUpdate();
        return liberafx::ribbon_adapter::updateFromHost(adapter->geometry, adapter->definition, adapter->history, native, readFrom,
            native.hostQuality(), time, cameraOf(*camera));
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

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_camera(LiberaRibbonAdapterHandle adapter, const LiberaRibbonHostCamera* camera,
    LiberaRibbonCamera* outCamera)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!camera || camera->structSize < sizeof(LiberaRibbonHostCamera) || !outCamera || outCamera->structSize < sizeof(LiberaRibbonCamera))
        return LIBERA_INVALID_ARGUMENT;
    auto host = liberafx::ribbon_adapter::HostCamera{};
    auto space = liberafx::ribbon_adapter::HostSpace{};
    host.present = camera->present != 0;
    std::copy_n(camera->position, 3, host.position);
    std::copy_n(camera->forward, 3, host.forward);
    std::copy_n(camera->projection, 4, host.projection);
    std::copy_n(camera->axes, 9, &space.axes[0][0]);
    std::copy_n(camera->origin, 3, space.origin);
    auto view = liberafx::ribbon_adapter::Camera{};
    // The projection is in effect space already: a basis of one unit a metre leaves it.
    const auto error = liberafx::ribbon_adapter::cameraFromHost(host, space, liberafx::CoordinateBasis{},
        adapter->definition.options.facing == 1, view);
    if (error != liberafx::ribbon_adapter::CameraError::None)
        return error == liberafx::ribbon_adapter::CameraError::Singular ? LIBERA_INVALID_ARGUMENT : LIBERA_NON_FINITE;
    std::copy_n(view.position, 3, outCamera->position);
    std::copy_n(view.back, 3, outCamera->back);
    std::copy_n(view.projection, 4, outCamera->projection);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_decide_strip(LiberaRibbonAdapterHandle adapter, uint8_t off, uint8_t camera,
    uint8_t unseen, uint32_t* outBuild)
{
    using Build = liberafx::ribbon_adapter::StripBuild;
    static_assert(static_cast<std::uint32_t>(Build::Build) == LIBERA_RIBBON_STRIP_BUILD &&
        static_cast<std::uint32_t>(Build::KeepLast) == LIBERA_RIBBON_STRIP_KEEP_LAST &&
        static_cast<std::uint32_t>(Build::Nothing) == LIBERA_RIBBON_STRIP_NOTHING);
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (adapter->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    if (!outBuild) return LIBERA_INVALID_ARGUMENT;
    const auto build = liberafx::ribbon_adapter::stripBuild(adapter->definition, {off != 0, camera != 0, unseen != 0});
    adapter->geometry.setBuildMesh(build == Build::Build);
    *outBuild = static_cast<std::uint32_t>(build);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_strip_info(LiberaRibbonAdapterHandle adapter, uint32_t slot,
    LiberaRibbonStripInfo* outInfo)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!outInfo || outInfo->structSize < sizeof(LiberaRibbonStripInfo) || (slot != LIBERA_RIBBON_OWN_STRIP && slot >= adapter->views.size()))
        return LIBERA_INVALID_ARGUMENT;
    const auto strip = stripIn(*adapter, slot);
    outInfo->vertices = strip.counts.vertices;
    outInfo->indices = strip.counts.indices;
    outInfo->valueRows = static_cast<std::uint32_t>(strip.material->values.size());
    outInfo->valueRowTexels = liberafx::ribbon_adapter::valueRowTexels(*strip.material);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_write_strip(LiberaRibbonAdapterHandle adapter, uint32_t slot,
    const LiberaRibbonStripTarget* target, float* outBox)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!target || target->structSize < sizeof(LiberaRibbonStripTarget) || !outBox ||
        (slot != LIBERA_RIBBON_OWN_STRIP && slot >= adapter->views.size()))
        return LIBERA_INVALID_ARGUMENT;
    auto strip = stripIn(*adapter, slot);
    if (strip.counts.vertices != 0 && !target->vertices) return LIBERA_INVALID_ARGUMENT;
    const auto fits = [target](std::uint32_t offset, std::size_t size) {
        return offset == LIBERA_RIBBON_NO_PART || offset + size <= target->vertexStride;
    };
    if (!fits(target->position, 12) || !fits(target->normal, 12) || !fits(target->tangent, 12) || !fits(target->color, 16) || !fits(target->uv, 8))
        return LIBERA_INVALID_ARGUMENT;
    if (target->normal == LIBERA_RIBBON_NO_PART && target->tangent == LIBERA_RIBBON_NO_PART) strip.normals = nullptr;
    const auto put = [](std::uint8_t* vertex, std::uint32_t offset, const auto& values) {
        if (offset != LIBERA_RIBBON_NO_PART) std::memcpy(vertex + offset, values, sizeof(values));
    };
    auto box = liberafx::ribbon_adapter::StripBox{};
    const auto error = liberafx::ribbon_adapter::readStrip(strip, target->firstValueRow, box,
        [target, &put](std::uint32_t index, const liberafx::ribbon_adapter::StripVertex& from) {
            auto* vertex = static_cast<std::uint8_t*>(target->vertices) + std::size_t{index} * target->vertexStride;
            put(vertex, target->position, from.position);
            put(vertex, target->normal, from.normal);
            put(vertex, target->tangent, from.tangent);
            put(vertex, target->color, from.color);
            put(vertex, target->uv, from.uv);
            if (target->segments) std::copy_n(from.segment, 2, target->segments + std::size_t{index} * 2);
        });
    if (error != liberafx::ribbon_adapter::StripError::None)
        return error == liberafx::ribbon_adapter::StripError::Normals ? LIBERA_INVALID_BINARY : LIBERA_NON_FINITE;
    if (target->valueRows) liberafx::ribbon_adapter::packValueRows(*strip.material, target->valueRows);
    if (target->indices) std::copy_n(strip.indices, strip.counts.indices, target->indices);
    std::copy_n(box.minimum, 3, outBox);
    std::copy_n(box.maximum, 3, outBox + 3);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_wants_topology_compute(LiberaRibbonAdapterHandle adapter,
    LiberaSpawnableHostHandle host, uint32_t* outWants)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!outWants) return LIBERA_INVALID_ARGUMENT;
    *outWants = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        *outWants = liberafx::ribbon_adapter::wantsTopologyCompute(findSpawnableHost(host)->topologyBackend(), adapter->definition) ? 1u : 0u;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_take_fallback(LiberaRibbonAdapterHandle adapter, uint32_t* outFallback)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (adapter->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    if (!outFallback) return LIBERA_INVALID_ARGUMENT;
    *outFallback = adapter->geometry.takeFallback();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_input_read(LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, const uint8_t* source,
    uint32_t component, uint32_t width, double* outValues)
{
    auto readFrom = liberafx::SpawnableScope{};
    if (!outValues || !readScope(scope, readFrom)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto& native = *findSpawnableHost(host);
        auto values = std::array<double, 4>{};
        std::copy_n(outValues, 4, values.begin());
        const auto result = liberafx::ribbon_adapter::readInputValue(source, component, width,
            [&](const std::uint8_t* node, double* lanes, std::uint8_t& given) {
                return liberafx::ribbon_adapter::hostResult(readFrom.kind == liberafx::SpawnableScopeKind::Instance
                    ? native.childValue(readFrom.containerId, readFrom.instanceId, node, lanes, given) : native.rootValue(node, lanes, given));
            }, values);
        if (result == LIBERA_OK) std::copy(values.begin(), values.end(), outValues);
        return result;
    });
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
    full.flags = (definition.doubleSided ? LIBERA_PROCEDURAL_DOUBLE_SIDED : 0u) | (definition.receivesFog ? 0u : LIBERA_PROCEDURAL_IGNORES_FOG);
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
    full.path = resource->path.c_str();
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

LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_left_out(
    LiberaRenderDescriptionHandle description, uint32_t index, const char* effect, char* text, uint32_t capacity, uint32_t* outBytes)
{
    const auto* resource = procedural(description, index);
    if (!resource || resource->kind != liberafx::draw::ProceduralKind::Texture || !effect || !text || capacity == 0 || !outBytes)
        return LIBERA_INVALID_ARGUMENT;
    return guardedAdapter([&]() -> LiberaResult {
        const auto node = std::string_view{reinterpret_cast<const char*>(resource->nodeId.data()), resource->nodeId.size()};
        const auto line = liberafx::draw::pictureLeftOut(effect, node, resource->definition.name, resource->identity.empty());
        *outBytes = static_cast<uint32_t>(line.size());
        text[line.copy(text, capacity - 1)] = '\0';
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

LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_write(const LiberaProceduralModelView* view, const LiberaCoordinateBasis* basis,
    const LiberaProceduralModelTarget* target, LiberaProceduralModelWritten* written, uint32_t* outWrote, float* outBox)
{
    if (!view || !basis || !target || target->structSize < sizeof(LiberaProceduralModelTarget) || !written || !outWrote || !outBox)
        return LIBERA_INVALID_ARGUMENT;
    const auto axes = liberafx::CoordinateBasis{{basis->axisX, basis->axisY, basis->axisZ}, basis->unitsPerMetre};
    const auto fits = [target](std::uint32_t offset, std::size_t size) {
        return offset == LIBERA_PROCEDURAL_NO_PART || offset + size <= target->vertexStride;
    };
    if (!liberafx::validCoordinateBasis(axes) || (view->vertexCount != 0 && (!view->vertices || !target->vertices)) ||
        (view->indexCount != 0 && (!view->indices || !target->indices)) || !fits(target->position, 12) || !fits(target->normal, 12) ||
        !fits(target->tangent, 16) || !fits(target->color, 16) || !fits(target->uv, 8) || !fits(target->uv2, 8))
        return LIBERA_INVALID_ARGUMENT;
    auto writer = liberafx::procedural_adapter::ModelWriter(axes, target->frontAlongNormal != 0,
        {written->vertexRevision, written->indexRevision, written->vertexCount, written->indexCount,
            {written->pivot[0], written->pivot[1], written->pivot[2]}});
    const auto change = writer.changed(*view);
    const auto put = [](std::uint8_t* vertex, std::uint32_t offset, const auto& values) {
        if (offset != LIBERA_PROCEDURAL_NO_PART) std::memcpy(vertex + offset, values, sizeof(values));
    };
    if (change.vertices)
        writer.writeVertices(*view, [target, &put](std::uint32_t index, const LiberaProceduralModelVertex& from) {
            auto* vertex = static_cast<std::uint8_t*>(target->vertices) + std::size_t{index} * target->vertexStride;
            put(vertex, target->position, from.position);
            put(vertex, target->normal, from.normal);
            put(vertex, target->tangent, from.tangent);
            put(vertex, target->color, from.color);
            put(vertex, target->uv, from.uv);
            put(vertex, target->uv2, from.uv2);
        });
    if (change.triangles) writer.writeTriangles(*view, [target](std::uint32_t index, std::uint32_t corner) { target->indices[index] = corner; });
    const auto& now = writer.written();
    written->vertexRevision = now.vertexRevision;
    written->indexRevision = now.indexRevision;
    written->vertexCount = now.vertexCount;
    written->indexCount = now.indexCount;
    std::copy_n(now.pivot.data(), 3, written->pivot);
    *outWrote = (change.vertices ? LIBERA_PROCEDURAL_WROTE_VERTICES : 0u) | (change.triangles ? LIBERA_PROCEDURAL_WROTE_TRIANGLES : 0u);
    const auto box = writer.box(*view);
    std::copy_n(box.low.data(), 3, outBox);
    std::copy_n(box.high.data(), 3, outBox + 3);
    return LIBERA_OK;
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

LiberaResult LIBERA_INTEROP_CALL libera_procedural_texture_problem(uint32_t resolution, uint32_t deviceMaximum, uint64_t availableBytes,
    char* text, uint32_t capacity, uint32_t* outBytes)
{
    if (!outBytes || (!text && capacity != 0)) return LIBERA_INVALID_ARGUMENT;
    *outBytes = 0;
    if (capacity != 0) text[0] = '\0';
    try
    {
        auto message = liberafx::procedural_adapter::textureSizeProblem(resolution, deviceMaximum);
        if (message.empty()) message = liberafx::procedural_adapter::textureMemoryProblem(resolution, availableBytes);
        *outBytes = static_cast<uint32_t>(message.size());
        if (capacity != 0) text[message.copy(text, capacity - 1)] = '\0';
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
    return LIBERA_OK;
}

} // extern "C"
