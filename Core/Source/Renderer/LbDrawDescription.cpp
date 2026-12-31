// #139 draw descriptions (liberafx/engine/Renderer/LbDrawDescription.h): the render configuration read once, with the rules every
// engine shares. Ribbon renderers (cpuParticles[] kind "ribbon") are read in LbDrawDescriptionRibbon.cpp.
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Particles/LbParticleSort.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/engine/Renderer/LbRenderTargetSlots.h"
#include "LbDrawBlockReader.h"
#include "../Gpu/LbGpuNamedRows.h"
#include "../Gpu/LbGpuPayloadDetail.h"
#include "liberafx/engine/Package/LbFormatVersions.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace liberafx::draw::detail {

auto Reader::fail(std::string where, std::string what, Result result) -> bool
{
    if (error.result == Result::Ok) error = {result, where + ": " + what};
    return false;
}

auto openDraws(Reader& reader, const std::uint8_t* bytes, std::size_t count, const blocks::Block* opened, blocks::Block& kept,
    const blocks::Block*& block) -> const blocks::DrawScopeRecord*
{
    static_assert(blocks::kLbDrawBlock.version == formatVersions::kLbDrawBlock);
    block = opened ? opened : &kept;
    if (!opened)
    {
        auto message = std::string{};
        const auto fault = kept.open(blocks::kLbDrawBlock, bytes, count, message);
        if (fault != blocks::BlockFault::None)
        {
            reader.fail("render configuration", std::move(message), fault == blocks::BlockFault::Unsupported ? Result::UnsupportedBinary : Result::InvalidBinary);
            return nullptr;
        }
    }
    return block->table<blocks::DrawScopeRecord>().data();
}

auto scopeOrder(const BlockReader& in, const blocks::DrawScopeRecord& scope, std::vector<std::int32_t>& sortGroups, levels::DrawLevels& levels) -> bool
{
    for (const auto& group : in.rows(scope.sortGroups))
    {
        if (!within(group.globalOrder, kLbMinGlobalOrder, kLbMaxGlobalOrder)) return in.fail("sortGroups", "globalOrder must be -128..127");
        sortGroups.push_back(group.globalOrder);
    }
    in.reader.sortGroups = sortGroups;
    if (auto message = std::string{}; levels::read(in.block, levels, message, in.reader.featureLevel) != Result::Ok) return in.fail("drawLevels", message);
    in.reader.levelEntries = levels.entries.size();
    return true;
}

