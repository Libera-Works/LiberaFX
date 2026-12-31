// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): one GPU particle program's delivery: metadata, kernels and their
// packets, resources (Scene Depth and generated slots), constraints and renderer bindings.
#include "LbGpuPayloadDetail.h"
#include "LbGpuNamedRows.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <string_view>
#include <unordered_set>

namespace liberafx::gpu_payload::detail {

namespace gpu_payload_program_detail {

// named gets the solver's words: with the kernels' it is what the particle holds.
auto constraint(const BlockReader& in, const blocks::GpuConstraintRecord& values, const std::string& where, gpu::LbNamedWords& named, Constraints& out) -> bool
{
    auto c = Constraints{};
    const auto real = [](float value, float minimum, float maximum, float& target) {
        target = value;
        return within(value, minimum, maximum);
    };
    constexpr auto maxFloat = std::numeric_limits<float>::max();
    // Eight words are two rows. Whether they lie in the particle comes out with its layout (layoutWithNamed).
    const auto words = [&](std::uint32_t offset, std::uint32_t count, std::uint32_t& target) {
        target = offset;
        if (offset >= gpu::kLbGpuMaxParticleRows * 4) return false;
        return count == 8 ? gpu::addNamedWord(named, offset, 4) && gpu::addNamedWord(named, offset + 4, 4) : gpu::addNamedWord(named, offset, count);
    };
    const auto optional = [&](std::int32_t offset, std::uint32_t& target) {
        if (offset >= 0) return words(static_cast<std::uint32_t>(offset), 1, target);
        target = kLbNoConstraintOffset;
        return offset == -1;
    };
    const auto shapes = in.rows(values.shapes);
    auto shapesOk = shapes.size() * 8 <= c.shapes.size();
    c.shapeCount = shapesOk ? static_cast<std::uint32_t>(shapes.size()) : 0u;
    for (auto index = std::size_t{}; index < c.shapeCount; ++index)
    {
        std::copy(shapes[index].values.begin(), shapes[index].values.end(), c.shapes.begin() + static_cast<std::ptrdiff_t>(index * 8));
        const auto kind = shapes[index].values[3];
        shapesOk = shapesOk && (kind == 0 || kind == 1 || kind == 2 || kind == 5 || kind == 6);
    }
    if (!shapesOk || !real(values.collideRadius, 0, maxFloat, c.collideRadius) || !real(values.collideFriction, 0, 1, c.collideFriction) ||
        !whole(values.iterations, 1, 32, c.iterations) || !whole(values.substeps, 1, 8, c.substeps) ||
        !real(values.compliance, 0, maxFloat, c.compliance) || !real(values.bendCompliance, 0, maxFloat, c.bendCompliance) ||
        !real(values.damping, 0, 1, c.damping) || !real(values.breakStretch, 0, maxFloat, c.breakStretch) ||
        (c.breakStretch != 0 && c.breakStretch <= 1) || !words(values.idOffset, 1, c.idOffset) || !words(values.prevOffset, 3, c.prevOffset) ||
        !words(values.linkOffset, 8, c.linkOffset) || !words(values.restOffset, 8, c.restOffset) || !words(values.invMassOffset, 1, c.invMassOffset) ||
        !optional(values.restScaleOffset, c.restScaleOffset) || !optional(values.tensionOffset, c.tensionOffset))
        return in.fail(where, "1-32 iterations, 1-8 substeps, damping 0-1, break stretch 0 or above 1, at "
            "most 8 shapes, collide radius 0 or more, collide friction 0-1, and solver words inside the particle");
    out = c;
    return true;
}

// #572: the hash of what the simulation runs, as Converter/Gpu/GpuProgramHash.cs writes it: the same parts in the same order.
auto contentHash(const BlockReader& in, const blocks::GpuProgramRecord& record, const blocks::GpuMetadataRecord& metadata) -> std::string
{
    auto bytes = std::vector<std::uint8_t>{};
    const auto number = [&](std::uint32_t value) {
        for (auto shift = 0u; shift < 32u; shift += 8u) bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    };
    const auto real = [&](float value) {
        auto bits = std::uint32_t{};
        std::memcpy(&bits, &value, sizeof(bits));
        number(bits);
    };
    const auto text = [&](std::string_view value) {
        number(static_cast<std::uint32_t>(value.size()));
        bytes.insert(bytes.end(), value.begin(), value.end());
    };
    text("LiberaFx.GpuProgram.1");
    number(metadata.capacity);
    number(metadata.particleStride);
    const auto kernels = in.rows(record.registerKernels);
    for (const auto stage : {blocks::GpuStage::Spawn, blocks::GpuStage::Update})
        for (const auto& kernel : kernels)
        {
            if (kernel.stage != stage) continue;
            // As it is in the package: the numbers of the engine's own operators are not in it yet.
            const auto packet = in.block.data(kernel.packet);
            text(in.text(kernel.id));
            number(static_cast<std::uint32_t>(packet.size()));
            bytes.insert(bytes.end(), packet.begin(), packet.end());
            const auto operators = in.rows(kernel.operators);
            number(static_cast<std::uint32_t>(operators.size()));
            for (const auto& item : operators)
            {
                number(item.op);
                text(in.text(item.name));
            }
        }
    const auto resources = in.rows(metadata.resources);
    number(static_cast<std::uint32_t>(resources.size()));
    for (const auto& resource : resources)
    {
        text(in.text(resource.id));
        text(resource.kind == blocks::GpuResourceKind::SceneDepth ? "SceneDepth" : "Texture2D");
    }
    const auto constraints = in.rows(metadata.constraints);
    number(static_cast<std::uint32_t>(constraints.size()));
    for (const auto& item : constraints)
    {
        number(item.iterations);
        number(item.substeps);
        for (const auto value : {item.compliance, item.bendCompliance, item.damping, item.breakStretch, item.collideRadius, item.collideFriction}) real(value);
        const auto shapes = in.rows(item.shapes);
        number(static_cast<std::uint32_t>(shapes.size()));
        for (const auto& shape : shapes)
            for (const auto value : shape.values) real(value);
        for (const auto word : {item.idOffset, item.prevOffset, item.linkOffset, item.restOffset, item.invMassOffset}) number(word);
        for (const auto word : {item.restScaleOffset, item.tensionOffset}) number(static_cast<std::uint32_t>(word));
    }
    return sha256Hex(bytes.data(), bytes.size());
}

// metadata.constraints: the system's Constraints from top to bottom. Each has link words of its own; the rest is the particle's.
auto constraints(const BlockReader& in, const blocks::GpuMetadataRecord& metadata, const std::string& where, gpu::LbNamedWords& named,
    std::vector<Constraints>& out) -> bool
{
    out.clear();
    const auto list = in.rows(metadata.constraints);
    if (list.size() > kLbMaxTopologyDraws) return in.fail(where, "at most 8 Constraints");
    for (auto index = std::size_t{}; index < list.size(); ++index)
    {
        auto c = Constraints{};
        const auto entry = path(where, index);
        if (!constraint(in, list[index], entry, named, c)) return false;
        const auto apart = [](std::uint32_t x, std::uint32_t y) { return x + 8 <= y || y + 8 <= x; };
        auto own = apart(c.linkOffset, c.restOffset);
        for (const auto& other : out)
            own = own && apart(c.linkOffset, other.linkOffset) && apart(c.linkOffset, other.restOffset) &&
                apart(c.restOffset, other.linkOffset) && apart(c.restOffset, other.restOffset) && c.idOffset == other.idOffset &&
                c.prevOffset == other.prevOffset && c.invMassOffset == other.invMassOffset &&
                c.restScaleOffset == other.restScaleOffset && c.tensionOffset == other.tensionOffset;
        if (!own) return in.fail(entry, "every Constraint has link words of its own and shares the particle's other words");
        out.push_back(c);
    }
    return true;
}

// #193: every Constraint has Stretch link topologies (Bend ones are optional); link topologies belong to a program with
// constraints only, and none of them is also a Point Set publish.
auto constraintLinks(Reader& reader, const std::string& where, const Program& program) -> bool
{
    auto stretch = std::vector<bool>(program.constraints.size());
    for (const auto& draw : program.topologyDraws)
    {
        if (draw.links == 0)
        {
            if (draw.constraint != 0 || draw.group != 0) return reader.fail(where + ".topologyDraws", "only a link topology names a Constraint");
            continue;
        }
        if (program.constraints.empty()) return reader.fail(where + ".topologyDraws", "link topologies need constraints");
        if (draw.constraint >= program.constraints.size() || draw.group > draw.constraint)
            return reader.fail(where + ".topologyDraws", "a link topology is built before the Constraint that it feeds");
        if (draw.links == 1) stretch[draw.constraint] = true;
        // Built only for the solver: never drawn, no Filter and no Loop (links are the rule's pairs, recorded before
        // the Filter cuts strips); Trail and Radial join no pairs.
        if (!draw.publishOnly || draw.loop || draw.filterLength != 0 || draw.rule == TopologyRule::Trail || draw.rule == TopologyRule::Radial)
            return reader.fail(where + ".topologyDraws", "a link topology is publish-only, without Loop or Filter, and not a Trail or Radial");
    }
    const auto breaks = std::any_of(program.constraints.begin(), program.constraints.end(), [](const Constraints& c) { return c.breakStretch > 0; });
    for (const auto& publish : program.pointSetPublishes)
    {
        if (publish.events == gpu_point_set::kLbEventLinks && !breaks)
            return reader.fail(where + ".pointSetPublishes", "broken links need constraints with a breakStretch");
        if (publish.topology != kLbNoTopologyDraw && program.topologyDraws[publish.topology].links != 0)
            return reader.fail(where + ".pointSetPublishes", "a link topology is not a Point Set");
    }
    if (std::find(stretch.begin(), stretch.end(), false) != stretch.end())
        return reader.fail(where + ".topologyDraws", "every Constraint needs a Stretch link topology");
    return true;
}

auto spriteAnimation(const BlockReader& in, blocks::Rows<blocks::GpuSpriteAnimationRecord> row, const std::string& where,
    std::optional<draw::SpriteAnimation>& out) -> bool
{
    out.reset();
    const auto* record = in.row(row);
    if (!record) return true;
    if (record->partCount > 32 || isId(record->library))
        return in.fail(where, "needs 0..32 parts and its values, which the package's library gives when the package is loaded");
    const auto values = in.block.data<double>(record->values);
    auto animation = draw::SpriteAnimation{1, record->partCount, {values.begin(), values.end()}};
    auto check = ParticleSpriteAnimation{};
    if (check.configure(animation.values.data(), animation.values.size(), animation.partCount) != Result::Ok)
        return in.fail(where, "invalid sprite animation");
    if (!check.gpuCompatible()) return in.fail(where, "sprite timing exceeds GPU float precision");
    out = std::move(animation);
    return true;
}

// #300, #351: the parameters that every instance holds, as the draw description reads them.
auto materialParameters(const BlockReader& in, const blocks::GpuRendererRecord& item, const std::string& where, std::uint32_t stride,
    draw::MaterialParameters& out) -> bool
{
    auto entries = std::vector<draw::detail::MaterialParameterEntry>{};
    for (const auto& record : in.rows(item.materialParameters))
        entries.push_back({record.channel, record.offset, record.values, in.string(record.name)});
    const auto model = item.kind == blocks::GpuRendererKind::Model;
    if (item.animationOffset < -1) return in.fail(where + ".animationOffset", "outside the Render Graph's output row");
    return draw::detail::materialParameters(in.reader, std::move(entries), model && item.animationOffset >= 0 ? item.animationOffset : -1,
        where, !model, stride, out);
}

auto renderer(const BlockReader& in, const blocks::GpuRendererRecord& item, const std::string& where, std::uint32_t particleLayout, Renderer& out) -> bool
{
    auto& reader = in.reader;
    out.flowId = in.string(item.flowId);
    if (!token(out.flowId)) return reader.fail(where + ".flowId", "expected a flow id");
    out.kind = static_cast<RendererKind>(item.kind);
    out.material = in.string(item.material);
    out.proceduralMaterial = optionalId(item.proceduralMaterial);
    out.proceduralTexture = optionalId(item.proceduralTexture);
    if (!resources(in, item.materials, item.textures, item.inputs, where, out.materials, out.textures, out.inputs)) return false;
    // A sprite quad or a metaball surface draws with the built-in default, a procedural or an engine material; a model
    // draws with its own engine materials.
    if (out.kind == RendererKind::Decal)
    {
        // #175: a decal takes the engine's default decal or an Engine Material (a decal material), never a procedural one.
        if (out.proceduralMaterial || out.proceduralTexture ||
            !(out.material == "builtin:default-decal" || (out.material == "builtin:engine-material" && !out.materials.empty())))
            return reader.fail(where + ".material", "a decal renderer draws with builtin:default-decal or an engine material");
    }
    else if (out.kind == RendererKind::Light)
    {
        if (out.proceduralMaterial || out.proceduralTexture || !out.materials.empty() || out.material != "builtin:light")
            return reader.fail(where + ".material", "a light takes no material");
    }
    else if (out.kind != RendererKind::Model)
    {
        const auto& material = out.material;
        if (material == "builtin:default-sprite-additive")
            return reader.fail(where + ".material", "only a material decides how it blends now; export the effect again");
        const auto known = material == "builtin:default-sprite-alpha" ||
            material == "builtin:default-metaball" || (material == "builtin:procedural-material" && out.proceduralMaterial) ||
            (material == "builtin:engine-material" && !out.materials.empty());
        if (!known)
            return reader.fail(where + ".material", "unsupported material '" + material +
                "' (a procedural material names proceduralMaterial, an engine material its materials)");
    }
    out.sizeScale = item.sizeScale;
    if (out.sizeScale <= 0 || out.sizeScale > 10000 || static_cast<float>(out.sizeScale) <= 0)
        return reader.fail(where + ".sizeScale", "must be in (0, 10000]");
    out.frameBlend = item.frameBlend != 0;
    if (const auto* soft = in.row(item.softParticles))
    {
        // #219: only a sprite drawn with the built-in default material fades.
        out.soft.distance = soft->distance;
        out.soft.fadeStart = soft->cameraFadeStart;
        out.soft.fadeLength = soft->cameraFadeLength;
        if (!out.soft.valid())
            return reader.fail(where + ".softParticles",
                "needs distance 0..100, cameraFadeStart 0..10000 and cameraFadeLength 0..10000 (metres)");
        if (out.kind != RendererKind::Sprite ||
            out.material != "builtin:default-sprite-alpha")
            return reader.fail(where + ".softParticles", "only a sprite drawn with the built-in default material has softParticles");
    }
    out.sortMode = static_cast<ParticleSortMode>(item.sortMode);
    if (out.sortMode != ParticleSortMode::None && (out.kind == RendererKind::Metaball || out.kind == RendererKind::Decal || out.kind == RendererKind::Light))
        return reader.fail(where + ".sortMode", "is for a Sprite or a Model");
    out.sortMethod = static_cast<ParticleSortMethod>(item.sortMethod);
    out.sortResolution = item.sortResolution;
    if (!validParticleSortSettings({out.sortMode, out.sortMethod, out.sortResolution}))
        return reader.fail(where + ".sortMethod", "must be exact, cells (sortResolution 2..8) or buckets (16..512), with sortMode viewDepth or distance (#226)");
    const auto sorts = out.sortMode == ParticleSortMode::ViewDepth || out.sortMode == ParticleSortMode::Distance;
    if (const auto* problem = draw::detail::viewDependenceProblem(item.viewDependent, false, sorts)) // #285
        return reader.fail(where + ".viewDependent", problem);
    out.viewDependent = item.viewDependent;
    if (!spriteAnimation(in, item.spriteAnimation, where + ".spriteAnimation", out.spriteAnimation) ||
        !renderProgram(reader, graphSource(in, *in.row(item.renderGraph)), where + ".renderGraph", out.kind, false, out.renderGraph, particleLayout) ||
        ((out.kind == RendererKind::Sprite || out.kind == RendererKind::Model) &&
            !materialParameters(in, item, where, out.renderGraph.stride, out.materialParameters)) ||
        !target(in, item.target, where, out.target) || !bounds(in, item.bounds, where, out.bounds))
        return false;
    if (out.kind == RendererKind::Metaball)
    {
        const auto* settings = in.row(item.metaball);
        if (!settings) return reader.fail(where + ".metaball", "a metaball renderer needs isoLevel, voxelSize and maxGridResolution");
        out.metaball.isoLevel = settings->isoLevel;
        out.metaball.voxelSize = settings->voxelSize;
        if (out.metaball.isoLevel <= 0 || out.metaball.isoLevel > 100) return reader.fail(where + ".metaball", "isoLevel must be in (0, 100]");
        if (out.metaball.voxelSize <= 0 || out.metaball.voxelSize > 100) return reader.fail(where + ".metaball", "voxelSize must be in (0, 100]");
        if (!whole(settings->maxGridResolution, 8, 96, out.metaball.maxGridResolution))
            return reader.fail(where + ".metaball", "maxGridResolution must be 8..96");
    }
    if (out.kind == RendererKind::Decal)
    {
        const auto* settings = in.row(item.decal);
        out.decal.maxAngle = settings ? settings->maxAngle : 0;
        if (out.decal.maxAngle <= 0 || out.decal.maxAngle > 180)
            return reader.fail(where + ".decal", "a decal renderer needs maxAngle in (0, 180]");
        if (out.target.kind != draw::TargetKind::Framebuffer || out.frameBlend || out.spriteAnimation)
            return reader.fail(where, "a decal renderer draws into the scene only, without sprite data");
    }
    if (out.kind == RendererKind::Light)
    {
        const auto* settings = in.row(item.light);
        if (!settings || settings->maxLights < 1 || settings->maxLights > draw::kLbMaxLights)
            return reader.fail(where + ".light", "a light renderer needs its type and maxLights 1..4096");
        out.light = {static_cast<draw::LightType>(settings->lightType), settings->maxLights};
        if (out.target.kind != draw::TargetKind::Framebuffer || out.frameBlend || out.spriteAnimation)
            return reader.fail(where, "a light renderer draws into the scene only, without sprite data");
    }
    if (out.kind == RendererKind::Model)
    {
        const auto* record = in.row(item.model);
        const auto modelPath = where + ".model";
        if (!record) return reader.fail(modelPath, "a model renderer needs its model");
        auto model = draw::Model{};
        model.assetPath = in.string(record->assetPath);
        if (!resources(in, record->materials, record->textures, record->inputs, modelPath, model.materials, model.textures, model.inputs))
            return reader.fail(modelPath, "invalid model");
        out.model = std::move(model);
        // #181: a Procedural Model on the Model pin draws with a Procedural Material, an Engine Material on its one
        // slot (#380) or white; an Engine Model with its own (or its Engine Material's) slots, or a Procedural Material on every slot.
        out.proceduralModel = optionalId(item.proceduralModel);
        if (out.proceduralModel && !out.model->assetPath.empty())
            return reader.fail(modelPath, "a Procedural Model has no model asset");
        if (out.proceduralModel && !out.model->materials.empty() &&
            (out.proceduralMaterial || out.model->materials.size() != 1 || out.model->materials[0].slot != 0))
            return reader.fail(modelPath, "a Procedural Model takes one material, on slot 0");
        if (!out.proceduralModel && out.model->assetPath.empty()) return reader.fail(modelPath, "an Engine Model needs its asset path");
        if (!out.proceduralModel && out.proceduralMaterial && !out.model->materials.empty())
            return reader.fail(modelPath, "an Engine Model takes a Procedural Material or engine materials, not both");
    }
    return true;
}

} // namespace gpu_payload_program_detail
using namespace gpu_payload_program_detail;

auto program(const BlockReader& in, const blocks::GpuProgramRecord& record, const std::string& where, Program& out) -> bool
{
    auto& reader = in.reader;
    const auto& metadata = *in.row(record.metadata);
    const auto paths = in.rows(record.resourceAssetPaths);
    const auto generated = in.rows(record.generatedResources);
    const auto packets = in.rows(record.registerKernels);
    const auto renderers = in.rows(record.rendererBindings);
    const auto meta = path(where, "metadata");
    out.nodeId = record.nodeId;
    out.programId = in.string(metadata.programId);
    out.contentHash = in.string(metadata.contentHash);
    if (out.contentHash.size() != 64 || out.contentHash.find_first_not_of("0123456789abcdef") != std::string::npos)
        return reader.fail(meta + ".contentHash", "must be 64 lowercase hex digits");
    out.dynamicSpawnRate = metadata.dynamicSpawnRate != 0;
    if (metadata.hasSpawnRate)
    {
        if (metadata.spawnRate < 0 || metadata.spawnRate > gpu::kLbGpuMaxSpawnRate) return reader.fail(meta + ".spawnRate", "must be 0..1000000");
        out.spawnRate = metadata.spawnRate;
    }
    if (!whole(metadata.capacity, 1, gpu::kLbGpuMaxParticlesPerPlayer, out.capacity))
        return reader.fail(meta + ".capacity", "must be 1..1000000");
    auto namedWords = gpu::LbNamedWords{}; // what the kernels and the solver write
    if (!constraints(in, metadata, meta + ".constraints", namedWords, out.constraints)) return false;

    // Kernels: one Spawn and one Update packet, each matching its metadata entry.
    const auto infos = in.rows(metadata.kernels);
    if (packets.size() != 2 || infos.size() != 2)
        return reader.fail(where + ".registerKernels", "expected one Spawn and one Update kernel");
    auto uses = std::array<PacketUse, 2>{};
    for (auto index = std::size_t{}; index < 2; ++index)
    {
        const auto& entry = packets[index];
        const auto at = path(where + ".registerKernels", index);
        const auto stage = static_cast<std::uint32_t>(entry.stage);
        auto& kernel = out.kernels[stage];
        if (!token(in.text(entry.id)) || !kernel.id.empty()) return reader.fail(at, "invalid or duplicate kernel id or stage");
        kernel.id = in.string(entry.id);
        // A packet never exceeds its largest valid layout (#225: instructions, constant pool and the header).
        const auto packet = in.block.data(entry.packet);
        if (packet.empty() || packet.size() > gpu::gpuPacketBytes(gpu::kLbGpuMaxInstructions, gpu::kLbGpuMaxConstantWords))
            return reader.fail(at + ".packet", "missing or oversized");
        kernel.packet.assign(packet.begin(), packet.end());
        if (!resolveOperators(reader, packetNames(in, entry.operators, entry.operatorPacks), at, kernel.packet, &out.nodePacks)) return false;
        auto message = std::string{};
        const auto valid = validateKernelPacket(kernel.packet.data(), kernel.packet.size(), kernel.id, stage, uses[stage], &message);
        if (valid != Result::Ok) return reader.fail(at, "kernel " + kernel.id + ": " + message, valid);
        kernel.instructions = detail::word(kernel.packet.data() + 12);
        kernel.registers = detail::word(kernel.packet.data() + 16);
    }
    if (out.kernels[0].id == out.kernels[1].id) return reader.fail(where + ".registerKernels", "duplicate kernel id");
    // #225: the rows of a particle follow from what is written; the solver writes Velocity. Every reader takes the word from here.
    auto agree = true;
    for (const auto& use : uses)
        for (const auto& [word, numbers] : use.named) agree = gpu::addNamedWord(namedWords, word, numbers) && agree;
    out.particleLayout = gpu::layoutWithNamed(gpu::gpuParticleLayout(uses[0].writes | uses[1].writes |
        (out.constraints.empty() ? 0u : 1u << gpu::kLbGpuParticleVelocitySlot)), namedWords);
    if (!agree || out.particleLayout == 0 || uses[0].particleLayout != out.particleLayout || uses[1].particleLayout != out.particleLayout ||
        metadata.particleStride != gpu::gpuParticleBytes(out.particleLayout))
        return reader.fail(meta, "the package has a particle of " + std::to_string(metadata.particleStride) +
            " bytes, which is not the one that its kernels write: export the effect again", Result::UnsupportedBinary);
    if (gpu::gpuParticleStorageBytes(out.capacity, out.particleLayout) > gpu::kLbGpuMaxWorkBytes)
        return reader.fail(meta, "particle memory budget exceeded", Result::InsufficientWork);
    auto seen = std::array<bool, 2>{};
    for (auto index = std::size_t{}; index < 2; ++index)
    {
        const auto& info = infos[index];
        const auto at = path(meta + ".kernels", index);
        const auto stage = static_cast<std::size_t>(info.stage);
        if (seen[stage]) return reader.fail(at, "duplicate stage");
        seen[stage] = true;
        auto& kernel = out.kernels[stage];
        kernel.dispatchGroupsX = (out.capacity + 63) / 64;
        if (in.text(info.id) != kernel.id || info.dispatchGroupsX != kernel.dispatchGroupsX)
            return reader.fail(at, "the kernel disagrees with its packet (id, ceil(capacity / 64) groups)");
    }

    // Flow: Spawn, Update, then one RenderSprite step per renderer binding.
    const auto flow = in.rows(metadata.flow);
    if (flow.size() < 2 || flow.size() > gpu::kLbGpuMaxFlowSteps) return reader.fail(meta + ".flow", "expected Spawn, Update and render steps");
    auto flowIds = std::unordered_set<std::string_view>{};
    auto renderSteps = std::vector<std::string>{};
    for (auto index = std::size_t{}; index < flow.size(); ++index)
    {
        const auto& step = flow[index];
        const auto at = path(meta + ".flow", index);
        const auto id = in.text(step.id), kernel = in.text(step.kernelId);
        if (!token(id) || !flowIds.insert(id).second) return reader.fail(at, "invalid or duplicate flow id");
        if (index < 2)
        {
            if (step.kind != (index == 0 ? blocks::GpuFlowKind::Spawn : blocks::GpuFlowKind::Update) || kernel != out.kernels[index].id)
                return reader.fail(at, "the flow starts with Spawn and Update running their kernels", Result::UnsupportedBinary);
            continue;
        }
        if (step.kind != blocks::GpuFlowKind::RenderSprite || !kernel.empty())
            return reader.fail(at, "after Spawn and Update the flow has RenderSprite steps only", Result::UnsupportedBinary);
        renderSteps.emplace_back(id);
    }

    // Resources: declared in register order; each bound by an engine path or generated from a fluid output.
    const auto resources = in.rows(metadata.resources);
    if (resources.size() > kLbMaxResources) return reader.fail(meta + ".resources", "at most 4 resources");
    if (paths.size() + generated.size() != resources.size())
        return reader.fail(where + ".resourceAssetPaths", "missing or unexpected resource bindings");
    const auto named = [&](const auto& list, std::string_view id) {
        return std::find_if(list.begin(), list.end(), [&](const auto& item) { return in.text(item.id) == id; });
    };
    for (const auto& item : paths)
        if (named(generated, in.text(item.id)) != generated.end())
            return reader.fail(where + ".resourceAssetPaths", "doubly bound resource " + in.string(item.id));
    auto resourceIds = std::unordered_set<std::string_view>{};
    for (auto slot = 0u; slot < kLbMaxResources; ++slot)
    {
        const auto depthRead = uses[0].sceneDepth[slot] || uses[1].sceneDepth[slot];
        if (slot >= resources.size())
        {
            if (depthRead) return reader.fail(where, "an instruction reads an undeclared resource slot");
            continue;
        }
        const auto& entry = resources[slot];
        const auto at = path(meta + ".resources", slot);
        out.resources.emplace_back();
        auto& resource = out.resources.back();
        resource.slot = slot;
        resource.id = in.string(entry.id);
        if (!token(resource.id) || !resourceIds.insert(in.text(entry.id)).second || entry.slot != slot)
            return reader.fail(at, "invalid or duplicate resource id or register");
        for (auto stage = 0u; stage < 2u; ++stage)
            if (uses[stage].sceneDepth[slot]) resource.stages |= 1u << stage;
        resource.kind = static_cast<ResourceKind>(entry.kind);
        if (depthRead && resource.kind != ResourceKind::SceneDepth)
            return reader.fail(at, "the kernels sample this slot as another kind");
        if (const auto* reference = named(generated, resource.id); reference != generated.end())
        {
            resource.output = generatedOutput(reference->outputId);
            resource.producer = reference->producerNodeId;
        }
        else
        {
            const auto* bound = named(paths, resource.id);
            if (bound != paths.end()) resource.path = in.string(bound->path);
            if (!identity(resource.path)) return reader.fail(where + ".resourceAssetPaths", "missing engine texture for " + resource.id);
            if (resource.path.rfind("builtin:", 0) == 0 && resource.path != "builtin:white" && resource.path != "builtin:sceneDepth")
                return reader.fail(where + ".resourceAssetPaths", "unknown builtin texture " + resource.path);
            if ((resource.path == "builtin:sceneDepth") != (resource.kind == ResourceKind::SceneDepth))
                return reader.fail(where + ".resourceAssetPaths", "only a SceneDepth slot binds builtin:sceneDepth");
        }
        switch (resource.kind)
        {
        case ResourceKind::SceneDepth:
            if (resource.producer) return reader.fail(at, "a Scene Depth slot is not generated");
            break;
        case ResourceKind::Texture2D:
            // A texture slot bound to the program but sampled by no instruction (sprites sample through materials).
            if (resource.stages != 0) return reader.fail(at, "no instruction samples a Texture2D slot");
            break;
        }
    }
    for (const auto& item : generated)
        if (!resourceIds.count(in.text(item.id))) return reader.fail(where + ".generatedResources", "undeclared generated resource " + in.string(item.id));
    // Renderer bindings, in RenderSprite flow order.
    if (renderers.size() != renderSteps.size())
        return reader.fail(where + ".rendererBindings", "every RenderSprite step needs exactly one renderer binding");
    out.renderers.resize(renderers.size());
    for (auto index = std::size_t{}; index < renderers.size(); ++index)
    {
        auto binding = Renderer{};
        if (!renderer(in, renderers[index], path(where + ".rendererBindings", index), out.particleLayout, binding)) return false;
        const auto step = std::find(renderSteps.begin(), renderSteps.end(), binding.flowId);
        if (step == renderSteps.end() || !out.renderers[static_cast<std::size_t>(step - renderSteps.begin())].flowId.empty())
            return reader.fail(path(where + ".rendererBindings", index), "the binding names no RenderSprite step, or one already bound");
        out.renderers[static_cast<std::size_t>(step - renderSteps.begin())] = std::move(binding);
    }
    // Last, so that a value that is wrong in itself is named. An older package has the hash of the program's text here.
    if (contentHash(in, record, metadata) != out.contentHash)
        return reader.fail(meta + ".contentHash", "an older version wrote this program, or the file is damaged: export the effect again", Result::UnsupportedBinary);
    return topologyDraws(in, record, where + ".topologyDraws", out.capacity, out.particleLayout, out.topologyDraws) &&
        fieldSource(in, record.fieldSource, where + ".fieldSource", out.fieldSource) &&
        particleFields(in, record, where + ".particleFields", out.particleLayout, out.particleFields) &&
        pointSetPublishes(in, record, where + ".pointSetPublishes", out.capacity, out.topologyDraws, out.pointSetPublishes) &&
        constraintLinks(reader, where, out) && recordsEvents(reader, where, out) &&
        eventSpawn(in, record, where + ".eventSpawn", out);
}

} // namespace liberafx::gpu_payload::detail
