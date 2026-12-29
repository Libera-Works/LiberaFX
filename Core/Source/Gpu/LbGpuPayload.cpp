// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): one scope's LFGE block and the bindings
// of its LFDR block; generated draw bindings and Local Field ancestors.
#include "LbGpuPayloadDetail.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <algorithm>

namespace liberafx::gpu_payload {

namespace gpu_payload_detail {

static_assert(blocks::kLbGpuBlock.version == formatVersions::kLbGpuBlock);

using detail::BlockReader;
using detail::path;
using detail::Reader;

using Render = blocks::DrawScopeRecord;

template <typename Binding>
auto find(std::vector<Binding>& bindings, const Id& id) -> typename std::vector<Binding>::iterator
{
    return std::find_if(bindings.begin(), bindings.end(), [&](const Binding& binding) { return binding.id == id; });
}

// #341: TopologyDraw::valueRows of the scope's GPU ribbons with a Procedural Material, from the configuration's resources.
auto ribbonValueRows(const BlockReader& render, const Render& root, ScopePayload& scope) -> bool
{
    auto resources = draw::RenderDescription{};
    auto parsed = false;
    for (auto& program : scope.programs)
        for (auto& draw : program.topologyDraws)
        {
            if (!draw.proceduralMaterial) continue;
            if (!parsed && !draw::detail::procedural(render, root, resources)) return false;
            parsed = true;
            if (const auto* resource = draw::findProcedural(resources, *draw.proceduralMaterial))
            {
                const auto rows = procedural_adapter::particleRows(resource->definition);
                if (rows > 1 && draw.pointValues.empty())
                    return render.fail("topologyDraws", "a ribbon whose material reads particle attributes needs pointValues");
                draw.valueRows = std::max(draw.valueRows, rows);
            }
        }
    return true;
}

// #351: a renderer whose Procedural Model is a Vertex Animation has the place in it, and no other renderer has one.
auto animationPlaces(const BlockReader& render, const Render& root, const ScopePayload& scope) -> bool
{
    auto resources = draw::RenderDescription{};
    auto parsed = false;
    for (const auto& program : scope.programs)
        for (const auto& renderer : program.renderers)
        {
            const auto placed = renderer.materialParameters.animation() >= 0;
            if (!renderer.proceduralModel && !placed) continue;
            if (!parsed && !draw::detail::procedural(render, root, resources)) return false;
            parsed = true;
            const auto* model = renderer.proceduralModel ? draw::findProcedural(resources, *renderer.proceduralModel) : nullptr;
            if ((model && model->kind == draw::ProceduralKind::VertexAnimation) != placed)
                return render.fail("rendererBindings.animationOffset", "a Vertex Animation needs it, and nothing else has it");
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

// gpuDrawTransforms, gpuEmitterTransforms, gpuDiscontinuity: the rows of a node, one entry per node.
template <typename Record>
auto rowBindings(const BlockReader& in, blocks::Rows<Record> rows, const char* where, std::size_t maximum, std::vector<RowBinding>& out) -> bool
{
    const auto list = in.rows(rows);
    if (list.size() > maximum) return in.fail(where, "too many bindings");
    for (auto index = std::size_t{}; index < list.size(); ++index)
    {
        if (find(out, list[index].nodeId) != out.end()) return in.fail(path(where, index), "needs a unique nodeId");
        out.push_back({list[index].nodeId, {list[index].rows.begin(), list[index].rows.end()}});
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

auto renderBindings(const BlockReader& in, const Render& root, std::size_t containers, Bindings& out) -> bool
{
    if (!rowBindings(in, root.drawTransforms, "gpuDrawTransforms", containers, out.draws) ||
        !rowBindings(in, root.emitterTransforms, "gpuEmitterTransforms", containers, out.emitters) ||
        !rowBindings(in, root.discontinuity, "gpuDiscontinuity", kLbMaxScopeContainers, out.discontinuity))
        return false;
    const auto bursts = in.rows(root.burstTriggers);
    for (auto index = std::size_t{}; index < bursts.size(); ++index)
    {
        if (find(out.bursts, bursts[index].nodeId) != out.bursts.end()) return in.fail(path("gpuBurstTriggers", index), "needs a unique nodeId");
        auto burst = Bindings::Burst{};
        burst.id = bursts[index].nodeId;
        burst.trigger.countNode = bursts[index].countNodeId;
        burst.trigger.valueNode = bursts[index].valueNodeId;
        out.bursts.push_back(burst);
    }
    const auto rates = in.rows(root.spawnRates);
    for (auto index = std::size_t{}; index < rates.size(); ++index)
    {
        if (rates[index].sourceComponent > 3 || find(out.rates, rates[index].nodeId) != out.rates.end())
            return in.fail(path("gpuSpawnRates", index), "needs a unique nodeId and sourceComponent 0..3");
        out.rates.push_back({rates[index].nodeId, rates[index].sourceNodeId, rates[index].sourceComponent});
    }
    return true;
}

auto generatedDrawBindings(const BlockReader& in, const blocks::GpuScopeRecord& manifest, const BlockReader& render, const Render& root, ScopePayload& scope) -> bool
{
    auto& reader = in.reader;
    const auto entries = in.rows(manifest.generatedDrawBindings);
    if (entries.size() > kLbMaxGeneratedDrawBindings) return reader.fail("generatedDrawBindings", "at most 64 bindings");
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        const auto at = path("generatedDrawBindings", index);
        auto binding = GeneratedDrawBinding{};
        binding.nodeId = entry.nodeId;
        binding.producer = entry.producerNodeId;
        if (!detail::within(entry.slot, 0, 127)) return reader.fail(at, "needs slot 0..127");
        binding.slot = entry.slot;
        binding.association = 2;
        binding.index = -1;
        binding.mainTexture = entry.mainTexture != 0;
        binding.name = in.string(entry.name);
        binding.output = detail::generatedOutput(entry.outputId);
        if ((!binding.mainTexture && binding.name.empty()) || binding.name.size() > 256 ||
            (binding.mainTexture && binding.output != GeneratedOutput::Color))
            return reader.fail(at, "needs a name (unless mainTexture; a main texture reads ColorOutput)");
        if (std::none_of(scope.fluids2D.begin(), scope.fluids2D.end(), [&](const Fluid2D& fluid) { return fluid.nodeId == binding.producer; }))
            return reader.fail(at, "the producer is not a Fluid 2D of this scope");
        // A Ribbon renderer's main texture, or the Engine Material of a Model, Metaball or Decal renderer.
        const auto renderers = render.rows(root.renderers);
        const auto found = std::find_if(renderers.begin(), renderers.end(), [&](const blocks::DrawRendererRecord& draw) {
            return draw.nodeId == binding.nodeId && (binding.mainTexture ? draw.kind == blocks::DrawKind::Ribbon
                : draw.kind == blocks::DrawKind::Model || draw.kind == blocks::DrawKind::Metaball || draw.kind == blocks::DrawKind::Decal);
        });
        const auto duplicate = std::any_of(scope.generatedDrawBindings.begin(), scope.generatedDrawBindings.end(), [&](const auto& other) {
            return other.nodeId == binding.nodeId && (other.mainTexture || binding.mainTexture
                ? other.mainTexture == binding.mainTexture : other.slot == binding.slot && other.name == binding.name);
        });
        if (found == renderers.end() || duplicate) return reader.fail(at, "unknown or duplicate draw target");
        // #391: a draw that is off at the Feature Level is in no engine that could give it a texture.
        const auto* target = render.row(found->target);
        if (!target || !levels::leftOut(scope.levels, target->levels)) scope.generatedDrawBindings.push_back(std::move(binding));
    }
    return true;
}

// #488: a material that shows a fluid names one of this scope. Whether it is on at the Feature Level does not matter: where it is off,
// the material reads black.
auto materialFluids(const BlockReader& render, const Render& root, const ScopePayload& scope) -> bool
{
    const auto resources = render.rows(root.procedural);
    for (auto index = std::size_t{}; index < resources.size(); ++index)
        for (const auto& texture : render.rows(resources[index].textures))
            if (texture.output != blocks::DrawTextureOutput::None &&
                std::none_of(scope.fluids2D.begin(), scope.fluids2D.end(), [&](const Fluid2D& fluid) { return fluid.nodeId == texture.producerNodeId; }))
                return render.fail(path("proceduralResources", index), "'" + render.string(resources[index].name) +
                    "' shows a fluid that is not a Fluid 2D of this scope");
    return true;
}

// Local Field: fluids of ancestor scopes, and the scopes above this one (nearest first; null = the root, last only).
auto ancestors(const BlockReader& in, const blocks::GpuScopeRecord& manifest, ScopePayload& scope) -> bool
{
    auto& reader = in.reader;
    const auto entries = in.rows(manifest.ancestorProducers);
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        const auto at = path("ancestorProducers", index);
        auto producer = AncestorProducer{};
        producer.nodeId = entry.nodeId;
        producer.kind = entry.kind == blocks::GpuProducerKind::Fluid2D ? ProducerKind::Fluid2D : ProducerKind::Fluid3D;
        producer.container = detail::optionalId(entry.containerId);
        const auto local = std::any_of(scope.fluids2D.begin(), scope.fluids2D.end(), [&](const auto& f) { return f.nodeId == producer.nodeId; }) ||
            std::any_of(scope.fluids3D.begin(), scope.fluids3D.end(), [&](const auto& f) { return f.nodeId == producer.nodeId; });
        const auto twice = std::any_of(scope.ancestorProducers.begin(), scope.ancestorProducers.end(),
            [&](const auto& other) { return other.nodeId == producer.nodeId; });
        if (local || twice) return reader.fail(at, "an ancestor producer is not a fluid of this scope, nor listed twice", Result::UnsupportedBinary);
        scope.ancestorProducers.push_back(producer);
    }
    if (scope.ancestorProducers.empty()) return true;
    const auto scopes = in.rows(manifest.parentScopes);
    if (scopes.empty() || scopes.size() > kLbMaxParentScopes)
        return reader.fail("parentScopes", "ancestor producers need 1 to 128 parent scopes", Result::UnsupportedBinary);
    for (auto index = std::size_t{}; index < scopes.size(); ++index)
    {
        if (!detail::isId(scopes[index].id) && index + 1 != scopes.size())
            return reader.fail(path("parentScopes", index), "only the last parent scope is the root", Result::UnsupportedBinary);
        scope.parentScopes.push_back(scopes[index].id);
    }
    return true;
}

// The scope of the block, or null: the error is set.
auto open(Reader& reader, blocks::Block& block, const std::uint8_t* bytes, std::size_t count) -> const blocks::GpuScopeRecord*
{
    auto message = std::string{};
    const auto fault = block.open(blocks::kLbGpuBlock, bytes, count, message);
    if (fault == blocks::BlockFault::None) return block.table<blocks::GpuScopeRecord>().data();
    reader.fail("GPU programs", message, fault == blocks::BlockFault::Unsupported ? Result::UnsupportedBinary : Result::InvalidBinary);
    return nullptr;
}

auto read(Reader& reader, const ScopeSource& source, ScopePayload& scope) -> bool
{
    auto block = blocks::Block{};
    const auto in = BlockReader{reader, block};
    const auto nothing = blocks::GpuScopeRecord{};
    const auto* manifest = &nothing;
    if (source.gpuBytes != 0 && !(manifest = open(reader, block, source.gpu, source.gpuBytes))) return false;
    // Containers: each is claimed by exactly one program or fluid.
    for (const auto& container : in.rows(manifest->containers))
    {
        if (std::find(scope.containers.begin(), scope.containers.end(), container.id) != scope.containers.end())
            return reader.fail("GPU containers", "duplicate container id");
        scope.containers.push_back(container.id);
    }
    const auto programs = in.rows(manifest->programs);
    const auto fluids2D = in.rows(manifest->fluids2D);
    const auto fluids3D = in.rows(manifest->fluids3D);
    if (programs.size() + fluids2D.size() + fluids3D.size() != scope.containers.size())
        return reader.fail("GPU programs", "the programs do not match the containers");

    auto kept = blocks::Block{};
    const blocks::Block* drawBlock = &kept;
    const auto noDraws = Render{};
    const auto* root = &noDraws;
    if (source.render || source.renderConfigurationBytes != 0)
    {
        root = draw::detail::openDraws(reader, source.renderConfiguration, source.renderConfigurationBytes, source.render, kept, drawBlock);
        if (!root) return false;
    }
    const auto render = BlockReader{reader, *drawBlock};
    auto bindings = Bindings{};
    if (root != &noDraws)
    {
        scope.renderView = render.string(root->renderView);
        if (!detail::token(scope.renderView)) return reader.fail("renderView", "expected a view name");
        if (!draw::detail::scopeOrder(render, *root, scope.sortGroups, scope.levels) || !renderBindings(render, *root, scope.containers.size(), bindings))
            return false;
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
        const auto& entry = programs[index];
        const auto at = path("programs", index);
        auto program = Program{};
        if (!detail::isId(entry.nodeId)) return reader.fail(at, "invalid program identity");
        if (!claim(entry.nodeId)) return reader.fail(at, "the program matches no unique container");
        if (!detail::program(in, entry, at, program)) return false;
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
    if (!ribbonValueRows(render, *root, scope) || !animationPlaces(render, *root, scope)) return false;
    if (!bindings.rates.empty()) return reader.fail("gpuSpawnRates", "a spawn rate binding names no GPU particle program");
    if (!bindings.discontinuity.empty()) return reader.fail("gpuDiscontinuity", "a binding names no GPU particle program");
    if (!bindings.bursts.empty()) return reader.fail("gpuBurstTriggers", "a burst trigger names no GPU particle program");

    for (auto index = 0u; index < fluids2D.size(); ++index)
    {
        auto fluid = Fluid2D{};
        const auto at = path("fluidPrograms", index);
        if (!detail::fluid2D(in, fluids2D[index], at, fluid)) return false;
        if (!claim(fluid.nodeId)) return reader.fail(at, "the Fluid 2D matches no unique container");
        if (const auto draw = find(bindings.draws, fluid.nodeId); draw != bindings.draws.end()) fluid.drawMatrix = matrix(draw->rows);
        scope.fluids2D.push_back(std::move(fluid));
    }
    for (auto index = 0u; index < fluids3D.size(); ++index)
    {
        auto fluid = Fluid3D{};
        const auto at = path("fluid3DPrograms", index);
        if (!detail::fluid3D(in, fluids3D[index], at, fluid)) return false;
        if (!claim(fluid.nodeId)) return reader.fail(at, "the Fluid 3D matches no unique container");
        if (const auto draw = find(bindings.draws, fluid.nodeId); draw != bindings.draws.end()) fluid.drawMatrix = matrix(draw->rows);
        scope.fluids3D.push_back(std::move(fluid));
    }
    if (!claimed.empty()) return reader.fail("GPU containers", "a container is claimed by no program", Result::UnsupportedBinary);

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
    if (!ancestors(in, *manifest, scope) || !generatedDrawBindings(in, *manifest, render, *root, scope) || !materialFluids(render, *root, scope)) return false;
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

auto readGpuPayload(const ScopeSource& source, ScopePayload& out, draw::DescribeError* error) -> Result
{
    auto reader = Reader{};
    reader.featureLevel = source.featureLevel;
    auto scope = ScopePayload{};
    auto ok = false;
    try
    {
        ok = read(reader, source, scope);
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

auto readGpuProgram(const std::uint8_t* gpu, std::size_t byteCount, Program& out, draw::DescribeError* error) -> Result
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
        auto block = blocks::Block{};
        if (const auto* scope = open(reader, block, gpu, byteCount))
        {
            const auto programs = block.rows(scope->programs);
            ok = programs.size() == 1 && scope->containers.count + scope->fluids2D.count + scope->fluids3D.count == 0
                ? detail::program({reader, block}, programs[0], "program", program)
                : reader.fail("GPU program", "expected one program and nothing else");
        }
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
