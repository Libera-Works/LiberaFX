// A package scope's GPU payload (#139): Core reads and validates the GPU JSON (liberafx/engine/Gpu/LbGpuPayload.h); this
// file turns the result into the adapter's emitter, fluid and draw binding configs and applies what is Godot's own:
// one renderer per GPU program, texture lookups in the player's bindings, project render target slots, the Render
// View fallback and the emitter seed. Sprite materials and models stay Core's types for the player's resolvers.
#include "LiberaFxGodotGpuInternal.h"
#include "LiberaFxGodotProjectShader.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"

#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <string>

namespace liberafx::godot_adapter::gpu_detail {

namespace {

using namespace godot;
namespace payload = liberafx::gpu_payload;

auto lookup(const Textures& textures, const std::string& path) -> Ref<Texture2D>
{
    const auto binding = textures.find(path);
    return binding == textures.end() ? Ref<Texture2D>{} : binding->second;
}

auto matrix(const payload::MatrixRows& rows) -> MatrixRows
{
    auto out = MatrixRows{};
    std::copy(rows.begin(), rows.end(), out.begin());
    return out;
}

// A Core target as Godot's: the project must define a Render Texture slot (post-process.md §2.1).
auto target(const draw::Target& in, bool layer, render_targets::Target& out, String& error) -> Result
{
    return render_targets::fromCore(in, layer, out) ? Result::Ok : fail(error, "Invalid GPU renderer target");
}

// A GPU renderer's bounds; absent: the engine's own bounds.
auto box(const std::optional<draw::Bounds>& in, const String& view) -> bounds::Box
{
    if (in) return bounds::fromCore(*in, view);
    auto out = bounds::Box{};
    out.view = view;
    return out;
}

auto bytes(const std::vector<std::uint8_t>& in) -> PackedByteArray
{
    auto out = PackedByteArray{};
    out.resize(static_cast<std::int64_t>(in.size()));
    if (!in.empty()) std::copy(in.begin(), in.end(), out.ptrw());
    return out;
}

auto fieldSource(const std::optional<payload::FieldSource>& in) -> GpuFieldSourceConfig
{
    auto out = GpuFieldSourceConfig{};
    if (!in) return out;
    out.tags = in->tags;
    out.cell = static_cast<float>(in->cell);
    return out;
}

auto fluidField(const payload::FluidField& in) -> FluidFieldConfig
{
    auto out = FluidFieldConfig{};
    out.tags = in.tags;
    if (!in.tags.empty()) {
        out.grid = in.grid;
        out.gpuGrid = in.gpuGrid;
    }
    return out;
}

auto topologyDraw(const payload::TopologyDraw& in, std::uint32_t capacity, const String& view, GpuTopologyDraw& out,
    String& error) -> Result
{
    out = GpuTopologyDraw{};
    out.nodeId = in.nodeId;
    out.rule = static_cast<std::uint32_t>(in.rule);
    out.trailPoints = in.trailPoints;
    out.radius = in.radius;
    out.maxDistance = in.maxDistance;
    out.blendWeight = in.blendWeight;
    out.filterLength = in.filterLength;
    out.maxNeighbors = in.maxNeighbors;
    out.metric = in.metric;
    out.falloff = in.falloff;
    out.aggregate = in.aggregate;
    out.passes = in.passes;
    out.includeSelf = in.includeSelf;
    out.subdivisions = in.subdivisions;
    out.curve = in.curve;
    out.maxAge = in.maxAge;
    out.maxSegment = in.maxSegment;
    out.tailWidth = in.tailWidth;
    out.tailAlpha = in.tailAlpha;
    out.minDistance = in.minDistance;
    out.maxLength = in.maxLength;
    out.width = in.width;
    out.sizeScale = in.sizeScale;
    out.uvMode = in.uvMode;
    out.uv = in.uv;
    out.center = in.center;
    out.up = in.up;
    out.tint = in.tint;
    out.cameraFacing = in.cameraFacing;
    out.crossRibbon = in.crossRibbon;
    out.loop = in.loop;
    out.viewDependent = in.viewDependent; // #285
    out.publishOnly = in.publishOnly;
    out.links = in.links;
    if (in.custom)
    {
        out.customPacket = bytes(in.custom->packet);
        out.customStride = in.custom->stride;
        out.customLinkTo = in.custom->linkTo;
        out.customWidth = in.custom->width;
        out.customColor = in.custom->color;
        out.customRegisters = in.custom->registers;
        out.customWrap = in.custom->wrap;
        out.customInputs = in.custom->inputs;
    }
    if (in.renderGraph)
    {
        out.renderPacket = bytes(in.renderGraph->packet);
        out.renderRegisters = in.renderGraph->registers;
        out.renderStride = in.renderGraph->stride;
    }
    if (in.drawMatrix)
    {
        std::copy(in.drawMatrix->begin(), in.drawMatrix->end(), out.drawRows.begin());
        out.hasDrawRows = true;
    }
    out.direct = in.direct;
    // Under a Render Texture target it draws through the slot's layer view (#132).
    if (const auto read = target(in.target, true, out.target, error); read != Result::Ok) return read;
    out.sort = draw_order::fromCore(in.target, view);
    out.bounds = box(in.bounds, view);
    // #181: the Material pin; the player resolves an Engine Material with the other renderers' (PackageGpuRenderer::create).
    out.materialSource = sprites::materialSource(in);
    out.valueRows = in.valueRows; // #341
    out.surfaceVertices = in.surface() ? in.surfaceVertices(capacity) : 0u;
    return Result::Ok;
}

auto emitter(const payload::Program& program, const Textures& textures, const String& view, EmitterConfig& out, String& error)
    -> Result
{
    // Godot runs one renderer per GPU program (Spawn, Update, RenderSprite).
    if (program.renderers.size() != 1)
        return fail(error, "Godot GPU requires one Spawn, Update and RenderSprite per GPU program", Result::UnsupportedBinary);
    const auto& renderer = program.renderers[0];
    out.nodeId = program.nodeId;
    out.rendererId = renderer.flowId;
    out.batchFallback = static_cast<std::uint8_t>(liberafx::gpu_batch::programFallback(program)); // #274
    out.capacity = program.capacity;
    out.customFloatStride = program.customFloatStride;
    out.spawnRate = program.spawnRate.value_or(-1.0);
    out.dynamicSpawnRate = program.dynamicSpawnRate;
    out.spawnRateNode = program.spawnRateSource;
    out.spawnRateComponent = program.spawnRateComponent;
    // #213: the instance seed (EmitterSeed) arrives with the scope: the root's from the host, a spawn's in its event.
    out.seed = 0;
    for (auto stage = 0u; stage < 2u; ++stage)
    {
        out.kernels[stage].id = String::utf8(program.kernels[stage].id.c_str());
        out.kernels[stage].packet = bytes(program.kernels[stage].packet);
    }
    if (program.constraints)
    {
        const auto& c = *program.constraints;
        out.constraints = GpuConstraintConfig{true, c.iterations, c.substeps, c.compliance, c.bendCompliance, c.damping,
            c.breakStretch, c.idOffset, c.prevOffset, c.restOffset, c.invMassOffset, c.linkOffset, c.restScaleOffset,
            c.tensionOffset, c.collideRadius, c.collideFriction, {c.shapes.begin(), c.shapes.begin() + c.shapeCount * 8}};
    }
    if (renderer.kind != payload::RendererKind::Sprite && renderer.kind != payload::RendererKind::Model &&
        renderer.kind != payload::RendererKind::Metaball && renderer.kind != payload::RendererKind::Decal)
        return fail(error, "Unknown GPU renderer kind " + String::num_int64(static_cast<std::int64_t>(renderer.kind)),
            Result::UnsupportedBinary); // #302: never drawn as another kind
    out.model = renderer.kind == payload::RendererKind::Model;
    out.metaball = renderer.kind == payload::RendererKind::Metaball;
    out.decal = renderer.kind == payload::RendererKind::Decal;
    out.decalMaxAngle = renderer.decal.maxAngle;
    for (const auto& resource : program.resources)
    {
        const auto slot = resource.slot;
        switch (resource.kind)
        {
        case payload::ResourceKind::SceneDepth:
            out.sceneDepthSlots[slot] = true;
            break;
        case payload::ResourceKind::Field2D:
            out.fieldSlots[slot] = true;
            out.fieldVolumes[slot] = resource.field->volume;
            out.fieldEncodings[slot] = resource.field->encoding;
            out.fieldComponents[slot] = resource.field->components;
            out.fieldProducers[slot] = *resource.producer;
            break;
        case payload::ResourceKind::FlowMap2D:
        {
            const auto texture = lookup(textures, resource.path);
            if (texture.is_null() && !withoutPicture()) // #390
                return fail(error, "Missing GPU Texture2D binding for " + String::utf8(resource.path.c_str()), Result::InvalidArgument);
            if (resource.stages != 0) out.flowTextures[slot] = texture;
            break;
        }
        case payload::ResourceKind::Texture2D:
            // A sprite's generated texture slot (a fluid output declared on the program): bound but never drawn,
            // because a sprite samples textures through its material only. Godot binds no other texture slots.
            if (!resource.producer || out.model)
                return fail(error, "Godot GPU binds generated sprite texture slots only", Result::UnsupportedBinary);
            break;
        }
    }
    if (const auto read = target(renderer.target, out.model || out.metaball || out.decal || renderer.material == "builtin:engine-material",
            out.target, error); read != Result::Ok)
        return read;
    out.sort = draw_order::fromCore(renderer.target, view);
    out.bounds = box(renderer.bounds, view);
    out.sizeScale = static_cast<float>(renderer.sizeScale);
    out.metaballIsoLevel = static_cast<float>(renderer.metaball.isoLevel);
    out.metaballVoxelSize = static_cast<float>(renderer.metaball.voxelSize);
    out.metaballMaxGridResolution = static_cast<std::int32_t>(renderer.metaball.maxGridResolution);
    out.renderPacket = bytes(renderer.renderGraph.packet);
    out.renderStride = renderer.renderGraph.stride;
    out.viewDependent = renderer.viewDependent; // #285
    out.materialParameters = renderer.materialParameters; // #300
    if (const auto known = material_parameters::check(out.materialParameters, error); known != Result::Ok) return known;
    for (auto lane = 0u; lane < out.renderSlots.size(); ++lane)
        out.renderSlots[lane] = static_cast<std::uint32_t>(std::max(renderer.renderGraph.slots[lane], 0));
    for (auto lane = 0u; lane < out.modelSlots.size(); ++lane)
        out.modelSlots[lane] = static_cast<std::uint32_t>(std::max(renderer.renderGraph.slots[lane], 0));
    if (renderer.spriteAnimation)
    {
        const auto& animation = *renderer.spriteAnimation;
        if (out.spriteAnimation.configure(animation.values.data(), animation.values.size(), animation.partCount) != Result::Ok)
            return fail(error, "Invalid GPU Sprite editor animation");
        out.hasSpriteAnimation = true;
    }
    // The sprite material and model resolvers shared with the CPU renderers (engine materials, textures and Material
    // pin inputs are Godot resources).
    if (renderer.proceduralMaterial) out.proceduralMaterial = sprites::idText(*renderer.proceduralMaterial);
    out.sortMode = static_cast<std::uint32_t>(renderer.sortMode); // #168
    out.sortMethod = static_cast<std::uint32_t>(renderer.sortMethod); // #226
    out.sortResolution = renderer.sortResolution;
    if (out.model)
    {
        if (!renderer.model) return fail(error, "Invalid GPU model renderer binding");
        out.modelSource = *renderer.model;
        if (renderer.proceduralModel) out.proceduralModel = sprites::idText(*renderer.proceduralModel);
    }
    else
    {
        out.spriteSource = sprites::materialSource(renderer);
        out.spriteSource.soft = renderer.soft; // #219
        out.frameBlend = renderer.frameBlend;
    }
    if (program.drawMatrix)
    {
        out.hasMatrix = true;
        out.matrixRows = matrix(*program.drawMatrix);
    }
    if (program.emitterMatrix)
    {
        out.hasEmitterMatrix = true;
        out.emitterRows = matrix(*program.emitterMatrix);
    }
    if (program.discontinuity)
    {
        out.hasDiscontinuity = true;
        std::copy(program.discontinuity->begin(), program.discontinuity->end(), out.discontinuityRows.begin());
    }
    if (program.burstTrigger)
    {
        out.hasBurstTrigger = true;
        out.burstCountNode = program.burstTrigger->countNode;
        out.burstValueNode = program.burstTrigger->valueNode;
    }
    for (const auto& draw : program.topologyDraws)
    {
        out.topologyDraws.emplace_back();
        if (const auto read = topologyDraw(draw, program.capacity, view, out.topologyDraws.back(), error); read != Result::Ok) return read;
    }
    out.fieldSource = fieldSource(program.fieldSource);
    for (const auto& row : program.particleFields)
        out.particleFields.push_back({row.field, row.boxMin, row.cell, row.dims, row.channel, row.customOffset, row.customWidth});
    for (const auto& publish : program.pointSetPublishes) // #140
        out.pointSetPublishes.push_back({publish.set, publish.topology, publish.points, publish.primitives, publish.slots,
            publish.regionWords, publish.scratchWords, publish.events});
    if (program.eventSpawn) // #212
    {
        out.eventSpawnSet = program.eventSpawn->set;
        out.eventSpawnPerEvent = program.eventSpawn->perEvent;
    }
    return Result::Ok;
}

} // namespace

auto readGpuScope(const Bytes& containers, const Bytes& manifest, const Bytes& renderConfig, const Textures& textures,
    GpuScopeConfig& out, String& error) -> Result
{
    out = GpuScopeConfig{};
    auto scope = payload::ScopePayload{};
    auto failure = draw::DescribeError{};
    const auto json = payload::ScopeJson{containers.data(), containers.size(), manifest.data(), manifest.size(),
        renderConfig.data(), renderConfig.size()};
    project_shader::current(); // #326: the project's operators are known before a package names them
    if (const auto read = payload::readGpuPayload(json, scope, &failure); read != Result::Ok)
        return fail(error, String::utf8(failure.message.c_str()), read);
    // #128: the scope's Render View; a name Godot cannot use draws into Game (logged once).
    const auto view = draw_order::renderView(scope.renderView);
    const auto levels = lod_views::share(scope.levels); // #146/#185
    for (const auto& program : scope.programs)
    {
        out.nodePacks.insert(out.nodePacks.end(), program.nodePacks.begin(), program.nodePacks.end());
        out.emitters.emplace_back();
        if (const auto read = emitter(program, textures, view, out.emitters.back(), error); read != Result::Ok)
        {
            error = "GPU emitter " + String::utf8(program.programId.c_str()) + ": " + error;
            return read;
        }
        auto& configured = out.emitters.back();
        configured.sort.levels = {levels, program.renderers[0].target.levels};
        for (auto index = std::size_t{}; index < configured.topologyDraws.size() && index < program.topologyDraws.size(); ++index)
            configured.topologyDraws[index].sort.levels = {levels, program.topologyDraws[index].target.levels};
    }
    for (const auto& fluid : scope.fluids2D)
    {
        auto program = Fluid2DProgram{};
        program.nodeId = fluid.nodeId;
        program.settings = fluid.settings;
        program.sizeScale = static_cast<float>(fluid.sizeScale);
        program.automaticPlane = fluid.automaticPlane;
        if (!fluid.texture.empty())
        {
            program.texture = lookup(textures, fluid.texture);
            if (program.texture.is_null())
                return fail(error, "No Texture2D for the Flow Map texture " + String::utf8(fluid.texture.c_str()), Result::NotReady);
        }
        program.fluidField = fluidField(fluid.field);
        if (fluid.drawMatrix)
        {
            program.hasMatrix = true;
            program.matrixRows = matrix(*fluid.drawMatrix);
        }
        out.fluids.push_back(std::move(program));
    }
    for (const auto& fluid : scope.fluids3D)
    {
        auto program = Fluid3DProgram{};
        program.nodeId = fluid.nodeId;
        program.settings = fluid.settings;
        const auto source = fieldSource(fluid.fieldSource);
        program.fieldTags = source.tags;
        program.fieldCell = source.cell;
        program.fluidField = fluidField(fluid.field);
        for (const auto& item : fluid.surfaceEvents) // #399
            program.surfaceEvents.push_back({item.events, {item.publish.set, item.publish.topology, item.publish.points, item.publish.primitives,
                item.publish.slots, item.publish.regionWords, item.publish.scratchWords, item.publish.events}});
        if (fluid.drawMatrix)
        {
            program.hasMatrix = true;
            std::copy(fluid.drawMatrix->begin(), fluid.drawMatrix->end(), program.matrixRows.begin());
        }
        out.volumes.push_back(std::move(program));
    }
    for (const auto& binding : scope.generatedDrawBindings)
    {
        auto texture = GeneratedGpuDrawTexture{};
        texture.nodeId = binding.nodeId;
        texture.producerNodeId = binding.producer;
        texture.slot = binding.slot;
        texture.association = binding.association;
        texture.index = binding.index;
        texture.name = String::utf8(binding.name.c_str());
        texture.output = binding.output;
        texture.mainTexture = binding.mainTexture;
        out.drawBindings.push_back(std::move(texture));
    }
    if (!scope.ancestorProducers.empty()) out.parentScopes = scope.parentScopes;
    return Result::Ok;
}

} // namespace liberafx::godot_adapter::gpu_detail
