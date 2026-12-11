// #139 render adapters through the C ABI (liberafx/LbInteropAdapters.h): ribbon geometry and procedural resources
// built by Core from a render description and a playing host.
#include "LbInteropInternal.h"
#include "LbInteropDrawDescriptionInternal.h"
#include "liberafx/LbInteropAdapters.h"
#include "liberafx/detail/LbJson.h"

#include <algorithm>
#include <cmath>
#include <map>

struct LiberaRibbonAdapter final {
    std::thread::id owner = std::this_thread::get_id();
    liberafx::ribbon_adapter::Definition definition;
    liberafx::ribbon_adapter::Geometry geometry;
    liberafx::ribbon_adapter::HistoryScope history;
    explicit LiberaRibbonAdapter(const liberafx::ribbon_adapter::Definition& source)
        : definition(source), geometry(definition) {}
};

struct LiberaProceduralAdapter final {
    std::thread::id owner = std::this_thread::get_id();
    liberafx::procedural_adapter::Resource resource;
    explicit LiberaProceduralAdapter(const liberafx::procedural_adapter::Definition& source) : resource(source) {}
};

namespace liberafx::interop_detail {
namespace {

using Id = draw::Id;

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

// ---- proceduralResources (the same rules the engine adapters applied) ----

auto parseId(std::string_view text, Id& out) -> bool
{
    if (text.size() != 36) return false;
    auto output = std::size_t{};
    auto high = -1;
    for (auto index = std::size_t{}; index < text.size(); ++index) {
        const auto c = text[index];
        if (index == 8 || index == 13 || index == 18 || index == 23) {
            if (c != '-') return false;
            continue;
        }
        const auto digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
            : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) return false;
        if (high < 0) {
            high = digit;
        } else {
            out[output++] = static_cast<std::uint8_t>(high << 4 | digit);
            high = -1;
        }
    }
    return std::any_of(out.begin(), out.end(), [](std::uint8_t value) { return value != 0; });
}

auto number(const json::Value& value, double& out) -> bool
{
    if (!value.isNumber()) return false;
    out = value.number();
    return std::isfinite(out) && std::abs(out) <= 1000000;
}

auto inputs(const json::Value& object, std::vector<procedural_adapter::Input>& out) -> bool
{
    const auto& list = object["inputs"];
    if (!list.isArray() || list.size() > 128) return false;
    for (const auto& item : list.items()) {
        if (!item.isObject() || !item["id"].isString()) return false;
        auto input = procedural_adapter::Input{};
        input.id = std::string(item["id"].string());
        auto width = 0.0, component = 0.0;
        if (!number(item["width"], width) || width < 1 || width > 4 || width != std::trunc(width) ||
            !number(item["sourceComponent"], component) || component < 0 || component != std::trunc(component) ||
            component + width > 4)
            return false;
        input.width = static_cast<std::uint32_t>(width);
        input.component = static_cast<std::uint32_t>(component);
        const auto& defaults = item["defaults"];
        if (!defaults.isArray() || defaults.size() != input.width) return false;
        for (auto lane = 0u; lane < input.width; ++lane)
            if (!number(defaults.at(lane), input.defaults[lane])) return false;
        const auto& source = item["sourceNodeId"];
        if (!source.isNull()) {
            if (!source.isString() || !parseId(source.string(), input.source)) return false;
            input.connected = true;
        }
        for (const auto& previous : out)
            if (previous.id == input.id) return false;
        out.push_back(std::move(input));
    }
    return true;
}

auto base64(std::string_view text, std::vector<std::uint8_t>& out) -> bool
{
    return ribbon_adapter::decodeBase64(std::string(text), out);
}

} // namespace

