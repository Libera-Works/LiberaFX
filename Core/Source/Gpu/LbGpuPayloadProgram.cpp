// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): one GPU particle program's delivery: metadata, kernels and their
// packets, resources (FlowMap, Field, Scene Depth and generated slots), constraints and renderer bindings.
#include "../Renderer/LbDrawDescriptionDetail.h"
#include "LbGpuPayloadDetail.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace liberafx::gpu_payload::detail {

namespace gpu_payload_program_detail {

auto stageOf(std::string_view name) noexcept -> int
{
    return name == "Spawn" ? 0 : name == "Update" ? 1 : -1;
}

auto generatedOutput(std::string_view name) noexcept -> GeneratedOutput
{
    return name == "DyeOutput" ? GeneratedOutput::Dye : name == "ColorOutput" ? GeneratedOutput::Color
        : name == "FieldOutput" ? GeneratedOutput::Field : name == "VolumeOutput" ? GeneratedOutput::Volume
        : GeneratedOutput::None;
}

auto axis(std::string_view name, Axis& out) noexcept -> bool
{
    if (name == "X") out = Axis::X;
    else if (name == "Y") out = Axis::Y;
    else if (name == "Z") out = Axis::Z;
    else return false;
    return true;
}

template <std::size_t N>
auto indexOf(std::string_view value, const char* const (&names)[N], bool optional) noexcept -> int
{
    if (optional && value.empty()) return 0;
    for (auto index = 0u; index < N; ++index)
        if (value == names[index]) return static_cast<int>(index);
    return -1;
}

auto flowMap(Reader& reader, const json::Value& value, const std::string& where, FlowMap& out) -> bool
{
    if (!value.isObject()) return reader.fail(where, "a FlowMap2D slot needs its flowMap settings");
    // Fluid data reaches particles through Field2D slots; Flow Maps are static signed-normalized textures.
    if (value.has("encoding") && value["encoding"].string() != "SignedNormalized")
        return reader.fail(where + ".encoding", "unknown flow map encoding");
    if (value.has("coordinates") && value["coordinates"].string() != "WorldBounds")
        return reader.fail(where + ".coordinates", "unknown flow map coordinate mode");
    if (!axis(value["axisU"].string(), out.axisU) || !axis(value["axisV"].string(), out.axisV) || out.axisU == out.axisV)
        return reader.fail(where, "axisU and axisV must be two different axes of X, Y and Z");
    if (!reader.finite(value["worldMinimumU"], out.worldMinimumU) || !reader.finite(value["worldMaximumU"], out.worldMaximumU) ||
        !reader.finite(value["worldMinimumV"], out.worldMinimumV) || !reader.finite(value["worldMaximumV"], out.worldMaximumV) ||
        !(static_cast<float>(out.worldMinimumU) < static_cast<float>(out.worldMaximumU)) ||
        !(static_cast<float>(out.worldMinimumV) < static_cast<float>(out.worldMaximumV)))
        return reader.fail(where, "world bounds must be finite with minimum below maximum");
    return true;
}

auto fieldContract(Reader& reader, const json::Value& value, const std::string& where, FieldContract& out) -> bool
{
    const auto& provider = value["provider"];
    if (!value.isObject() || !provider.isObject() || provider["outputId"].string().empty())
        return reader.fail(where, "a Field2D slot needs a field contract with a provider");
    static const char* const semantics[] = {"Custom", "Velocity", "Density", "Temperature", "Distance", "Direction", "Tangent", "Influence"};
    static const char* const types[] = {"Scalar", "Vector2", "Vector3", "Vector4"};
    static const char* const units[] = {"None", "Normalized", "Metres", "MetresPerSecond", "Kelvin"};
    static const char* const samplings[] = {"Linear", "Nearest"};
    static const char* const policies[] = {"Clamp", "Zero", "Default"};
    const auto semantic = indexOf(value["semantic"].string(), semantics, false);
    const auto type = indexOf(value["valueType"].string(), types, false);
    const auto unit = indexOf(value["unit"].string(), units, false);
    const auto sampling = indexOf(value["sampling"].string(), samplings, !value.has("sampling"));
    const auto policy = indexOf(value["outOfBounds"].string(), policies, !value.has("outOfBounds"));
    // Fluid 3D volume outputs (VolumeVelocity / VolumeDensity / VolumeTemperature) read the Published grid.
    out.providerOutput = std::string(provider["outputId"].string());
    out.volume = out.providerOutput.rfind("Volume", 0) == 0;
    const auto output = out.volume ? out.providerOutput.substr(6) : out.providerOutput;
    const auto channel = output == "Velocity" ? 0 : output == "Density" ? 2 : output == "Temperature" ? 3 : -1;
    if (semantic < 0 || type < 0 || unit < 0 || sampling < 0 || policy < 0 || channel < 0)
        return reader.fail(where, "unknown field semantic, type, unit, sampling, policy or provider output");
    if (value["backend"].string() != "Gpu" || (value.has("time") && value["time"].string() != "CurrentFrame"))
        return reader.fail(where, "GPU particles read current-frame GPU fields only");
    auto& descriptor = out.descriptor;
    descriptor.semantic = static_cast<field::Semantic>(semantic);
    descriptor.valueType = static_cast<field::ValueType>(type + 1);
    descriptor.unit = static_cast<field::Unit>(unit);
    descriptor.sampling = static_cast<field::Sampling>(sampling);
    descriptor.outOfBounds = static_cast<field::OutOfBounds>(policy);
    out.components = static_cast<std::uint32_t>(field::components(descriptor.valueType));
    const auto& defaults = value["defaultValue"];
    if (!defaults.isNull())
    {
        if (!defaults.isArray() || defaults.size() > 4) return reader.fail(where + ".defaultValue", "at most 4 numbers");
        for (auto lane = 0u; lane < defaults.size(); ++lane)
            if (!reader.finite(defaults.at(lane), descriptor.defaultValue[lane]))
                return reader.fail(where + ".defaultValue", "values must be finite");
    }
    if (!field::validDescriptor(descriptor) ||
        (channel == 0 ? (out.volume ? out.components != 3 : out.components != 2 && out.components != 3) : out.components != 1))
        return reader.fail(where, "field contract and provider output disagree");
    out.channel = static_cast<std::uint32_t>(channel);
    out.encoding = static_cast<std::uint32_t>(channel) | static_cast<std::uint32_t>(policy) << 4 |
        static_cast<std::uint32_t>(sampling) << 8 | (out.volume ? 1u << 9 : 0u);
    return true;
}

auto constraints(Reader& reader, const json::Value& metadata, const std::string& where, std::uint32_t customStride,
    std::optional<Constraints>& out) -> bool
{
    out.reset();
    const auto& values = metadata["constraints"];
    if (values.isNull()) return true;
    if (!values.isObject()) return reader.fail(where, "expected an object");
    auto c = Constraints{};
    const auto whole = [&](const char* name, double minimum, double maximum, std::uint32_t& value) {
        const auto& item = values[name];
        if (!item.isNumber()) return false;
        const auto number = item.number();
        if (!std::isfinite(number) || number < minimum || number > maximum || number != std::floor(number)) return false;
        value = static_cast<std::uint32_t>(number);
        return true;
    };
    const auto real = [&](const char* name, double minimum, double maximum, float& value) {
        auto number = 0.0;
        if (!reader.finite(values[name], number) || number < minimum || number > maximum) return false;
        value = static_cast<float>(number);
        return true;
    };
    const auto stride = static_cast<double>(customStride);
    constexpr auto maxFloat = static_cast<double>(std::numeric_limits<float>::max());
    const auto optional = [&](const char* name, std::uint32_t& value) {
        const auto& item = values[name];
        if (item.isNumber() && item.number() == -1) {
            value = kLbNoConstraintOffset;
            return true;
        }
        return whole(name, 0, stride - 1, value);
    };
    const auto& shapes = values["shapes"];
    auto shapesOk = shapes.isArray() && shapes.size() * 8 <= c.shapes.size();
    c.shapeCount = shapesOk ? static_cast<std::uint32_t>(shapes.size()) : 0u;
    for (auto index = 0u; shapesOk && index < c.shapeCount; ++index) {
        const auto& shape = shapes.at(index);
        shapesOk = shape.isArray() && shape.size() == 8;
        for (auto lane = 0u; shapesOk && lane < 8; ++lane) {
            auto number = 0.0;
            shapesOk = reader.finite(shape.at(lane), number) && std::abs(number) <= maxFloat;
            if (shapesOk) c.shapes[index * 8 + lane] = static_cast<float>(number);
        }
        const auto kind = c.shapes[index * 8 + 3];
        shapesOk = shapesOk && (kind == 0 || kind == 1 || kind == 2 || kind == 5 || kind == 6);
    }
    if (!values["stretchTopology"].isString() || !values["bendTopology"].isString() || !shapesOk ||
        !real("collideRadius", 0, maxFloat, c.collideRadius) || !real("collideFriction", 0, 1, c.collideFriction) ||
        !whole("iterations", 1, 32, c.iterations) || !whole("substeps", 1, 8, c.substeps) ||
        !real("compliance", 0, maxFloat, c.compliance) || !real("bendCompliance", 0, maxFloat, c.bendCompliance) ||
        !real("damping", 0, 1, c.damping) || !real("breakStretch", 0, maxFloat, c.breakStretch) ||
        (c.breakStretch != 0 && c.breakStretch <= 1) || !whole("idOffset", 0, stride - 1, c.idOffset) ||
        !whole("prevOffset", 0, stride - 3, c.prevOffset) || !whole("linkOffset", 0, stride - 8, c.linkOffset) ||
        !whole("restOffset", 0, stride - 8, c.restOffset) || !whole("invMassOffset", 0, stride - 1, c.invMassOffset) ||
        !optional("restScaleOffset", c.restScaleOffset) || !optional("tensionOffset", c.tensionOffset) ||
        !whole("scratchFloat4PerParticle", 5, 5, c.scratchFloat4PerParticle) ||
        !whole("linkWordsPerParticle", 9, 9, c.linkWordsPerParticle))
        return reader.fail(where, "link topology names, 1-32 iterations, 1-8 substeps, damping 0-1, break stretch 0 or above 1, at "
            "most 8 shapes, collide radius 0 or more, collide friction 0-1, and solver words inside the custom attributes");
    out = c;
    return true;
}

// #193: a program with a Constraint Solver has Stretch link topologies (and Bend ones when it names a Bend topology);
// link topologies belong to a program with constraints only, and none of them is also a Point Set publish.
auto constraintLinks(Reader& reader, const std::string& where, const Program& program) -> bool
{
    auto stretch = false, bend = false;
    for (const auto& draw : program.topologyDraws)
    {
        stretch = stretch || draw.links == 1;
        bend = bend || draw.links == 2;
        // Built only for the solver: never drawn, no Filter and no Loop (links are the rule's pairs, recorded before
        // the Filter cuts strips); Trail and Radial join no pairs.
        if (draw.links != 0 && (!draw.publishOnly || draw.loop || draw.filterLength != 0 || draw.rule == TopologyRule::Trail ||
                draw.rule == TopologyRule::Radial))
            return reader.fail(where + ".topologyDraws", "a link topology is publish-only, without Loop or Filter, and not a Trail or Radial");
    }
    for (const auto& publish : program.pointSetPublishes)
        if (publish.events == gpu_point_set::kLbEventLinks && (!program.constraints || !(program.constraints->breakStretch > 0)))
            return reader.fail(where + ".pointSetPublishes", "broken links need constraints with a breakStretch");
    if (!program.constraints) return stretch || bend ? reader.fail(where + ".topologyDraws", "link topologies need constraints") : true;
    if (!stretch) return reader.fail(where + ".topologyDraws", "the constraint solver needs a Stretch link topology");
    for (const auto& publish : program.pointSetPublishes)
        if (publish.topology != kLbNoTopologyDraw && program.topologyDraws[publish.topology].links != 0)
            return reader.fail(where + ".pointSetPublishes", "a link topology is not a Point Set");
    (void)bend; // Bend links are optional
    return true;
}

auto spriteAnimation(Reader& reader, const json::Value& value, const std::string& where,
    std::optional<draw::SpriteAnimation>& out) -> bool
{
    out.reset();
    if (value.isNull()) return true;
    auto version = std::int64_t{}, parts = std::int64_t{};
    if (!value.isObject() || !reader.whole(value["version"], 1, 1, version) || !reader.whole(value["partCount"], 0, 32, parts) ||
        !value["values"].isArray() || value["values"].size() > 1'200'000)
        return reader.fail(where, "needs version 1, partCount 0..32 and values");
    auto animation = draw::SpriteAnimation{1, static_cast<std::uint32_t>(parts), {}};
    animation.values.reserve(value["values"].size());
    for (const auto& item : value["values"].items())
    {
        animation.values.emplace_back();
        if (!reader.finite(item, animation.values.back())) return reader.fail(where, "values must be finite");
    }
    auto check = ParticleSpriteAnimation{};
    if (check.configure(animation.values.data(), animation.values.size(), animation.partCount) != Result::Ok)
        return reader.fail(where, "invalid sprite animation");
    if (!check.gpuCompatible()) return reader.fail(where, "sprite timing exceeds GPU float precision");
    out = std::move(animation);
    return true;
}

// customWords: the words of the program's named attributes, which the Render Graph may read (#127 Orientation, #225).
auto renderer(Reader& reader, const json::Value& item, const std::string& where, std::uint32_t customWords, Renderer& out) -> bool
{
    if (!item.isObject()) return reader.fail(where, "expected an object");
    out.flowId = std::string(item["flowId"].string());
    if (!token(out.flowId)) return reader.fail(where + ".flowId", "expected a flow id");
    const auto kind = item["renderer"].string();
    if (kind == "builtin:sprite") out.kind = RendererKind::Sprite;
    else if (kind == "builtin:model") out.kind = RendererKind::Model;
    else if (kind == "builtin:metaball") out.kind = RendererKind::Metaball;
    else if (kind == "builtin:decal") out.kind = RendererKind::Decal;
    else return reader.fail(where + ".renderer", "expected builtin:sprite, builtin:model, builtin:metaball or builtin:decal");
    out.material = std::string(item["material"].string());
    if (!item["material"].isString() || out.material.size() > kLbMaxIdentityBytes)
        return reader.fail(where + ".material", "expected a material");
    if (!reader.optionalId(item["proceduralMaterial"], where + ".proceduralMaterial", out.proceduralMaterial) ||
        !reader.optionalId(item["proceduralTexture"], where + ".proceduralTexture", out.proceduralTexture) ||
        !reader.resources(item, where, out.materials, out.textures, out.inputs))
        return false;
    // A sprite quad or a metaball surface draws with the built-in default, a procedural or an engine material; a model
    // draws with its own engine materials.
    if (out.kind == RendererKind::Decal)
    {
        // #175: a decal takes the engine's default decal or an Engine Material (a decal material), never a procedural one.
        if (out.proceduralMaterial || out.proceduralTexture ||
            !(out.material == "builtin:default-decal" || (out.material == "builtin:engine-material" && !out.materials.empty())))
            return reader.fail(where + ".material", "a decal renderer draws with builtin:default-decal or an engine material");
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
    if (item.has("sizeScale") && (!reader.finite(item["sizeScale"], out.sizeScale) || out.sizeScale <= 0 ||
            out.sizeScale > 10000 || static_cast<float>(out.sizeScale) <= 0))
        return reader.fail(where + ".sizeScale", "must be in (0, 10000]");
    if (item.has("frameBlend") && !item["frameBlend"].isBool()) return reader.fail(where + ".frameBlend", "must be a boolean");
    out.frameBlend = item["frameBlend"].boolean();
    const auto& soft = item["softParticles"];
    if (!soft.isNull())
    {
        // #219: only a sprite drawn with the built-in default material fades.
        if (!soft.isObject() || !reader.finite(soft["distance"], out.soft.distance) ||
            !reader.finite(soft["cameraFadeStart"], out.soft.fadeStart) ||
            !reader.finite(soft["cameraFadeLength"], out.soft.fadeLength) || !out.soft.valid())
            return reader.fail(where + ".softParticles",
                "needs distance 0..100, cameraFadeStart 0..10000 and cameraFadeLength 0..10000 (metres)");
        if (out.kind != RendererKind::Sprite ||
            out.material != "builtin:default-sprite-alpha")
            return reader.fail(where + ".softParticles", "only a sprite drawn with the built-in default material has softParticles");
    }
    if (item.has("sortMode"))
    {
        const auto text = std::string(item["sortMode"].string());
        if (!parseParticleSortMode(text.c_str(), out.sortMode) ||
            (out.sortMode != ParticleSortMode::None && (out.kind == RendererKind::Metaball || out.kind == RendererKind::Decal)))
            return reader.fail(where + ".sortMode", "must be none, viewDepth, distance, oldestFirst or youngestFirst (Sprite / Model)");
    }
    if (item.has("sortMethod"))
    {
        const auto method = std::string(item["sortMethod"].string());
        const auto resolution = item["sortResolution"].number();
        out.sortResolution = resolution >= 0 && resolution <= 4096 && resolution == static_cast<double>(static_cast<std::uint32_t>(resolution))
            ? static_cast<std::uint32_t>(resolution) : 0xffffffffu;
        if (!parseParticleSortMethod(method.c_str(), out.sortMethod) ||
            !validParticleSortSettings({out.sortMode, out.sortMethod, out.sortResolution}))
            return reader.fail(where + ".sortMethod", "must be exact, cells (sortResolution 2..8) or buckets (16..512), with sortMode viewDepth or distance (#226)");
    }
    if (const auto* problem = draw::detail::viewDependenceBits(item, false, out.viewDependent)) // #285
        return reader.fail(where + ".viewDependent", problem);
    if (!spriteAnimation(reader, item["spriteAnimation"], where + ".spriteAnimation", out.spriteAnimation) ||
        !renderProgram(reader, item["renderGraph"], where + ".renderGraph", out.kind, false, out.renderGraph, customWords) ||
        ((out.kind == RendererKind::Sprite || out.kind == RendererKind::Model) && !draw::detail::materialParameters(reader, item, where,
            out.kind == RendererKind::Sprite, out.renderGraph.stride, out.materialParameters)) ||
        !reader.target(item["target"], where, out.target) || !bounds(reader, item, where, out.bounds))
        return false;
    if (out.kind == RendererKind::Metaball)
    {
        // Every field required: the compiler always writes them.
        const auto& settings = item["metaball"];
        if (!settings.isObject() || !settings.has("isoLevel") || !settings.has("voxelSize") || !settings.has("maxGridResolution"))
            return reader.fail(where + ".metaball", "a metaball renderer needs isoLevel, voxelSize and maxGridResolution");
        if (!reader.metaball(settings, where + ".metaball", out.metaball)) return false;
    }
    if (out.kind == RendererKind::Decal)
    {
        const auto& settings = item["decal"];
        if (!settings.isObject() || !reader.finite(settings["maxAngle"], out.decal.maxAngle) || out.decal.maxAngle <= 0 ||
            out.decal.maxAngle > 180)
            return reader.fail(where + ".decal", "a decal renderer needs maxAngle in (0, 180]");
        if (out.target.kind != draw::TargetKind::Framebuffer || out.frameBlend || out.spriteAnimation)
            return reader.fail(where, "a decal renderer draws into the scene only, without sprite data");
    }
    if (out.kind == RendererKind::Model)
    {
        const auto& value = item["model"];
        const auto modelPath = where + ".model";
        if (!value.isObject()) return reader.fail(modelPath, "a model renderer needs its model");
        auto model = draw::Model{};
        model.assetPath = std::string(value["assetPath"].string());
        if (value.has("billboard") && !value["billboard"].isBool()) return reader.fail(modelPath, "billboard must be a boolean");
        model.billboard = value["billboard"].boolean();
        if (model.assetPath.size() > kLbMaxIdentityBytes ||
            !reader.resources(value, modelPath, model.materials, model.textures, model.inputs))
            return reader.fail(modelPath, "invalid model");
        out.model = std::move(model);
        // #181: a Procedural Model on the Model pin draws with a Procedural Material, an Engine Material on its one
        // slot (#380) or white; an Engine Model with its own (or its Engine Material's) slots.
        if (!reader.optionalId(item["proceduralModel"], where + ".proceduralModel", out.proceduralModel)) return false;
        if (out.proceduralModel && !out.model->assetPath.empty())
            return reader.fail(modelPath, "a Procedural Model has no model asset");
        if (out.proceduralModel && !out.model->materials.empty() &&
            (out.proceduralMaterial || out.model->materials.size() != 1 || out.model->materials[0].slot != 0))
            return reader.fail(modelPath, "a Procedural Model takes one material, on slot 0");
        if (!out.proceduralModel && (out.proceduralMaterial || out.model->assetPath.empty()))
            return reader.fail(modelPath, "an Engine Model needs its asset path and draws with engine materials");
    }
    out.json = text(item);
    return true;
}

} // namespace gpu_payload_program_detail
using namespace gpu_payload_program_detail;

auto program(Reader& reader, const json::Value& delivery, const std::string& where, Program& out) -> bool
{
    const auto& metadata = delivery["metadata"];
    const auto& paths = delivery["resourceAssetPaths"];
    const auto& generated = delivery["generatedResources"];
    const auto& packets = delivery["registerKernels"];
    const auto& renderers = delivery["rendererBindings"];
    const auto meta = path(where, "metadata");
    if (!metadata.isObject() || !paths.isObject() || !packets.isArray() || !renderers.isArray() ||
        !metadata["kernels"].isArray() || !metadata["flow"].isArray() || !metadata["resources"].isArray() ||
        (!generated.isNull() && !generated.isObject()))
        return reader.fail(where, "missing packaged LGPK delivery fields");
    // The one metadata and renderer bindings version (docs/design/format-versions.md).
    if (!metadata["version"].isNumber() || metadata["version"].number() != formatVersions::kLbGpuMetadata ||
        !delivery["rendererBindingsVersion"].isNumber() ||
        delivery["rendererBindingsVersion"].number() != formatVersions::kLbGpuRendererBindings)
        return reader.fail(where, "unsupported GPU metadata or renderer bindings version", Result::UnsupportedBinary);
    if (metadata["purpose"].string() != "SourceExport" || !metadata["runtimeExecuted"].isBool() ||
        metadata["runtimeExecuted"].boolean() || !metadata["particleStride"].isNumber() ||
        metadata["particleStride"].number() != gpu::kLbGpuParticleStrideBytes)
        return reader.fail(meta, "expected a SourceExport program with the 80-byte particle", Result::UnsupportedBinary);
    out.programId = std::string(metadata["programId"].string());
    // canonicalJson is the program the packets were compiled from; contentHash is its SHA-256.
    out.canonicalJson = std::string(delivery["canonicalJson"].string());
    out.contentHash = std::string(metadata["contentHash"].string());
    if (out.canonicalJson.empty() ||
        sha256Hex(reinterpret_cast<const std::uint8_t*>(out.canonicalJson.data()), out.canonicalJson.size()) != out.contentHash)
        return reader.fail(where + ".canonicalJson", "canonical hash mismatch");
    if (!metadata["dynamicSpawnRate"].isBool() || !metadata["hasSpawnRate"].isBool())
        return reader.fail(meta, "dynamicSpawnRate and hasSpawnRate must be booleans");
    out.dynamicSpawnRate = metadata["dynamicSpawnRate"].boolean();
    if (metadata["hasSpawnRate"].boolean())
    {
        auto rate = 0.0;
        if (!reader.finite(metadata["spawnRate"], rate) || rate < 0 || rate > gpu::kLbGpuMaxSpawnRate)
            return reader.fail(meta + ".spawnRate", "must be 0..1000000");
        out.spawnRate = rate;
    }
    auto capacity = std::int64_t{}, customStride = std::int64_t{};
    if (!reader.whole(metadata["capacity"], 1, gpu::kLbGpuMaxParticlesPerPlayer, capacity))
        return reader.fail(meta + ".capacity", "must be 1..1000000");
    if (!reader.whole(metadata["customFloatStride"], 0, std::numeric_limits<std::uint32_t>::max(), customStride))
        return reader.fail(meta + ".customFloatStride", "must be a whole number");
    out.capacity = static_cast<std::uint32_t>(capacity);
    out.customFloatStride = static_cast<std::uint32_t>(customStride);
    if (gpu::gpuParticleStorageBytes(out.capacity, out.customFloatStride) > gpu::kLbGpuMaxWorkBytes)
        return reader.fail(meta, "particle and custom attribute memory budget exceeded", Result::InsufficientWork);
    if (!constraints(reader, metadata, meta + ".constraints", out.customFloatStride, out.constraints)) return false;

    // Kernels: one Spawn and one Update packet, each matching its metadata entry.
    if (packets.size() != 2 || metadata["kernels"].size() != 2)
        return reader.fail(where + ".registerKernels", "expected one Spawn and one Update kernel");
    auto uses = std::array<PacketUse, 2>{};
    for (auto index = 0u; index < 2u; ++index)
    {
        const auto& entry = packets.at(index);
        const auto at = path(where + ".registerKernels", index);
        const auto stage = stageOf(entry["stage"].string());
        if (!entry.isObject() || stage < 0 || !token(entry["id"].string()) || !out.kernels[static_cast<std::size_t>(stage)].id.empty())
            return reader.fail(at, "invalid or duplicate kernel id or stage");
        auto& kernel = out.kernels[static_cast<std::size_t>(stage)];
        kernel.id = std::string(entry["id"].string());
        // A packet never exceeds its largest valid layout (#225: instructions, constant pool and the header).
        const auto maximumText = 4 * ((gpu::gpuPacketBytes(gpu::kLbGpuMaxInstructions, gpu::kLbGpuMaxConstantWords) + 2) / 3);
        if (!base64(entry["base64"], static_cast<std::size_t>(maximumText), kernel.packet))
            return reader.fail(at + ".base64", "missing, oversized or not canonical Base64");
        if (!resolveOperators(reader, entry, at, kernel.packet, &out.nodePacks)) return false;
        auto message = std::string{};
        const auto valid = validateKernelPacket(kernel.packet.data(), kernel.packet.size(), kernel.id,
            static_cast<std::uint32_t>(stage), out.customFloatStride, uses[static_cast<std::size_t>(stage)], &message);
        if (valid != Result::Ok) return reader.fail(at, "kernel " + kernel.id + ": " + message, valid);
        kernel.instructions = detail::word(kernel.packet.data() + 12);
        kernel.registers = detail::word(kernel.packet.data() + 16);
    }
    if (out.kernels[0].id == out.kernels[1].id) return reader.fail(where + ".registerKernels", "duplicate kernel id");
    auto seen = std::array<bool, 2>{};
    for (auto index = 0u; index < 2u; ++index)
    {
        const auto& info = metadata["kernels"].at(index);
        const auto at = path(meta + ".kernels", index);
        const auto stage = stageOf(info["stage"].string());
        if (!info.isObject() || stage < 0 || seen[static_cast<std::size_t>(stage)]) return reader.fail(at, "invalid or duplicate stage");
        seen[static_cast<std::size_t>(stage)] = true;
        auto& kernel = out.kernels[static_cast<std::size_t>(stage)];
        kernel.dispatchGroupsX = (out.capacity + 63) / 64;
        if (info["id"].string() != kernel.id || !info["threadsX"].isNumber() || info["threadsX"].number() != 64 ||
            !info["dispatchGroupsX"].isNumber() || info["dispatchGroupsX"].number() != kernel.dispatchGroupsX)
            return reader.fail(at, "the kernel disagrees with its packet (id, 64 threads, ceil(capacity / 64) groups)");
        const auto& ids = info["flowMapResourceIds"];
        if (!ids.isNull() && !ids.isArray()) return reader.fail(at + ".flowMapResourceIds", "expected an array");
        for (const auto& id : ids.items())
        {
            if (!id.isString()) return reader.fail(at + ".flowMapResourceIds", "expected resource ids");
            kernel.flowMapResourceIds.emplace_back(id.string());
        }
    }

    // Flow: Spawn, Update, then one RenderSprite step per renderer binding.
    const auto& flow = metadata["flow"];
    if (flow.size() < 2 || flow.size() > gpu::kLbGpuMaxFlowSteps) return reader.fail(meta + ".flow", "expected Spawn, Update and render steps");
    auto flowIds = std::unordered_set<std::string>{};
    auto renderSteps = std::vector<std::string>{};
    for (auto index = 0u; index < flow.size(); ++index)
    {
        const auto& step = flow.at(index);
        const auto at = path(meta + ".flow", index);
        const auto id = std::string(step["id"].string());
        if (!step.isObject() || !token(id) || !flowIds.insert(id).second) return reader.fail(at, "invalid or duplicate flow id");
        // A render step has no texture: its textures come only through its materials.
        if (!step["resourceId"].isNull()) return reader.fail(at, "a flow step does not reference a texture");
        const auto kind = step["kind"].string();
        if (index < 2)
        {
            if (stageOf(kind) != static_cast<int>(index) || step["kernelId"].string() != out.kernels[index].id)
                return reader.fail(at, "the flow starts with Spawn and Update running their kernels", Result::UnsupportedBinary);
            continue;
        }
        if (kind != "RenderSprite" || !step["kernelId"].isNull())
            return reader.fail(at, "after Spawn and Update the flow has RenderSprite steps only", Result::UnsupportedBinary);
        renderSteps.push_back(id);
    }

    // Resources: declared in register order; each bound by an engine path or generated from a fluid output.
    const auto& resources = metadata["resources"];
    if (resources.size() > kLbMaxResources) return reader.fail(meta + ".resources", "at most 4 resources");
    if (paths.size() + generated.size() != resources.size())
        return reader.fail(where + ".resourceAssetPaths", "missing or unexpected resource bindings");
    for (const auto& [id, value] : paths.members())
        if (!value.isString() || generated.has(id)) return reader.fail(where + ".resourceAssetPaths", "invalid or doubly bound resource " + id);
    auto resourceIds = std::unordered_set<std::string>{};
    std::array<std::unordered_set<std::string>, 2> sampledIds;
    for (auto slot = 0u; slot < kLbMaxResources; ++slot)
    {
        const auto flowRead = uses[0].flowMap[slot] || uses[1].flowMap[slot];
        const auto fieldRead = uses[0].field[slot] || uses[1].field[slot];
        const auto depthRead = uses[0].sceneDepth[slot] || uses[1].sceneDepth[slot];
        if (slot >= resources.size())
        {
            if (flowRead || fieldRead || depthRead) return reader.fail(where, "an instruction reads an undeclared resource slot");
            continue;
        }
        const auto& entry = resources.at(slot);
        const auto at = path(meta + ".resources", slot);
        out.resources.emplace_back();
        auto& resource = out.resources.back();
        resource.slot = slot;
        resource.id = std::string(entry["id"].string());
        if (!entry.isObject() || !token(resource.id) || !resourceIds.insert(resource.id).second || !entry["register"].isNumber() ||
            entry["register"].number() != slot)
            return reader.fail(at, "invalid or duplicate resource id or register");
        for (auto stage = 0u; stage < 2u; ++stage)
            if (uses[stage].flowMap[slot] || uses[stage].field[slot] || uses[stage].sceneDepth[slot]) resource.stages |= 1u << stage;
        const auto kind = entry["kind"].string();
        if (kind == "Texture2D") resource.kind = ResourceKind::Texture2D;
        else if (kind == "FlowMap2D") resource.kind = ResourceKind::FlowMap2D;
        else if (kind == "Field2D") resource.kind = ResourceKind::Field2D;
        else if (kind == "SceneDepth") resource.kind = ResourceKind::SceneDepth;
        else return reader.fail(at + ".kind", "expected Texture2D, FlowMap2D, Field2D or SceneDepth");
        if ((resource.kind == ResourceKind::FlowMap2D) != entry.has("flowMap") || (resource.kind == ResourceKind::Field2D) != entry.has("field"))
            return reader.fail(at, "only FlowMap2D slots carry flowMap settings and only Field2D slots a field contract");
        if ((flowRead && resource.kind != ResourceKind::FlowMap2D) || (fieldRead && resource.kind != ResourceKind::Field2D) ||
            (depthRead && resource.kind != ResourceKind::SceneDepth))
            return reader.fail(at, "the kernels sample this slot as another kind");
        const auto& reference = generated[resource.id];
        if (!reference.isNull())
        {
            auto producer = Id{};
            resource.output = generatedOutput(reference["outputId"].string());
            if (!reference.isObject() || !nodeId(reference["producerNodeId"], producer) || resource.output == GeneratedOutput::None)
                return reader.fail(where + ".generatedResources." + resource.id, "needs producerNodeId and a fluid outputId");
            resource.producer = producer;
        }
        else
        {
            resource.path = std::string(paths[resource.id].string());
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
        case ResourceKind::FlowMap2D:
            // Flow Maps are static textures; a generated fluid is sampled through a Field instead.
            if (resource.producer) return reader.fail(at, "a FlowMap2D slot binds a static texture");
            resource.flowMap.emplace();
            if (!flowMap(reader, entry["flowMap"], at + ".flowMap", *resource.flowMap)) return false;
            break;
        case ResourceKind::Field2D:
            resource.field.emplace();
            if (!fieldContract(reader, entry["field"], at + ".field", *resource.field)) return false;
            if (!resource.producer ||
                resource.output != (resource.field->volume ? GeneratedOutput::Volume : GeneratedOutput::Field))
                return reader.fail(at, "a Field2D slot reads its producer's FieldOutput (VolumeOutput for a Fluid 3D)");
            break;
        case ResourceKind::Texture2D:
            // A texture slot bound to the program but sampled by no instruction (sprites sample through materials).
            if (resource.stages != 0) return reader.fail(at, "no instruction samples a Texture2D slot");
            if (resource.output == GeneratedOutput::Volume) return reader.fail(at, "a Texture2D slot cannot read a volume");
            break;
        }
        for (auto stage = 0u; stage < 2u; ++stage)
            if (uses[stage].flowMap[slot] || uses[stage].field[slot]) sampledIds[stage].insert(resource.id);
    }
    for (const auto& [id, value] : generated.members())
        if (!resourceIds.count(id)) return reader.fail(where + ".generatedResources", "undeclared generated resource " + id);
    // Field and FlowMap instructions agree with their slots.
    for (const auto& kernel : out.kernels)
    {
        const auto* bytes = kernel.packet.data();
        for (auto index = 0u; index < kernel.instructions; ++index)
        {
            // #225: words op | type << 16, destination, a, b, c, d, aux, integer.
            const auto* instruction = bytes + gpu::kLbGpuPacketHeaderBytes + std::size_t{gpu::kLbGpuInstructionBytes} * index;
            const auto op = detail::word(instruction) & 0xffffu;
            const auto type = (detail::word(instruction) >> 16) & 0xffu;
            if (op == 52 || op == 53)
            {
                const auto& field = out.resources[detail::word(instruction + 24)].field;
                if (detail::word(instruction + 28) != field->encoding || (op == 52 && lanes(type) != field->components))
                    return reader.fail(where, "kernel " + kernel.id + ": a Field instruction disagrees with its field contract");
            }
            // Flow maps are signed normalized (encoding 0).
            if (op == 41 && (detail::word(instruction + 28) & 0xffffu) != 0)
                return reader.fail(where, "kernel " + kernel.id + ": a FlowMap instruction disagrees with its resource");
        }
    }
    for (auto stage = 0u; stage < 2u; ++stage)
    {
        auto actual = sampledIds[stage];
        for (const auto& id : out.kernels[stage].flowMapResourceIds)
            if (actual.erase(id) != 1) return reader.fail(meta + ".kernels", "flowMapResourceIds disagree with the packets");
        if (!actual.empty()) return reader.fail(meta + ".kernels", "flowMapResourceIds are incomplete");
    }
    // A program reads the volume of one Fluid 3D only.
    const Id* volume = nullptr;
    for (const auto& resource : out.resources)
    {
        if (!resource.field || !resource.field->volume) continue;
        if (volume && *volume != *resource.producer) return reader.fail(where, "a GPU program reads the fields of one Fluid 3D only");
        volume = &*resource.producer;
    }

    // Renderer bindings, in RenderSprite flow order.
    if (renderers.size() != renderSteps.size())
        return reader.fail(where + ".rendererBindings", "every RenderSprite step needs exactly one renderer binding");
    out.renderers.resize(renderers.size());
    for (auto index = 0u; index < renderers.size(); ++index)
    {
        auto binding = Renderer{};
        if (!renderer(reader, renderers.at(index), path(where + ".rendererBindings", index), out.customFloatStride, binding)) return false;
        const auto step = std::find(renderSteps.begin(), renderSteps.end(), binding.flowId);
        if (step == renderSteps.end() || !out.renderers[static_cast<std::size_t>(step - renderSteps.begin())].flowId.empty())
            return reader.fail(path(where + ".rendererBindings", index), "the binding names no RenderSprite step, or one already bound");
        out.renderers[static_cast<std::size_t>(step - renderSteps.begin())] = std::move(binding);
    }
    return topologyDraws(reader, delivery, where + ".topologyDraws", out.capacity, out.topologyDraws) &&
        fieldSource(reader, delivery, where + ".fieldSource", out.fieldSource) &&
        particleFields(reader, delivery, where + ".particleFields", out.customFloatStride, out.particleFields) &&
        pointSetPublishes(reader, delivery, where + ".pointSetPublishes", out.capacity, out.topologyDraws, out.pointSetPublishes) &&
        constraintLinks(reader, where, out) && recordsEvents(reader, where, out) &&
        eventSpawn(reader, delivery, where + ".eventSpawn", out);
}

} // namespace liberafx::gpu_payload::detail
