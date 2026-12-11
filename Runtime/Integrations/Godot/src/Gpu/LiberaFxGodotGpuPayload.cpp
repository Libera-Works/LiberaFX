// A package scope's GPU payload (#139): Core reads and validates the GPU JSON (liberafx/gpu/LbGpuPayload.h); this
// file turns the result into the adapter's emitter, fluid and draw binding configs and applies what is Godot's own:
// one renderer per GPU program, texture lookups in the player's bindings, project render target slots, the Render
// View fallback and the emitter seed.
#include "LiberaFxGodotGpuInternal.h"
#include "LiberaFxGodotRenderTargetSlots.h"
#include "liberafx/gpu/LbGpuPayload.h"

#include <godot_cpp/classes/json.hpp>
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
    out = render_targets::Target{};
    out.order = static_cast<std::int32_t>(in.order);
    if (in.kind != draw::TargetKind::RenderTexture) return Result::Ok;
    out.renderTexture = true;
    out.slot = in.slot;
    out.blend = static_cast<std::int8_t>(static_cast<int>(in.blend) - 1); // Slot -1, Add 0, Max 1, Alpha 2, Multiply 3
    out.layer = layer;
    if (!render_targets::slotDefined(out.slot))
    {
        UtilityFunctions::push_error(String("LiberaFX: this project has no render target slot '") + out.slot.c_str() +
            "' (LiberaRenderTargets.set_slot_definitions or the plugin's RenderTargets.json): define it as in the editor's project settings.");
        return fail(error, "Invalid GPU renderer target");
    }
    return Result::Ok;
}

auto sortKey(const draw::Target& in, const String& view) -> draw_order::Key
{
    auto key = draw_order::Key{};
    key.framebuffer = in.kind == draw::TargetKind::Framebuffer;
    key.order = static_cast<std::int32_t>(in.order);
    key.group = static_cast<std::int32_t>(in.group);
    key.priority = in.globalOrder;
    draw_order::inView(key, view);
    return key;
}

auto box(const std::optional<draw::Bounds>& in, const String& view) -> bounds::Box
{
    auto out = bounds::Box{};
    out.view = view;
    if (!in) return out;
    out.camera = in->mode == draw::BoundsMode::Camera;
    out.fixed = in->mode != draw::BoundsMode::Auto;
    out.padding = in->padding;
    out.center = in->center;
    out.extent = in->extent;
    // A fixed box needs a size on every axis; a flat one draws with the engine's own bounds.
    out.present = !out.fixed || std::all_of(out.extent.begin(), out.extent.end(), [](double half) { return half > 0; });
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
    if (!in.tags.empty()) out.grid = in.grid;
    return out;
}