auto describeProcedural(const std::uint8_t* bytes, std::size_t byteCount,
    std::vector<ProceduralResourceDescription>& out, std::string& message) -> Result
{
    out.clear();
    auto document = json::Value{};
    if (!json::parse(std::string_view(reinterpret_cast<const char*>(bytes), byteCount), document) ||
        !document.isObject())
        return Result::Ok; // describeRender already judged the document
    const auto& resources = document["proceduralResources"];
    if (resources.isNull()) return Result::Ok;
    const auto fail = [&](std::string where, std::string what, Result result = Result::InvalidBinary) {
        message = std::move(where) + ": " + std::move(what);
        out.clear();
        return result;
    };
    if (document["proceduralVersion"].number(-1) != 1)
        return fail("proceduralVersion", "only version 1 is known", Result::UnsupportedBinary);
    if (!resources.isArray() || resources.size() > 64) return fail("proceduralResources", "at most 64 resources");
    auto retained = std::uint64_t{};
    auto byNode = std::map<Id, std::size_t>{};
    for (auto index = std::size_t{}; index < resources.size(); ++index) {
        const auto where = "proceduralResources[" + std::to_string(index) + "]";
        const auto& item = resources.at(index);
        auto resource = ProceduralResourceDescription{};
        const auto& encoded = item["definition"];
        if (!item.isObject() || !item["nodeId"].isString() || !parseId(item["nodeId"].string(), resource.nodeId) ||
            !item["kind"].isString() || !encoded.isString() || encoded.string().size() > 5500 ||
            byNode.count(resource.nodeId))
            return fail(where, "needs a unique nodeId, a kind and a definition");
        auto data = std::vector<std::uint8_t>{};
        if (!base64(encoded.string(), data) ||
            procedural_adapter::decode(data.data(), data.size(), resource.definition) != LIBERA_OK)
            return fail(where + ".definition", "not a valid procedural definition");
        if (!inputs(item, resource.definition.inputs)) return fail(where + ".inputs", "malformed inputs");
        const auto kind = item["kind"].string();
        const auto& native = resource.definition;
        if (kind != (native.kind == 0 ? "ProceduralModel" : native.kind == 1 ? "ProceduralTexture" : "ProceduralMaterial"))
            return fail(where + ".kind", "does not match the definition");
        const auto& textures = item["textures"];
        if (!textures.isArray() || textures.size() > 4) return fail(where + ".textures", "expected at most 4 slots");
        for (const auto& texture : textures.items()) {
            auto slot = 0.0;
            auto producer = Id{};
            if (native.kind != 2 || !texture.isObject() || !number(texture["slot"], slot) || slot < 0 || slot > 3 ||
                slot != std::trunc(slot) || !texture["producerNodeId"].isString() ||
                !parseId(texture["producerNodeId"].string(), producer) ||
                resource.textures[static_cast<std::size_t>(slot)])
                return fail(where + ".textures", "each slot 0..3 once, on a material, with a producer");
            resource.textures[static_cast<std::size_t>(slot)] = producer;
            resource.definition.textureMask |= 1u << static_cast<std::uint32_t>(slot);
        }
        if (native.kind == 0) {
            auto counts = LiberaProceduralModelCounts{};
            if (libera_procedural_model_predict(&native.model, native.modifiers.data(),
                    static_cast<std::uint32_t>(native.modifiers.size()), &counts) != LIBERA_OK)
                return fail(where + ".definition", "the model cannot be built");
            retained += counts.retainedBytes;
        } else {
            retained += static_cast<std::uint64_t>(native.resolution) * native.resolution * 8 + 16384;
        }
        if (retained > 64ull * 1024 * 1024)
            return fail(where, "procedural resources exceed 64 MiB", Result::InsufficientWork);
        resource.identity = procedural_adapter::staticIdentity(resource.definition);
        byNode.emplace(resource.nodeId, out.size());
        out.push_back(std::move(resource));
    }
    for (auto& resource : out)
        for (const auto& texture : resource.textures) {
            if (!texture) continue;
            const auto found = byNode.find(*texture);
            if (found == byNode.end() || out[found->second].definition.kind != 1)
                return fail("proceduralResources", "a material texture slot names no Procedural Texture");
            procedural_adapter::appendDependency(resource.identity, out[found->second].identity);
        }
    return Result::Ok;
}

} // namespace liberafx::interop_detail

using namespace liberafx::interop_detail;

namespace {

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

auto procedural(LiberaRenderDescriptionHandle description, uint32_t index) -> const ProceduralResourceDescription*
{
    return description && index < description->procedural.size() ? &description->procedural[index] : nullptr;
}

} // namespace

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
        auto view = liberafx::ribbon_adapter::Camera{};
        std::copy(camera->position, camera->position + 3, view.position);
        std::copy(camera->back, camera->back + 3, view.back);
        std::copy(camera->projection, camera->projection + 4, view.projection);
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
        adapter->geometry.setQuality(native.hostQuality());
        adapter->history.beginUpdate();
        return adapter->geometry.update(definition, adapter->history, valueReader(native, readFrom), time, view,
            readParticles);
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

LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_count(LiberaRenderDescriptionHandle description,
    uint32_t* outCount)
{
    if (!description || !outCount) return LIBERA_INVALID_ARGUMENT;
    *outCount = static_cast<uint32_t>(description->procedural.size());
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural(LiberaRenderDescriptionHandle description,
    uint32_t index, LiberaProceduralResource* out)
{
    const auto* resource = procedural(description, index);
    if (!resource || !out || out->structSize < sizeof(LiberaProceduralResource)) return LIBERA_INVALID_ARGUMENT;
    const auto& definition = resource->definition;
    auto full = LiberaProceduralResource{};
    full.structSize = sizeof(full);
    full.kind = definition.kind;
    std::memcpy(full.nodeId, resource->nodeId.data(), 16);
    full.resolution = definition.resolution;
    full.blend = definition.blend;
    full.doubleSided = definition.doubleSided ? 1u : 0u;
    full.emission = definition.emission;
    full.textureMask = definition.textureMask;
    full.inputCount = static_cast<uint32_t>(definition.inputs.size());
    for (auto slot = 0u; slot < 4; ++slot)
        if (resource->textures[slot]) std::memcpy(full.textureProducers[slot], resource->textures[slot]->data(), 16);
    full.constant = resource->identity.empty() ? 0u : 1u;
    *out = full;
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
        return finish(adapter->resource.update(valueReader(native, readFrom), time, dirty));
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

LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_pixel(LiberaProceduralAdapterHandle adapter,
    const LiberaProceduralPixelProgram** outProgram, const LiberaProceduralPixelOperation** outOperations,
    uint32_t* outOperationCount)
{
    if (!adapter) return LIBERA_INVALID_HANDLE;
    if (!outProgram || !outOperations || !outOperationCount) return LIBERA_INVALID_ARGUMENT;
    if (adapter->resource.definition().kind == LIBERA_PROCEDURAL_KIND_MODEL) return LIBERA_INVALID_ARGUMENT;
    *outProgram = &adapter->resource.definition().pixel;
    *outOperations = adapter->resource.operations().data();
    *outOperationCount = static_cast<uint32_t>(adapter->resource.operations().size());
    return LIBERA_OK;
}

} // extern "C"
