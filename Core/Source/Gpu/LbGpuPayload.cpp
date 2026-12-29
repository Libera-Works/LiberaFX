// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): one scope's container snapshots, program manifest and render
// configuration bindings; generated draw bindings and Local Field ancestors.
#include "LbGpuPayloadDetail.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <algorithm>

namespace liberafx::gpu_payload {

namespace gpu_payload_detail {

using detail::nodeId;
using detail::path;
using detail::Reader;

auto parse(Reader& reader, const std::uint8_t* bytes, std::size_t count, const char* what, json::Value& out) -> bool
{
    auto error = json::ParseError{};
    if (json::parse(std::string_view(reinterpret_cast<const char*>(bytes), count), out, &error)) return true;
    return reader.fail(what, std::string("not JSON: ") + (error.message ? error.message : "no bytes") + " at byte " +
        std::to_string(error.offset));
}

template <typename Binding>
auto find(std::vector<Binding>& bindings, const Id& id) -> typename std::vector<Binding>::iterator
{
    return std::find_if(bindings.begin(), bindings.end(), [&](const Binding& binding) { return binding.id == id; });
}

// #341: TopologyDraw::valueRows of the scope's GPU ribbons with a Procedural Material, from the configuration's resources.
auto ribbonValueRows(Reader& reader, const json::Value& render, ScopePayload& scope) -> bool
{
    auto resources = draw::RenderDescription{};
    auto parsed = false;
    for (auto& program : scope.programs)
        for (auto& draw : program.topologyDraws)
        {
            if (!draw.proceduralMaterial) continue;
            if (!parsed && !draw::detail::procedural(reader, render, resources)) return false;
            parsed = true;
            if (const auto* resource = draw::findProcedural(resources, *draw.proceduralMaterial))
            {
                const auto rows = procedural_adapter::particleRows(resource->definition);
                if (rows > 1 && draw.pointValues.empty())
                    return reader.fail("topologyDraws", "a ribbon whose material reads particle attributes needs pointValues");
                draw.valueRows = std::max(draw.valueRows, rows);
            }
        }
    return true;
}

// #351: a renderer whose Procedural Model is a Vertex Animation has the place in it, and no other renderer has one.
auto animationPlaces(Reader& reader, const json::Value& render, const ScopePayload& scope) -> bool
{
    auto resources = draw::RenderDescription{};
    auto parsed = false;
    for (const auto& program : scope.programs)
        for (const auto& renderer : program.renderers)
        {
            const auto placed = renderer.materialParameters.animation() >= 0;
            if (!renderer.proceduralModel && !placed) continue;
            if (!parsed && !draw::detail::procedural(reader, render, resources)) return false;
            parsed = true;
            const auto* model = renderer.proceduralModel ? draw::findProcedural(resources, *renderer.proceduralModel) : nullptr;
            if ((model && model->kind == draw::ProceduralKind::VertexAnimation) != placed)
                return reader.fail("rendererBindings.animationOffset", "a Vertex Animation needs it, and nothing else has it");
        }
    return true;
}

// #391: what is off at the Feature Level. A ribbon goes; the renderer stays, because every program has one, but names nothing that
// an engine would have to make: its entry is off at every tier, so it is never drawn while the particles live on.
void leaveOut(const levels::DrawLevels& levels, Program& program)
{
    const auto off = [&](const draw::Target& target) { return levels::leftOut(levels, target.levels); };
    for (auto& renderer : program.renderers)
    {
        if (!off(renderer.target)) continue;
        auto hidden = Renderer{};
        hidden.leftOut = true;
        hidden.flowId = std::move(renderer.flowId);
        hidden.material = "builtin:default-sprite-alpha";
        hidden.sizeScale = renderer.sizeScale;
        hidden.renderGraph = std::move(renderer.renderGraph);
        hidden.target.levels = renderer.target.levels;
        hidden.bounds = renderer.bounds;
        hidden.json = std::move(renderer.json);
        renderer = std::move(hidden);
    }
    auto& draws = program.topologyDraws;
    for (auto index = draws.size(); index-- > 0;)
    {
        if (draws[index].publishOnly || !off(draws[index].target)) continue; // a Point Set is made from the first kind
        draws.erase(draws.begin() + static_cast<std::ptrdiff_t>(index));
        for (auto& row : program.pointSetPublishes)
            if (row.topology != kLbNoTopologyDraw && row.topology > index) --row.topology;
    }
}

struct RowBinding final {
    Id id{};
    std::vector<Id> rows;
};

// gpuDrawTransforms, gpuEmitterTransforms, gpuDiscontinuity: { nodeId, rowNodeIds[count] }, one per node.
auto rowBindings(Reader& reader, const json::Value& value, const char* where, std::size_t count, std::size_t maximum,
    std::vector<RowBinding>& out) -> bool
{
    if (value.isNull()) return true;
    if (!value.isArray() || value.size() > maximum) return reader.fail(where, "too many bindings");
    for (auto index = 0u; index < value.size(); ++index)
    {
        const auto& entry = value.at(index);
        auto binding = RowBinding{};
        if (!entry.isObject() || !nodeId(entry["nodeId"], binding.id) || !detail::rows(entry["rowNodeIds"], count, binding.rows) ||
            find(out, binding.id) != out.end())
            return reader.fail(path(where, index), "needs a unique nodeId and " + std::to_string(count) + " row node ids");
        out.push_back(std::move(binding));
    }
    return true;
}

auto matrix(const std::vector<Id>& rows) -> MatrixRows
{
    return {rows[0], rows[1], rows[2], rows[3]};
}

struct Bindings final {
    std::vector<RowBinding> draws, emitters, discontinuity;
    struct Burst { Id id{}; BurstTrigger trigger; };
    std::vector<Burst> bursts;
    struct Rate { Id id{}, source{}; std::uint32_t component = 0; };
    std::vector<Rate> rates;
};

auto renderBindings(Reader& reader, const json::Value& root, std::size_t containers, Bindings& out) -> bool
{
    if (!rowBindings(reader, root["gpuDrawTransforms"], "gpuDrawTransforms", 4, containers, out.draws) ||
        !rowBindings(reader, root["gpuEmitterTransforms"], "gpuEmitterTransforms", 4, containers, out.emitters) ||
        !rowBindings(reader, root["gpuDiscontinuity"], "gpuDiscontinuity", 6, kLbMaxScopeContainers, out.discontinuity))
        return false;
    // The Emitter Matrix replaced the Emitter Position binding: a package that still carries one would play wrong.
    const auto& positions = root["gpuEmitterPositions"];
    if (!positions.isNull() && (!positions.isArray() || positions.size() != 0))
        return reader.fail("gpuEmitterPositions", "GPU Emitter Position is not supported: connect an Emitter Matrix",
            Result::UnsupportedBinary);
    const auto& bursts = root["gpuBurstTriggers"];
    if (!bursts.isNull() && (!bursts.isArray() || bursts.size() > kLbMaxScopeContainers))
        return reader.fail("gpuBurstTriggers", "at most 16 bindings");
    for (auto index = 0u; index < bursts.size(); ++index)
    {
        const auto& entry = bursts.at(index);
        auto burst = Bindings::Burst{};
        if (!entry.isObject() || !nodeId(entry["nodeId"], burst.id) || !nodeId(entry["countNodeId"], burst.trigger.countNode) ||
            !nodeId(entry["valueNodeId"], burst.trigger.valueNode) || find(out.bursts, burst.id) != out.bursts.end())
            return reader.fail(path("gpuBurstTriggers", index), "needs a unique nodeId, countNodeId and valueNodeId");
        out.bursts.push_back(burst);
    }
    const auto& rates = root["gpuSpawnRates"];
    if (!rates.isNull() && (!rates.isArray() || rates.size() > kLbMaxScopeContainers))
        return reader.fail("gpuSpawnRates", "at most 16 bindings");
    for (auto index = 0u; index < rates.size(); ++index)
    {
        const auto& entry = rates.at(index);
        auto rate = Bindings::Rate{};
        auto component = std::int64_t{};
        if (!entry.isObject() || !nodeId(entry["nodeId"], rate.id) || !nodeId(entry["sourceNodeId"], rate.source) ||
            !reader.whole(entry["sourceComponent"], 0, 3, component) || find(out.rates, rate.id) != out.rates.end())
            return reader.fail(path("gpuSpawnRates", index), "needs a unique nodeId, sourceNodeId and sourceComponent 0..3");
        rate.component = static_cast<std::uint32_t>(component);
        out.rates.push_back(rate);
    }
    return true;
}

auto generatedOutput(std::string_view name) noexcept -> GeneratedOutput
{
    return name == "DyeOutput" ? GeneratedOutput::Dye : name == "ColorOutput" ? GeneratedOutput::Color
        : name == "FieldOutput" ? GeneratedOutput::Field : GeneratedOutput::None;
}

// A render configuration node (nodes or cpuParticles) of a kind.
auto hasNode(const json::Value& list, const Id& id, std::string_view kind) -> bool
{
    for (const auto& item : list.items())
    {
        auto node = Id{};
        if (item.isObject() && nodeId(item["nodeId"], node) && node == id && item["kind"].string() == kind) return true;
    }
    return false;
}

// #391: a draw of the configuration that is off at the Feature Level, so no engine has it to give a texture to.
auto drawLeftOut(const json::Value& render, const levels::DrawLevels& levels, const Id& id) -> bool
{
    for (const auto* list : {"nodes", "cpuParticles"})
    {
        for (const auto& draw : render[list].items())
        {
            auto found = Id{};
            if (!nodeId(draw["nodeId"], found) || found != id) continue;
            const auto& entry = draw["target"]["levels"];
            return !entry.isNull() && levels::leftOut(levels, static_cast<std::int32_t>(entry.integer(levels::kLbNoLevels)));
        }
    }
    return false;
}

auto generatedDrawBindings(Reader& reader, const json::Value& manifest, const json::Value& render, ScopePayload& scope) -> bool
{
    const auto& entries = manifest["generatedDrawBindings"];
    if (entries.isNull()) return true;
    if (!entries.isArray() || entries.size() > kLbMaxGeneratedDrawBindings)
        return reader.fail("generatedDrawBindings", "at most 64 bindings");
    if (entries.size() != 0 && !render.isObject())
        return reader.fail("generatedDrawBindings", "generated draw bindings need the render configuration");
    for (auto index = 0u; index < entries.size(); ++index)
    {
        const auto& entry = entries.at(index);
        const auto at = path("generatedDrawBindings", index);
        auto binding = GeneratedDrawBinding{};
        auto slot = std::int64_t{}, association = std::int64_t{}, element = std::int64_t{};
        if (!entry.isObject() || !nodeId(entry["nodeId"], binding.nodeId) || !nodeId(entry["producerNodeId"], binding.producer))
            return reader.fail(at, "needs nodeId and producerNodeId");
        if (!reader.whole(entry["slot"], 0, 127, slot) || !reader.whole(entry["association"], 2, 2, association) ||
            !reader.whole(entry["index"], -1, -1, element) || !entry["mainTexture"].isBool())
            return reader.fail(at, "needs slot 0..127, association 2, index -1 and mainTexture");
        binding.slot = static_cast<std::int32_t>(slot);
        binding.association = 2;
        binding.index = -1;
        binding.mainTexture = entry["mainTexture"].boolean();
        binding.name = std::string(entry["name"].string());
        binding.output = generatedOutput(entry["outputId"].string());
        if ((!binding.mainTexture && binding.name.empty()) || binding.name.size() > 256 || binding.output == GeneratedOutput::None ||
            (binding.mainTexture && binding.output != GeneratedOutput::Color))
            return reader.fail(at, "needs a name (unless mainTexture) and outputId ColorOutput, DyeOutput or FieldOutput "
                "(a main texture reads ColorOutput)");
        if (std::none_of(scope.fluids2D.begin(), scope.fluids2D.end(), [&](const Fluid2D& fluid) { return fluid.nodeId == binding.producer; }))
            return reader.fail(at, "the producer is not a Fluid 2D of this scope");
        // A Ribbon renderer's main texture, a Direct Model's Engine Material, or a CPU Model, Metaball or Decal renderer's.
        const auto found = binding.mainTexture ? hasNode(render["cpuParticles"], binding.nodeId, "ribbon")
            : hasNode(render["nodes"], binding.nodeId, "model") || hasNode(render["cpuParticles"], binding.nodeId, "model") ||
                hasNode(render["cpuParticles"], binding.nodeId, "metaball") ||
                hasNode(render["cpuParticles"], binding.nodeId, "decal");
        const auto duplicate = std::any_of(scope.generatedDrawBindings.begin(), scope.generatedDrawBindings.end(), [&](const auto& other) {
            return other.nodeId == binding.nodeId && (other.mainTexture || binding.mainTexture
                ? other.mainTexture == binding.mainTexture : other.slot == binding.slot && other.name == binding.name);
        });
        if (!found || duplicate) return reader.fail(at, "unknown or duplicate draw target");
        if (!drawLeftOut(render, scope.levels, binding.nodeId)) scope.generatedDrawBindings.push_back(std::move(binding));
    }
    return true;
}

// #488: a material that shows a fluid names one of this scope. Whether it is on at the Feature Level does not matter: where it is off,
// the material reads black.
auto materialFluids(Reader& reader, const json::Value& render, const ScopePayload& scope) -> bool
{
    const auto& resources = render["proceduralResources"];
    for (auto index = 0u; index < resources.size(); ++index)
        for (const auto& texture : resources.at(index)["textures"].items())
        {
            auto producer = Id{};
            if (texture["outputId"].isNull()) continue;
            if (!nodeId(texture["producerNodeId"], producer) ||
                std::none_of(scope.fluids2D.begin(), scope.fluids2D.end(), [&](const Fluid2D& fluid) { return fluid.nodeId == producer; }))
                return reader.fail(path("proceduralResources", index), "'" + std::string(resources.at(index)["name"].string()) +
                    "' shows a fluid that is not a Fluid 2D of this scope");
        }
    return true;
}

// Local Field: fluids of ancestor scopes, and the scopes above this one (nearest first; null = the root, last only).
auto ancestors(Reader& reader, const json::Value& manifest, ScopePayload& scope) -> bool
{
    const auto& entries = manifest["ancestorProducers"];
    if (entries.isNull()) return true;
    if (!entries.isArray()) return reader.fail("ancestorProducers", "expected an array", Result::UnsupportedBinary);
    for (auto index = 0u; index < entries.size(); ++index)
    {
        const auto& entry = entries.at(index);
        const auto at = path("ancestorProducers", index);
        auto producer = AncestorProducer{};
        const auto kind = entry["kind"].string();
        if (!entry.isObject() || (kind != "Fluid2D" && kind != "Fluid3D") || !nodeId(entry["nodeId"], producer.nodeId))
            return reader.fail(at, "needs nodeId and kind Fluid2D or Fluid3D", Result::UnsupportedBinary);
        producer.kind = kind == "Fluid2D" ? ProducerKind::Fluid2D : ProducerKind::Fluid3D;
        if (entry.has("containerId"))
        {
            auto container = Id{};
            if (!nodeId(entry["containerId"], container)) return reader.fail(at + ".containerId", "expected a node id", Result::UnsupportedBinary);
            producer.container = container;
        }
        const auto local = std::any_of(scope.fluids2D.begin(), scope.fluids2D.end(), [&](const auto& f) { return f.nodeId == producer.nodeId; }) ||
            std::any_of(scope.fluids3D.begin(), scope.fluids3D.end(), [&](const auto& f) { return f.nodeId == producer.nodeId; });
        const auto twice = std::any_of(scope.ancestorProducers.begin(), scope.ancestorProducers.end(),
            [&](const auto& other) { return other.nodeId == producer.nodeId; });
        if (local || twice) return reader.fail(at, "an ancestor producer is not a fluid of this scope, nor listed twice", Result::UnsupportedBinary);
        scope.ancestorProducers.push_back(producer);
    }
    if (scope.ancestorProducers.empty()) return true;
    const auto& scopes = manifest["parentScopes"];
    if (!scopes.isArray() || scopes.size() < 1 || scopes.size() > kLbMaxParentScopes)
        return reader.fail("parentScopes", "ancestor producers need 1 to 128 parent scopes", Result::UnsupportedBinary);
    for (auto index = 0u; index < scopes.size(); ++index)
    {
        auto id = Id{};
        if (scopes.at(index).isNull())
        {
            if (index + 1 != scopes.size()) return reader.fail(path("parentScopes", index), "only the last parent scope is the root", Result::UnsupportedBinary);
        }
        else if (!nodeId(scopes.at(index), id))
        {
            return reader.fail(path("parentScopes", index), "expected a node id or null", Result::UnsupportedBinary);
        }
        scope.parentScopes.push_back(id);
    }
    return true;
}

auto read(Reader& reader, const ScopeJson& json, ScopePayload& scope) -> bool
{
    // Containers: the scope's GPU container snapshots, each claimed by exactly one program or fluid.
    auto containers = json::Value{};
    if (json.containerBytes != 0)
    {
        if (!parse(reader, json.containers, json.containerBytes, "GPU containers", containers)) return false;
        if (!containers.isArray() || containers.size() > kLbMaxScopeContainers)
            return reader.fail("GPU containers", "expected at most 16 container snapshots");
        for (auto index = 0u; index < containers.size(); ++index)
        {
            auto id = Id{};
            if (!containers.at(index).isObject() || !nodeId(containers.at(index)["id"], id) ||
                std::find(scope.containers.begin(), scope.containers.end(), id) != scope.containers.end())
                return reader.fail(path("GPU containers", index), "invalid or duplicate container id");
            scope.containers.push_back(id);
        }
    }
    auto manifest = json::Value{};
    if (json.programBytes != 0)
    {
        if (!parse(reader, json.programs, json.programBytes, "GPU programs", manifest)) return false;
        if (!manifest.isObject() || !manifest["version"].isNumber() ||
            manifest["version"].number() != formatVersions::kLbGpuExecutablePayload || !manifest["programs"].isArray())
            return reader.fail("GPU programs", "unsupported GPU program manifest version", Result::UnsupportedBinary);
        for (const auto* key : {"fluidPrograms", "fluid3DPrograms"})
            if (!manifest[key].isNull() && !manifest[key].isArray()) return reader.fail(key, "expected an array");
    }
    const auto& programs = manifest["programs"];
    const auto& fluids2D = manifest["fluidPrograms"];
    const auto& fluids3D = manifest["fluid3DPrograms"];
    if (programs.size() + fluids2D.size() + fluids3D.size() != scope.containers.size())
        return reader.fail("GPU programs", "the programs do not match the container snapshots");

    auto own = json::Value{};
    const auto& render = json.render ? *json.render : own;
    auto bindings = Bindings{};
    if (json.render || json.renderConfigurationBytes != 0)
    {
        if (!json.render && !parse(reader, json.renderConfiguration, json.renderConfigurationBytes, "render configuration", own)) return false;
        if (!render.isObject()) return reader.fail("render configuration", "expected an object");
        if (render.has("renderView"))
        {
            scope.renderView = std::string(render["renderView"].string());
            if (!detail::token(scope.renderView)) return reader.fail("renderView", "expected a view name");
        }
        const auto& groups = render["sortGroups"];
        if (!groups.isNull() && (!groups.isArray() || groups.size() > 16)) return reader.fail("sortGroups", "at most 16 Sort Groups");
        for (const auto& group : groups.items())
        {
            auto order = std::int64_t{};
            if (!reader.whole(group["globalOrder"], draw::kLbMinGlobalOrder, draw::kLbMaxGlobalOrder, order))
                return reader.fail("sortGroups", "globalOrder must be -128..127");
            scope.sortGroups.push_back(static_cast<std::int32_t>(order));
        }
        reader.sortGroups = scope.sortGroups;
        if (auto message = std::string{}; levels::parse(render["drawLevels"], scope.levels, message, json.featureLevel) != Result::Ok)
            return reader.fail("drawLevels", message);
        reader.levelEntries = scope.levels.entries.size();
        if (!renderBindings(reader, render, scope.containers.size(), bindings)) return false;
    }
    // Every row binding names a container of this scope.
    auto claimed = scope.containers;
    const auto known = [&](const Id& id) { return std::find(scope.containers.begin(), scope.containers.end(), id) != scope.containers.end(); };
    for (const auto* list : {&bindings.draws, &bindings.emitters})
        for (const auto& binding : *list)
            if (!known(binding.id)) return reader.fail("gpuDrawTransforms", "a Matrix binding names no GPU container of this scope");
    const auto claim = [&](const Id& id) {
        const auto match = std::find(claimed.begin(), claimed.end(), id);
        if (match == claimed.end()) return false;
        claimed.erase(match);
        return true;
    };

    auto particles = std::uint64_t{};
    for (auto index = 0u; index < programs.size(); ++index)
    {
        const auto& entry = programs.at(index);
        const auto at = path("programs", index);
        auto program = Program{};
        auto deliveryId = Id{};
        const auto& delivery = entry["delivery"];
        if (!entry.isObject() || !nodeId(entry["nodeId"], program.nodeId) || !delivery.isObject() ||
            !nodeId(delivery["nodeId"], deliveryId) || deliveryId != program.nodeId)
            return reader.fail(at, "invalid program identity");
        if (!claim(program.nodeId)) return reader.fail(at, "the program matches no unique container snapshot");
        if (!detail::program(reader, delivery, at + ".delivery", program)) return false;
        particles += program.capacity;
        if (particles > gpu::kLbGpuMaxParticlesPerPlayer)
            return reader.fail(at, "the scope's GPU capacity exceeds 1000000 particles", Result::UnsupportedBinary);
        const auto rate = find(bindings.rates, program.nodeId);
        if (program.dynamicSpawnRate != (rate != bindings.rates.end()))
            return reader.fail(at, "dynamicSpawnRate and the scope's gpuSpawnRates binding disagree");
        if (rate != bindings.rates.end())
        {
            program.spawnRateSource = rate->source;
            program.spawnRateComponent = rate->component;
            bindings.rates.erase(rate);
        }
        if (const auto draw = find(bindings.draws, program.nodeId); draw != bindings.draws.end()) program.drawMatrix = matrix(draw->rows);
        if (const auto emitter = find(bindings.emitters, program.nodeId); emitter != bindings.emitters.end())
            program.emitterMatrix = matrix(emitter->rows);
        if (const auto rows = find(bindings.discontinuity, program.nodeId); rows != bindings.discontinuity.end())
        {
            program.discontinuity.emplace();
            std::copy_n(rows->rows.begin(), 6, program.discontinuity->begin());
            bindings.discontinuity.erase(rows);
        }
        if (const auto burst = find(bindings.bursts, program.nodeId); burst != bindings.bursts.end())
        {
            program.burstTrigger = burst->trigger;
            bindings.bursts.erase(burst);
        }
        scope.programs.push_back(std::move(program));
    }
    for (auto& program : scope.programs) leaveOut(scope.levels, program);
    if (!ribbonValueRows(reader, render, scope) || !animationPlaces(reader, render, scope)) return false;
    if (!bindings.rates.empty()) return reader.fail("gpuSpawnRates", "a spawn rate binding names no GPU particle program");
    if (!bindings.discontinuity.empty()) return reader.fail("gpuDiscontinuity", "a binding names no GPU particle program");
    if (!bindings.bursts.empty()) return reader.fail("gpuBurstTriggers", "a burst trigger names no GPU particle program");

    for (auto index = 0u; index < fluids2D.size(); ++index)
    {
        auto fluid = Fluid2D{};
        const auto at = path("fluidPrograms", index);
        if (!detail::fluid2D(reader, fluids2D.at(index), at, fluid)) return false;
        if (!claim(fluid.nodeId)) return reader.fail(at, "the Fluid 2D matches no unique container snapshot");
        if (const auto draw = find(bindings.draws, fluid.nodeId); draw != bindings.draws.end()) fluid.drawMatrix = matrix(draw->rows);
        scope.fluids2D.push_back(std::move(fluid));
    }
    for (auto index = 0u; index < fluids3D.size(); ++index)
    {
        auto fluid = Fluid3D{};
        const auto at = path("fluid3DPrograms", index);
        if (!detail::fluid3D(reader, fluids3D.at(index), at, fluid)) return false;
        if (!claim(fluid.nodeId)) return reader.fail(at, "the Fluid 3D matches no unique container snapshot");
        if (const auto draw = find(bindings.draws, fluid.nodeId); draw != bindings.draws.end()) fluid.drawMatrix = matrix(draw->rows);
        scope.fluids3D.push_back(std::move(fluid));
    }
    if (!claimed.empty()) return reader.fail("GPU containers", "a container snapshot is claimed by no program", Result::UnsupportedBinary);

    // #212: an event spawn reads an Event Points set that a GPU program or a water (#399) of this scope publishes.
    const auto sprays = [&](std::uint32_t set) {
        return std::any_of(scope.fluids3D.begin(), scope.fluids3D.end(), [&](const Fluid3D& fluid) {
            return std::any_of(fluid.surfaceEvents.begin(), fluid.surfaceEvents.end(), [&](const SurfaceEvents& row) { return row.publish.set == set; });
        });
    };
    for (const auto& program : scope.programs)
        if (program.eventSpawn && !sprays(program.eventSpawn->set) && std::none_of(scope.programs.begin(), scope.programs.end(), [&](const Program& source) {
                return std::any_of(source.pointSetPublishes.begin(), source.pointSetPublishes.end(), [&](const PointSetPublish& row) {
                    return row.set == program.eventSpawn->set && gpu_point_set::eventKinds(row.events) != 0;
                });
            }))
            return reader.fail("programs", "an event spawn reads a set that no GPU program of the scope publishes as Event Points, and no water");
    if (!ancestors(reader, manifest, scope) || !generatedDrawBindings(reader, manifest, render, scope) || !materialFluids(reader, render, scope)) return false;
    // Every generated texture slot reads a Fluid 2D of this scope or of an ancestor scope.
    for (const auto& program : scope.programs)
    {
        for (const auto& resource : program.resources)
        {
            if (!resource.producer) continue;
            const auto& producer = *resource.producer;
            const auto local = std::any_of(scope.fluids2D.begin(), scope.fluids2D.end(), [&](const auto& f) { return f.nodeId == producer; });
            const auto inherited = std::any_of(scope.ancestorProducers.begin(), scope.ancestorProducers.end(), [&](const auto& a) {
                return a.nodeId == producer && a.kind == ProducerKind::Fluid2D;
            });
            if (!local && !inherited)
                return reader.fail("programs", "a generated slot reads a fluid that is neither in this scope nor an ancestor scope",
                    Result::UnsupportedBinary);
        }
    }
    return true;
}

} // namespace gpu_payload_detail
using namespace gpu_payload_detail;

auto readGpuPayload(const ScopeJson& json, ScopePayload& out, draw::DescribeError* error) -> Result
{
    auto reader = Reader{};
    reader.featureLevel = json.featureLevel;
    auto scope = ScopePayload{};
    auto ok = false;
    try
    {
        ok = read(reader, json, scope);
    }
    catch (...)
    {
        reader.error = {Result::InvalidArgument, "GPU payload: out of memory"};
    }
    if (error) *error = reader.error;
    if (!ok) return reader.error.result == Result::Ok ? Result::InvalidBinary : reader.error.result;
    out = std::move(scope);
    return Result::Ok;
}

auto readGpuProgram(const std::uint8_t* delivery, std::size_t byteCount, Program& out, draw::DescribeError* error) -> Result
{
    auto reader = Reader{};
    // Without a scope there are no Sort Groups: a target keeps its group and draws at Global Order 0.
    reader.sortGroups.assign(16, 0);
    // Nor its drawLevels: a target may name any entry (the scope's payload checks them).
    reader.levelEntries = levels::kLbMaxLevelEntries;
    auto program = Program{};
    auto ok = false;
    try
    {
        auto value = json::Value{};
        ok = delivery ? parse(reader, delivery, byteCount, "GPU program", value) : reader.fail("GPU program", "no bytes");
        if (ok && !value.isObject()) ok = reader.fail("GPU program", "expected an object");
        if (ok && value.has("nodeId") && !nodeId(value["nodeId"], program.nodeId))
            ok = reader.fail("nodeId", "expected a node id");
        ok = ok && detail::program(reader, value, "delivery", program);
    }
    catch (...)
    {
        reader.error = {Result::InvalidArgument, "GPU payload: out of memory"};
        ok = false;
    }
    if (error) *error = reader.error;
    if (!ok) return reader.error.result == Result::Ok ? Result::InvalidBinary : reader.error.result;
    out = std::move(program);
    return Result::Ok;
}

} // namespace liberafx::gpu_payload