auto topologyDraw(const payload::TopologyDraw& in, const Textures& textures, const String& view, GpuTopologyDraw& out,
    String& error) -> Result
{
    out = GpuTopologyDraw{};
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
    out.maxAge = in.maxAge;
    out.maxSegment = in.maxSegment;
    out.tailWidth = in.tailWidth;
    out.tailAlpha = in.tailAlpha;
    out.minDistance = in.minDistance;
    out.width = in.width;
    out.sizeScale = in.sizeScale;
    out.uvMode = in.uvMode;
    out.uv = in.uv;
    out.center = in.center;
    out.up = in.up;
    out.tint = in.tint;
    out.cameraFacing = in.cameraFacing;
    out.crossRibbon = in.crossRibbon;
    out.additive = in.additive;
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
    }
    if (in.drawMatrix)
    {
        std::copy(in.drawMatrix->begin(), in.drawMatrix->end(), out.drawRows.begin());
        out.hasDrawRows = true;
    }
    // Under a Render Texture target it draws through the slot's layer view (#132).
    if (const auto read = target(in.target, true, out.target, error); read != Result::Ok) return read;
    out.sort = sortKey(in.target, view);
    out.bounds = box(in.bounds, view);
    if (in.texture != "builtin:white")
    {
        out.texture = lookup(textures, in.texture);
        if (out.texture.is_null())
            return fail(error, "Missing GPU topology Texture2D binding for " + String::utf8(in.texture.c_str()), Result::InvalidArgument);
    }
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
    out.capacity = program.capacity;
    out.customFloatStride = program.customFloatStride;
    out.spawnRate = program.spawnRate.value_or(-1.0);
    out.dynamicSpawnRate = program.dynamicSpawnRate;
    out.spawnRateNode = program.spawnRateSource;
    out.spawnRateComponent = program.spawnRateComponent;
    out.seed = word(program.nodeId.data()) ^ word(program.nodeId.data() + 4) ^ word(program.nodeId.data() + 8) ^
        word(program.nodeId.data() + 12);
    for (auto stage = 0u; stage < 2u; ++stage)
    {
        out.kernels[stage].id = String::utf8(program.kernels[stage].id.c_str());
        out.kernels[stage].packet = bytes(program.kernels[stage].packet);
    }
    if (program.constraints)
    {
        const auto& c = *program.constraints;
        out.constraints = GpuConstraintConfig{true, c.pattern, c.strand, c.width, c.bend, c.iterations, c.substeps, c.compliance,
            c.bendCompliance, c.damping, c.breakStretch, c.idOffset, c.prevOffset, c.restOffset, c.invMassOffset};
    }
    out.model = renderer.kind == payload::RendererKind::Model;
    out.metaball = renderer.kind == payload::RendererKind::Metaball;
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
            if (texture.is_null())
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
    if (const auto read = target(renderer.target, out.model || out.metaball || renderer.material == "builtin:engine-material",
            out.target, error); read != Result::Ok)
        return read;
    out.sort = sortKey(renderer.target, view);
    out.bounds = box(renderer.bounds, view);
    out.sizeScale = static_cast<float>(renderer.sizeScale);
    out.additive = renderer.blend == draw::Blend::Additive;
    out.metaballIsoLevel = static_cast<float>(renderer.metaball.isoLevel);
    out.metaballVoxelSize = static_cast<float>(renderer.metaball.voxelSize);
    out.metaballMaxGridResolution = static_cast<std::int32_t>(renderer.metaball.maxGridResolution);
    out.renderPacket = bytes(renderer.renderGraph.packet);
    out.renderStride = renderer.renderGraph.stride;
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
    // The binding object for the sprite material and model resolvers shared with the CPU renderers (engine materials,
    // textures and Material pin inputs are Godot resources).
    const auto parsed = JSON::parse_string(String::utf8(renderer.json.data(), static_cast<std::int64_t>(renderer.json.size())));
    if (parsed.get_type() != Variant::DICTIONARY) return fail(error, "Invalid GPU renderer binding");
    const auto binding = Dictionary(parsed);
    if (renderer.proceduralMaterial) out.proceduralMaterial = String(binding.get("proceduralMaterial", String{})).utf8().get_data();
    if (out.model)
    {
        out.modelPayload = Dictionary(binding.get("model", Dictionary{}));
    }
    else
    {
        out.spritePayload = binding;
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
        if (const auto read = topologyDraw(draw, textures, view, out.topologyDraws.back(), error); read != Result::Ok) return read;
    }
    out.fieldSource = fieldSource(program.fieldSource);
    for (const auto& row : program.particleFields)
        out.particleFields.push_back({row.field, row.boxMin, row.cell, row.dims, row.channel, row.customOffset, row.customWidth});
    return Result::Ok;
}

auto outputName(payload::GeneratedOutput output) -> String
{
    return output == payload::GeneratedOutput::Dye ? "DyeOutput" : output == payload::GeneratedOutput::Field ? "FieldOutput"
        : "ColorOutput";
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
    if (const auto read = payload::readGpuPayload(json, scope, &failure); read != Result::Ok)
        return fail(error, String::utf8(failure.message.c_str()), read);
    // #128: the scope's Render View; a name Godot cannot use draws into Game (logged once).
    auto viewConfig = Dictionary{};
    viewConfig["renderView"] = String::utf8(scope.renderView.c_str());
    const auto view = draw_order::readRenderView(viewConfig);
    for (const auto& program : scope.programs)
    {
        out.emitters.emplace_back();
        if (const auto read = emitter(program, textures, view, out.emitters.back(), error); read != Result::Ok)
        {
            error = "GPU emitter " + String::utf8(program.programId.c_str()) + ": " + error;
            return read;
        }
    }
    for (const auto& fluid : scope.fluids2D)
    {
        auto program = Fluid2DProgram{};
        program.nodeId = fluid.nodeId;
        program.settings = fluid.settings;
        program.sizeScale = static_cast<float>(fluid.sizeScale);
        program.automaticPlane = fluid.automaticPlane;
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
        texture.outputId = outputName(binding.output);
        texture.mainTexture = binding.mainTexture;
        out.drawBindings.push_back(std::move(texture));
    }
    if (!scope.ancestorProducers.empty()) out.parentScopes = scope.parentScopes;
    return Result::Ok;
}

} // namespace liberafx::godot_adapter::gpu_detail