auto Reader::renderGraph(std::string_view where, Kind kind, Draw& draw) -> bool
{
    const auto path = std::string(where) + ".renderGraph";
    const auto& bytes = draw.renderGraphBytes;
    if (bytes.empty() || RenderGraphProgram::load(bytes.data(), bytes.size(), draw.renderGraph) != Result::Ok)
        return fail(path, "missing or invalid Render Graph");
    struct Slot { const char* id; std::uint8_t width; };
    static const Slot sprite[] = {{"position", 3}, {"right", 3}, {"up", 3}, {"size", 2}, {"color", 4}};
    static const Slot model[] = {{"position", 3}, {"xAxis", 3}, {"yAxis", 3}, {"zAxis", 3}, {"scale", 3}, {"color", 4}};
    static const Slot metaball[] = {{"position", 3}, {"radius", 1}, {"weight", 1}, {"color", 4}};
    static const Slot decal[] = {{"position", 3}, {"xAxis", 3}, {"yAxis", 3}, {"zAxis", 3}, {"size", 3}, {"color", 4}};
    static const Slot project[] = {{"position", 3}};
    static const Slot light[] = {{"position", 3}, {"color", 4}, {"brightness", 1}, {"radius", 1}};
    static const Slot blur[] = {{"position", 3}, {"strength", 1}, {"reach", 1}, {"length", 1}};
    const Slot* slots = kind == Kind::Project ? project : kind == Kind::RadialBlur ? blur : kind == Kind::Light ? light : kind == Kind::Model ? model : kind == Kind::Metaball ? metaball : kind == Kind::Decal ? decal : sprite;
    const auto count = kind == Kind::Project ? 1u : kind == Kind::Model || kind == Kind::Decal ? 6u : kind == Kind::Metaball || kind == Kind::Light || kind == Kind::RadialBlur ? 4u : 5u;
    for (auto slot = 0u; slot < count; ++slot)
    {
        const auto found = draw.renderGraph->find(slots[slot].id);
        const auto* output = found < 0 ? nullptr : draw.renderGraph->output(static_cast<std::size_t>(found));
        if (!output || output->width != slots[slot].width)
            return fail(path, std::string("the Render Graph needs output ") + slots[slot].id + " (width " +
                std::to_string(slots[slot].width) + ")");
        // Sorting and Auto bounds take it for a place in the world.
        if (kind == Kind::Project && output->space != RenderGraphSpace::Position)
            return fail(path, "the output position of a project's renderer must have the space Position");
        // The list of lights is in host units: a place and a length convert, a brightness does not.
        if (kind == Kind::Light && output->space != (slot == 0 ? RenderGraphSpace::Position : slot == 3 ? RenderGraphSpace::Length : RenderGraphSpace::None))
            return fail(path, std::string("the output ") + slots[slot].id + " of a light has the wrong space");
        if (kind == Kind::RadialBlur && output->space != (slot == 0 ? RenderGraphSpace::Position : slot == 2 ? RenderGraphSpace::Length : RenderGraphSpace::None))
            return fail(path, std::string("the output ") + slots[slot].id + " of a radial blur has the wrong space");
        draw.renderSlots[slot] = static_cast<std::int32_t>(output->offset);
    }
    return true;
}

// What is wrong with the bits for this draw, or null. sorts: it sorts by the view depth or the distance.
auto viewDependenceProblem(std::uint32_t bits, bool ribbon, bool sorts) noexcept -> const char*
{
    if (bits > kLbViewDependentAll) return "must be ViewDependence bits (0..15); compile the package again if another version wrote it";
    if (((bits & kLbViewDependentSort) && (ribbon || !sorts)) || ((bits & kLbViewDependentRibbonFacing) && !ribbon))
        return "does not fit this draw; another version compiled the package: compile it again";
    return nullptr;
}

auto viewDependence(const BlockReader& in, const blocks::DrawRendererRecord& item, const std::string& path, Draw& draw) -> bool
{
    const auto sorts = item.sortMode == blocks::GpuSortMode::ViewDepth || item.sortMode == blocks::GpuSortMode::Distance;
    if (const auto* problem = viewDependenceProblem(item.viewDependent, draw.kind == Kind::Ribbon, sorts)) return in.fail(path + ".viewDependent", problem);
    draw.viewDependent = item.viewDependent;
    return true;
}

} // namespace liberafx::draw::detail

namespace liberafx::draw {

namespace draw_description_detail {
using detail::BlockReader;
using detail::optionalId;
using detail::within;
using Record = blocks::DrawRendererRecord;

const auto cpuBounds = Bounds{BoundsMode::Auto, 0.5, {}, {}};

// #168 the renderer's per-particle Sort Mode, #226 its method and resolution (cells per axis or buckets).
auto sortMode(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    draw.sortMode = static_cast<ParticleSortMode>(item.sortMode);
    draw.sortMethod = static_cast<ParticleSortMethod>(item.sortMethod);
    draw.sortResolution = item.sortResolution;
    if (!validParticleSortSettings({draw.sortMode, draw.sortMethod, draw.sortResolution}))
        return in.fail(path, "sortMethod cells needs sortResolution 2..8 and buckets 16..512, with sortMode viewDepth or distance");
    return true;
}

auto drawBounds(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    auto bounds = std::optional<Bounds>{};
    if (!detail::bounds(in, item.bounds, path, bounds)) return false;
    draw.bounds = bounds.value_or(cpuBounds);
    return true;
}

auto common(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    draw.nodeId = item.nodeId;
    if (!detail::matrixRows(in, item.drawMatrix, path + ".drawMatrixRowNodeIds", draw.drawMatrix)) return false;
    draw.proceduralTexture = optionalId(item.proceduralTexture);
    draw.proceduralMaterial = optionalId(item.proceduralMaterial);
    draw.proceduralModel = optionalId(item.proceduralModel);
    draw.renderGraphBytes = in.bytes(item.renderGraph);
    return detail::viewDependence(in, item, path, draw) && detail::target(in, item.target, path, draw.target) && drawBounds(in, item, path, draw) &&
        sortMode(in, item, path, draw);
}

auto drawResources(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    return detail::resources(in, item.materials, item.textures, item.inputs, path, draw.materials, draw.textures, draw.inputs);
}

// #151 2b, #285 stage 2: a CPU sprite's or model's gpuRenderGraph (the GPU renderer's renderGraph object plus
// cpuInputs), checked against that renderer's output slots.
auto cpuRendererGpu(const BlockReader& in, const Record& item, const std::string& path, Draw& draw,
    gpu_payload::RendererKind kind) -> bool
{
    auto& reader = in.reader;
    draw.gpuRenderFallback = in.string(item.gpuRenderFallback);
    const auto* graph = in.row(item.gpuRenderGraph);
    if (!graph) return true;
    const auto where = path + ".gpuRenderGraph";
    auto out = CpuSpriteGpuProgram{};
    // The packet reads the CPU values (seed, id, normalized age, Custom) as named attributes of the uploaded particle.
    auto program = std::make_shared<gpu_payload::RenderProgram>();
    if (graph->packet.bytes > gpu_payload::detail::kLbMaxRenderPacket) return reader.fail(where + ".base64", "the packet has more than 768 KiB");
    if (!gpu_payload::detail::renderProgram(reader, gpu_payload::detail::graphSource(in, *graph), where, kind, false, *program, 0))
        return false;
    // #394: an uploaded CPU particle has no Seed or Alive of its own (docs/design/particle-layout.md, "Uploaded CPU particles"):
    // its seed and Custom values are named attributes, and another value uses the place.
    if (program->reads & ~gpu::kLbGpuUploadReads)
        return reader.fail(where, "the packet reads Seed or Alive from the particle, where a CPU particle has none");
    auto named = gpu::LbNamedWords{};
    const auto inputs = in.rows(graph->cpuInputs);
    for (auto index = std::size_t{}; index < inputs.size(); ++index)
    {
        const auto& value = inputs[index];
        const auto expected = value.source == blocks::DrawCpuInput::Orientation ? 4u : 1u;
        if (value.index > 255 || value.width != expected || !gpu::validGpuNamedWord(value.offset, value.width, program->particleLayout) ||
            !named.emplace(value.offset, value.width).second)
            return reader.fail(where + ".cpuInputs[" + std::to_string(index) + "]", "needs an index, and an offset and width inside the particle");
        auto input = CpuSpriteGpuInput{};
        input.source = static_cast<CpuSpriteGpuInput::Source>(value.source);
        input.index = value.index;
        input.offset = value.offset;
        input.width = value.width;
        out.inputs.push_back(input);
    }
    out.particleLayout = gpu::layoutWithNamed(gpu::gpuUploadLayout(program->reads), named);
    if (out.particleLayout != program->particleLayout)
        return reader.fail(where, "the packet reads a particle of another layout: export the effect again", Result::UnsupportedBinary);
    out.positionSource = static_cast<CpuSpriteGpuProgram::PositionSource>(graph->positionSource);
    out.boundsFallback = in.string(graph->boundsFallback);
    out.sizeSource = static_cast<CpuSpriteGpuProgram::SizeSource>(graph->sizeSource);
    if (out.sizeSource == CpuSpriteGpuProgram::SizeSource::Constant) std::copy(graph->sizeConstant.begin(), graph->sizeConstant.end(), out.sizeConstant);
    out.program = std::move(program);
    draw.gpuRenderGraph = std::move(out);
    return true;
}

auto sprite(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Sprite;
    if (!common(in, item, path, draw)) return false;
    draw.material = in.string(item.material);
    if (draw.material.empty()) return in.fail(path, "a sprite names its material");
    if (draw.material == "builtin:default-sprite-additive")
        return in.fail(path, "only a material decides how it blends now; export the effect again");
    if (const auto* soft = in.row(item.softParticles))
    {
        // #219: only the built-in default sprite material fades; the compiler writes it for no other.
        draw.soft.distance = soft->distance;
        draw.soft.fadeStart = soft->cameraFadeStart;
        draw.soft.fadeLength = soft->cameraFadeLength;
        if (!draw.soft.valid())
            return in.fail(path + ".softParticles",
                "needs distance 0..100, cameraFadeStart 0..10000 and cameraFadeLength 0..10000 (metres)");
        if (draw.material != "builtin:default-sprite-alpha")
            return in.fail(path + ".softParticles", "only a sprite drawn with the built-in default material has softParticles");
    }
    if (!in.reader.renderGraph(path, Kind::Sprite, draw) || !cpuRendererGpu(in, item, path, draw, gpu_payload::RendererKind::Sprite) ||
        !detail::materialParameters(in, item, path, true, draw.renderGraph->stride(), draw.materialParameters) || !drawResources(in, item, path, draw))
        return false;
    draw.drawScale = item.drawScale;
    if (draw.drawScale <= 0 || draw.drawScale > 1e30) return in.fail(path, "drawScale must be a positive number");
    draw.frameBlend = item.frameBlend != 0;
    if (const auto* animation = in.row(item.spriteAnimation))
    {
        if (animation->partCount > 65536) return in.fail(path + ".spriteAnimation", "at most 65536 parts");
        const auto values = in.block.data<double>(animation->values);
        draw.spriteAnimation = SpriteAnimation{1, animation->partCount, {values.begin(), values.end()}};
    }
    return detail::materialCustomSlots(in, item, path, draw);
}

} // namespace draw_description_detail

auto detail::matrixRows(const BlockReader& in, const std::array<Id, 4>& ids, const std::string& path, std::optional<std::array<Id, 4>>& out) -> bool
{
    out.reset();
    const auto set = std::count_if(ids.begin(), ids.end(), detail::isId);
    if (set == 0) return true;
    if (set != 4) return in.fail(path, "expected 4 row node ids");
    out = ids;
    return true;
}

auto detail::materialCustomSlots(const BlockReader& in, const blocks::DrawRendererRecord& item, const std::string& path, Draw& draw) -> bool
{
    const auto custom = in.rows(item.materialCustomSlots);
    if (custom.empty()) return true;
    if (custom.size() < 16 || !draw.proceduralMaterial)
        return in.fail(path + ".materialCustomSlots", "needs at least 16 slots and a Procedural Material");
    for (const auto& entry : custom)
    {
        if (!within(entry.slot, -1, 1 << 20)) return in.fail(path + ".materialCustomSlots", "bad slot");
        draw.materialCustomSlots.push_back(entry.slot);
    }
    return true;
}
using namespace draw_description_detail;

// #300 an engine parameter wired to a graph value is set on the material each frame, so every effect has its own.
auto detail::unmergedReason(const Draw& draw) -> std::string
{
    if (draw.kind != Kind::Sprite && draw.kind != Kind::Model && draw.kind != Kind::Decal) return {};
    const auto& inputs = draw.model ? draw.model->inputs : draw.inputs;
    const auto& materials = draw.model ? draw.model->materials : draw.materials;
    auto names = std::string{};
    const std::string* path = nullptr;
    for (const auto& input : inputs)
    {
        if (!input.parameter || !input.source) continue;
        for (const auto& material : materials)
            if (!path && material.slot == input.parameter->slot) path = &material.path;
        names += (names.empty() ? "" : ", ") + input.parameter->name;
    }
    if (names.empty()) return {};
    return (path ? *path : draw.material) + ": animated material parameter " + names +
        ": each effect has its own material, so its draws do not merge with other effects" +
        // Sprites and models can pass the value with each instance instead.
        (draw.kind == Kind::Decal ? "" : "; a material parameter on the Render Output (Libera Parameter in the material) keeps them merged");
}

// The Material pin merge: the card's Engine Material slots replace the model's slots of the same number, and the
// model's textures and material parameters for those slots give way to the card's.
void detail::mergeMaterialPin(Model& model, std::vector<MaterialSlot> materials, std::vector<Texture> textures,
    std::vector<Input> inputs)
{
    const auto replaced = [&materials](std::int32_t slot) {
        for (const auto& material : materials)
            if (material.slot == slot) return true;
        return false;
    };
    auto keptMaterials = std::vector<MaterialSlot>{};
    for (auto& material : model.materials)
        if (!replaced(material.slot)) keptMaterials.push_back(std::move(material));
    for (auto& material : materials) keptMaterials.push_back(std::move(material));
    model.materials = std::move(keptMaterials);
    auto keptTextures = std::vector<Texture>{};
    for (auto& texture : model.textures)
        if (!replaced(texture.slot)) keptTextures.push_back(std::move(texture));
    for (auto& texture : textures) keptTextures.push_back(std::move(texture));
    model.textures = std::move(keptTextures);
    auto keptInputs = std::vector<Input>{};
    for (auto& input : model.inputs)
        if (!input.parameter || !replaced(input.parameter->slot)) keptInputs.push_back(std::move(input));
    // Card parameters go before the placement inputs, which stay last.
    auto placement = keptInputs.end();
    for (auto it = keptInputs.begin(); it != keptInputs.end(); ++it)
        if (!it->parameter) { placement = it; break; }
    keptInputs.insert(placement, std::make_move_iterator(inputs.begin()), std::make_move_iterator(inputs.end()));
    model.inputs = std::move(keptInputs);
}

namespace draw_description_detail {

auto model(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Model;
    if (!common(in, item, path, draw) || !in.reader.renderGraph(path, Kind::Model, draw) ||
        !cpuRendererGpu(in, item, path, draw, gpu_payload::RendererKind::Model) ||
        !detail::materialParameters(in, item, path, false, draw.renderGraph->stride(), draw.materialParameters))
        return false;
    const auto* value = in.row(item.model);
    const auto modelPath = path + ".model";
    if (!value) return in.fail(modelPath, "expected a model object");
    auto result = Model{};
    result.assetPath = in.string(value->assetPath);
    if (result.assetPath.empty() && !draw.proceduralModel) return in.fail(modelPath, "no model asset");
    if (!detail::resources(in, value->materials, value->textures, value->inputs, modelPath, result.materials, result.textures, result.inputs)) return false;
    auto materials = std::vector<MaterialSlot>{};
    auto textures = std::vector<Texture>{};
    auto inputs = std::vector<Input>{};
    if (!detail::resources(in, item.materials, item.textures, item.inputs, path, materials, textures, inputs)) return false;
    if (!materials.empty() || !textures.empty() || !inputs.empty())
        detail::mergeMaterialPin(result, std::move(materials), std::move(textures), std::move(inputs));
    draw.model = std::move(result);
    return true;
}

auto decal(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Decal;
    if (!common(in, item, path, draw)) return false;
    // Decals land on the scene the camera sees: no render-texture Target, no Procedural Material.
    if (draw.target.kind != TargetKind::Framebuffer) return in.fail(path, "a decal draws into the framebuffer only");
    if (draw.proceduralMaterial || draw.proceduralModel || draw.proceduralTexture)
        return in.fail(path, "a decal takes an Engine Material, not a Procedural Material");
    draw.decal = {};
    draw.decal.maxAngle = item.maxAngle;
    if (draw.decal.maxAngle <= 0 || draw.decal.maxAngle > 180) return in.fail(path, "maxAngle must be in (0, 180]");
    return in.reader.renderGraph(path, Kind::Decal, draw) && drawResources(in, item, path, draw);
}

auto light(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Light;
    if (!common(in, item, path, draw)) return false;
    // Light falls on the scene the camera sees, and it has no surface of its own.
    if (draw.target.kind != TargetKind::Framebuffer) return in.fail(path, "a light draws into the framebuffer only");
    if (draw.proceduralMaterial || draw.proceduralModel || draw.proceduralTexture || item.materials.count != 0)
        return in.fail(path, "a light takes no material");
    draw.light = {};
    draw.light.type = static_cast<LightType>(item.lightType);
    if (!detail::whole(item.maxLights, 1, kLbMaxLights, draw.light.maximum)) return in.fail(path, "maxLights must be 1..4096");
    return in.reader.renderGraph(path, Kind::Light, draw);
}

auto radialBlur(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::RadialBlur;
    if (!common(in, item, path, draw)) return false;
    // It blurs the picture of the camera, and it has no surface of its own.
    if (draw.target.kind != TargetKind::Framebuffer) return in.fail(path, "a radial blur works on the framebuffer only");
    if (draw.proceduralMaterial || draw.proceduralModel || draw.proceduralTexture || item.materials.count != 0)
        return in.fail(path, "a radial blur takes no material");
    draw.radialBlur.depthTest = item.depthTest != 0;
    return in.reader.renderGraph(path, Kind::RadialBlur, draw);
}

auto project(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Project;
    return common(in, item, path, draw) && detail::projectFields(in, item, path, draw);
}

auto metaball(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Metaball;
    if (!common(in, item, path, draw) || !in.reader.renderGraph(path, Kind::Metaball, draw) || !drawResources(in, item, path, draw)) return false;
    auto& out = draw.metaball;
    out = {};
    out.isoLevel = item.isoLevel;
    out.voxelSize = item.voxelSize;
    if (out.isoLevel <= 0 || out.isoLevel > 100) return in.fail(path, "isoLevel must be in (0, 100]");
    if (out.voxelSize <= 0 || out.voxelSize > 100) return in.fail(path, "voxelSize must be in (0, 100]");
    if (!detail::whole(item.maxGridResolution, 8, 96, out.maxGridResolution)) return in.fail(path, "maxGridResolution must be 8..96");
    return true;
}

// A debug draw, which only a preview has.
auto debugDraw(const BlockReader& in, const blocks::DrawNodeRecord& item, const std::string& path, std::vector<Draw>& draws) -> bool
{
    auto draw = Draw{};
    draw.kind = item.kind == blocks::DrawNodeKind::DebugText ? Kind::DebugText : Kind::DebugModel;
    draw.nodeId = item.nodeId;
    draw.bounds = cpuBounds;
    if (!detail::resources(in, item.materials, item.textures, item.inputs, path, draw.materials, draw.textures, draw.inputs)) return false;
    draw.text = in.string(item.text);
    draw.material = in.string(item.assetPath);
    draw.textSize = item.size;
    if (draw.textSize <= 0 || draw.textSize > kLbMaxDebugSize) return in.fail(path, "size must be in (0, 1e4]");
    if (draw.kind == Kind::DebugText && draw.text.size() > kLbMaxDebugTextBytes) return in.fail(path, "text must be at most 1024 bytes");
    if (draw.kind == Kind::DebugModel && (draw.material.empty() || draw.material.size() > kLbMaxDebugAssetBytes))
        return in.fail(path, "assetPath must be 1..512 bytes");
    // The world Matrix rows and the visibility, once each.
    auto seen = 0u;
    for (const auto& input : draw.inputs)
    {
        const auto row = input.id.size() == 4 && input.id.compare(0, 3, "row") == 0 && input.id[3] >= '0' &&
            input.id[3] <= '3';
        const auto bit = row ? 1u << (input.id[3] - '0') : input.id == "visible" ? 16u : 0u;
        if (!bit || (seen & bit) || input.width != (row ? 4u : 1u))
            return in.fail(path + ".inputs", "debug draws take row0..row3 (width 4) and visible (width 1) once each");
        seen |= bit;
    }
    if (seen != 31u) return in.fail(path + ".inputs", "debug draws take row0..row3 and visible");
    draws.push_back(std::move(draw));
    return true;
}

// Every procedural reference of a draw names a resource of this configuration, of the matching kind.
auto proceduralReferences(detail::Reader& reader, RenderDescription& description) -> bool
{
    for (auto index = std::size_t{}; index < description.draws.size(); ++index)
    {
        auto& draw = description.draws[index];
        const auto check = [&](const std::optional<Id>& reference, ProceduralKind kind, const char* field) {
            if (!reference) return true;
            const auto* found = findProcedural(description, *reference);
            if (found && found->kind == kind) return true;
            return reader.fail("draws[" + std::to_string(index) + "]." + field,
                "names no procedural resource of that kind in this configuration");
        };
        if (draw.proceduralModel && draw.kind != Kind::Model)
            return reader.fail("draws[" + std::to_string(index) + "].proceduralModel", "only Model renderers draw one");
        // #351: a Vertex Animation takes the place of a Procedural Model, and its draw has the place in the animation.
        const auto* model = draw.proceduralModel ? findProcedural(description, *draw.proceduralModel) : nullptr;
        const auto moves = model && model->kind == ProceduralKind::VertexAnimation;
        if (moves != (draw.materialParameters.animation() >= 0))
            return reader.fail("draws[" + std::to_string(index) + "].animationOffset", "a Vertex Animation needs it, and nothing else has it");
        if ((!moves && !check(draw.proceduralModel, ProceduralKind::Model, "proceduralModel")) ||
            !check(draw.proceduralTexture, ProceduralKind::Texture, "proceduralTexture") ||
            !check(draw.proceduralMaterial, ProceduralKind::Material, "proceduralMaterial"))
            return false;
        if (draw.ribbon && draw.proceduralMaterial)
        {
            const auto& material = findProcedural(description, *draw.proceduralMaterial)->definition;
            // Of a Point Set only a rule that joins points two by two has a value to give: the link's random number (#479).
            draw.ribbon->particleValues = draw.ribbon->particles && (!draw.ribbon->pointSet || ribbon_adapter::joinsPairs(draw.ribbon->topology.rule)) &&
                procedural_adapter::particleRows(material) != 0;
            draw.ribbon->materialSlots = draw.materialCustomSlots;
        }
    }
    return true;
}

template <typename Binding>
auto rowBindings(const BlockReader& in, blocks::Rows<Binding> list, const char* name, std::vector<RowBinding>& out) -> bool
{
    out.clear();
    for (const auto& entry : in.rows(list))
    {
        for (const auto& existing : out)
            if (existing.nodeId == entry.nodeId) return in.fail(name, "two entries bind the same node");
        out.push_back({entry.nodeId, {entry.rows.begin(), entry.rows.end()}});
    }
    return true;
}

auto renderer(const BlockReader& in, const Record& item, const std::string& path, Draw& draw) -> bool
{
    switch (item.kind)
    {
    case blocks::DrawKind::None: return sprite(in, item, path, draw);
    case blocks::DrawKind::Model: return model(in, item, path, draw);
    case blocks::DrawKind::Metaball: return metaball(in, item, path, draw);
    case blocks::DrawKind::Ribbon: return detail::ribbon(in, item, path, draw);
    case blocks::DrawKind::Decal: return decal(in, item, path, draw);
    case blocks::DrawKind::Light: return light(in, item, path, draw);
    case blocks::DrawKind::RadialBlur: return radialBlur(in, item, path, draw);
    case blocks::DrawKind::Project: return project(in, item, path, draw);
    }
    return in.fail(path, "unknown renderer kind");
}

auto describe(const BlockReader& in, const blocks::DrawScopeRecord& scope, bool includePreview, RenderDescription& result) -> bool
{
    auto& reader = in.reader;
    result.renderView = in.string(scope.renderView);
    if (result.renderView.empty()) return reader.fail("renderView", "expected a view name");
    if (!detail::scopeOrder(in, scope, result.sortGroups, result.levels)) return false;
    const auto nodes = in.rows(scope.nodes);
    for (auto index = std::size_t{}; includePreview && index < nodes.size(); ++index)
        if (!debugDraw(in, nodes[index], "nodes[" + std::to_string(index) + "]", result.draws)) return false;
    const auto renderers = in.rows(scope.renderers);
    for (auto index = std::size_t{}; index < renderers.size(); ++index)
    {
        const auto& item = renderers[index];
        const auto path = "cpuParticles[" + std::to_string(index) + "]";
        auto draw = Draw{};
        if (!renderer(in, item, path, draw)) return false;
        // #420: whose particles it draws; a ribbon names its source itself.
        if (draw.kind != Kind::Ribbon)
        {
            if (!detail::isId(item.systemNodeId)) return reader.fail(path, "missing systemNodeId (export the effect again)");
            draw.systemNodeId = item.systemNodeId;
        }
        draw.unmerged = detail::unmergedReason(draw);
        result.draws.push_back(std::move(draw));
    }
    for (auto index = 0u; index < result.draws.size(); ++index)
        for (auto other = 0u; other < index; ++other)
            if (result.draws[other].nodeId == result.draws[index].nodeId)
                return reader.fail("render configuration", "two draws have the same nodeId");
    result.draws.erase(std::remove_if(result.draws.begin(), result.draws.end(), [&](const Draw& draw) {
        return levels::leftOut(result.levels, draw.target.levels);
    }), result.draws.end());
    return rowBindings(in, scope.drawTransforms, "gpuDrawTransforms", result.gpuDrawTransforms) &&
        rowBindings(in, scope.emitterTransforms, "gpuEmitterTransforms", result.gpuEmitterTransforms) &&
        rowBindings(in, scope.discontinuity, "gpuDiscontinuity", result.gpuDiscontinuity) &&
        detail::procedural(in, scope, result) && proceduralReferences(reader, result);
}
} // namespace draw_description_detail
using namespace draw_description_detail;

auto mayShareBatch(const RenderDescription& description, std::size_t draw, bool gpuParticles) noexcept -> bool
{
    if (draw >= description.draws.size() || gpuParticles) return false;
    const auto& own = description.draws[draw];
    if (own.kind != Kind::Sprite && own.kind != Kind::Model) return false;
    if (own.target.kind != TargetKind::Framebuffer || own.target.levels >= 0 || own.target.order != 0) return false;
    if (!own.gpuRenderGraph || !own.gpuRenderGraph->program || own.gpuRenderGraph->program->slots[0] < 0) return false;
    for (const auto& other : description.draws)
    {
        if (&other == &own) continue;
        if (other.kind == Kind::Ribbon) return false;
        const auto particles = other.kind == Kind::Sprite || other.kind == Kind::Model || other.kind == Kind::Metaball || other.kind == Kind::Decal;
        if (particles && other.target.kind == TargetKind::Framebuffer && other.target.group == own.target.group) return false;
    }
    return true;
}

auto describeRender(const std::uint8_t* bytes, std::size_t byteCount, RenderDescription& out, bool includePreview,
    DescribeError* error, std::uint32_t featureLevel, const blocks::Block* opened) -> Result
{
    auto reader = detail::Reader{};
    reader.featureLevel = featureLevel;
    auto result = RenderDescription{};
    auto ok = false;
    try
    {
        auto kept = blocks::Block{};
        const blocks::Block* block = nullptr;
        const auto* scope = detail::openDraws(reader, bytes, byteCount, opened, kept, block);
        ok = scope && describe({reader, *block}, *scope, includePreview, result);
    }
    catch (...)
    {
        reader.error = {Result::InvalidArgument, "render configuration: out of memory"};
        ok = false;
    }
    if (error) *error = reader.error;
    if (!ok) return reader.error.result == Result::Ok ? Result::InvalidBinary : reader.error.result;
    out = std::move(result);
    return Result::Ok;
}

} // namespace liberafx::draw
