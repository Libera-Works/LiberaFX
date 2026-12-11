// GPU containers, draw matrices, emitters and generated draw bindings of a package.
#include "LiberaFxGodotGpuManifestDetail.h"
#include "LiberaFxGodotCoordinates.h"
#include "LiberaFxGodotRenderTarget.h"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/marshalls.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;
using liberafx::gpu::Fluid2DSettings;

auto readContainerManifest(const Bytes& containers, const Bytes& manifest,
    std::vector<std::array<std::uint8_t, 16>>& ids, Array& programs,
    Array& fluidPrograms, Array& volumePrograms, String& error) -> Result
{
    if (!containers.empty()) {
        const auto value = parseJson(containers);
        if (value.get_type() != Variant::ARRAY) {
            return fail(error, "Invalid GPU container snapshots");
        }
        const Array snapshots = value;
        if (snapshots.size() > 16) {
            return fail(error, "More than 16 GPU containers in one scope");
        }
        for (auto i = 0; i < snapshots.size(); ++i) {
            auto snapshot = Dictionary{};
            auto id = std::array<std::uint8_t, 16>{};
            if (!object(snapshots[i], snapshot) || !nodeId(text(snapshot, "id"), id) ||
                std::find(ids.begin(), ids.end(), id) != ids.end()) {
                return fail(error, "Invalid or duplicate GPU container ID");
            }
            ids.push_back(id);
        }
    }
    if (!manifest.empty()) {
        auto outer = Dictionary{};
        if (!object(parseJson(manifest), outer) || number(outer, "version") != liberafx::formatVersions::kLbGpuExecutablePayload ||
            !array(outer, "programs", programs)) {
            return fail(error, "Invalid current GPU program manifest", Result::UnsupportedBinary);
        }
        if (outer.has("fluid3DPrograms") && !array(outer, "fluid3DPrograms", volumePrograms)) {
            return fail(error, "GPU fluid3DPrograms must be an array");
        }
        if (outer.has("fluidPrograms") && !array(outer, "fluidPrograms", fluidPrograms)) {
            return fail(error, "GPU fluidPrograms must be an array");
        }
    }
    if (static_cast<std::size_t>(programs.size() + fluidPrograms.size() + volumePrograms.size()) != ids.size()) {
        return fail(error, "GPU program manifest does not match the container snapshots");
    }
    return Result::Ok;
}

auto readDrawMatrices(const Bytes& renderConfig, const std::vector<NodeId>& ids,
    std::vector<std::pair<NodeId, MatrixRows>>& bindings, String& error, const char* field) -> Result
{
    if (renderConfig.empty()) {
        return Result::Ok;
    }
    auto configuration = Dictionary{};
    if (!object(parseJson(renderConfig), configuration)) {
        return fail(error, "Invalid render configuration");
    }
    if (configuration.has(field)) {
        auto transforms = Array{};
        if (!array(configuration, field, transforms) ||
            static_cast<std::size_t>(transforms.size()) > ids.size()) {
            return fail(error, "Invalid GPU draw Matrix bindings");
        }
        for (auto i = 0; i < transforms.size(); ++i) {
            auto binding = Dictionary{};
            auto id = NodeId{};
            auto rows = Array{};
            if (!object(transforms[i], binding) || !nodeId(text(binding, "nodeId"), id) ||
                std::find(ids.begin(), ids.end(), id) == ids.end() ||
                std::any_of(bindings.begin(), bindings.end(), [&](const auto& entry) { return entry.first == id; }) ||
                !array(binding, "rowNodeIds", rows) || rows.size() != 4) {
                return fail(error, "Invalid GPU draw Matrix emitter or rows");
            }
            auto rowIds = MatrixRows{};
            for (auto row = 0; row < 4; ++row) {
                if (rows[row].get_type() != Variant::STRING || !nodeId(String(rows[row]), rowIds[row])) {
                    return fail(error, "Invalid GPU draw Matrix row identity");
                }
            }
            bindings.emplace_back(id, rowIds);
        }
    }
    return Result::Ok;
}

auto stageIndex(const String& stage) -> int
{
    return stage == "Spawn" ? 0 : stage == "Update" ? 1 : -1;
}

auto readEmitter(const Dictionary& delivery, const Textures& textures, EmitterConfig& emitter,
    String& error) -> Result
{
    auto metadata = Dictionary{};
    auto paths = Dictionary{};
    auto generated = Dictionary{};
    if (delivery.has("generatedResources") && !object(delivery.get("generatedResources", Variant{}), generated))
    {
        return fail(error, "Generated GPU resources must be an object");
    }
    auto packetEntries = Array{};
    auto kernelEntries = Array{};
    auto resources = Array{};
    auto renderers = Array{};
    auto flow = Array{};
    if (!object(delivery.get("metadata", Variant{}), metadata) ||
        !object(delivery.get("resourceAssetPaths", Variant{}), paths) ||
        !array(delivery, "registerKernels", packetEntries) ||
        !array(delivery, "rendererBindings", renderers) ||
        !array(metadata, "kernels", kernelEntries) || !array(metadata, "flow", flow) ||
        !array(metadata, "resources", resources)) {
        return fail(error, "Missing packaged LGPK delivery fields");
    }
    const auto runtimeExecuted = metadata.get("runtimeExecuted", Variant{});
    // The one metadata and renderer bindings version (docs/design/format-versions.md).
    if (number(metadata, "version") != liberafx::formatVersions::kLbGpuMetadata ||
        text(metadata, "purpose") != "SourceExport" || runtimeExecuted.get_type() != Variant::BOOL ||
        static_cast<bool>(runtimeExecuted) || number(metadata, "particleStride") != kLbParticleStride ||
        number(delivery, "rendererBindingsVersion") != liberafx::formatVersions::kLbGpuRendererBindings)
    {
        return fail(error, "Unsupported packaged LGPK metadata or renderer ABI", Result::UnsupportedBinary);
    }
    const auto dynamicRate = metadata.get("dynamicSpawnRate", Variant{});
    const auto hasSpawnRate = metadata.get("hasSpawnRate", Variant{});
    if (dynamicRate.get_type() != Variant::BOOL || hasSpawnRate.get_type() != Variant::BOOL)
        return fail(error, "Invalid dynamic GPU spawn rate metadata");
    emitter.dynamicSpawnRate = static_cast<bool>(dynamicRate);
    const auto canonical = text(delivery, "canonicalJson");
    if (static_cast<bool>(hasSpawnRate)) {
        emitter.spawnRate = number(metadata, "spawnRate");
        if (!std::isfinite(emitter.spawnRate) || emitter.spawnRate < 0 || emitter.spawnRate > 1000000)
            return fail(error, "Invalid authored spawn rate");
    }
    if (canonical.is_empty() || canonical.sha256_text() != text(metadata, "contentHash")) {
        return fail(error, "Packaged LGPK canonical hash mismatch");
    }
    const auto capacity = number(metadata, "capacity");
    if (!std::isfinite(capacity) || capacity < 1 || capacity != std::floor(capacity)) {
        return fail(error, "Invalid LGPK capacity");
    }
    if (capacity > kLbMaxParticles || packetEntries.size() != 2 || kernelEntries.size() != 2 ||
        flow.size() != 3 || renderers.size() != 1 || resources.size() > kLbMaxFlowResources) {
        return fail(error, "Godot GPU requires one Spawn, Update and RenderSprite, "
            "two kernels and at most 1000000 particles", Result::UnsupportedBinary);
    }
    emitter.capacity = static_cast<std::uint32_t>(capacity);
    {
        const auto customStride = number(metadata, "customFloatStride");
        if (!std::isfinite(customStride) || customStride < 0 || customStride > UINT32_MAX || customStride != std::floor(customStride))
            return fail(error, "Invalid GPU custom attribute stride");
        emitter.customFloatStride = static_cast<std::uint32_t>(customStride);
    }
    if (liberafx::gpu::gpuParticleStorageBytes(emitter.capacity, emitter.customFloatStride) > liberafx::gpu::kLbGpuMaxWorkBytes)
        return fail(error, "GPU particle and custom attribute memory budget exceeded", Result::InsufficientWork);
    // #108: the constraint solver's settings (absent = no solver); offsets must fit the custom stride.
    if (const auto constraints = readGpuConstraints(metadata, emitter.customFloatStride, emitter.constraints, error);
        constraints != Result::Ok)
        return constraints;
    auto used = std::array<std::array<bool, kLbMaxFlowResources>, 2>{};
    auto fieldUsed = std::array<std::array<bool, kLbMaxFlowResources>, 2>{};
    auto depthUsed = std::array<std::array<bool, kLbMaxFlowResources>, 2>{};
    for (auto i = 0; i < 2; ++i) {
        auto packet = Dictionary{};
        if (!object(packetEntries[i], packet)) {
            return fail(error, "Invalid LGPK kernel entry");
        }
        const auto stage = stageIndex(text(packet, "stage"));
        const auto id = text(packet, "id");
        const auto encoded = text(packet, "base64");
        // Decode only bounded, canonical Base64; malformed text may otherwise
        // be partially decoded by platform parsers.
        const auto maxEncodedBytes = 4 * (((std::uint64_t{kLbMaxRegisters} + emitter.customFloatStride + 13) * kLbBlockBytes + 2) / 3);
        if (stage < 0 || !token(id) || !emitter.kernels[stage].id.is_empty() || encoded.is_empty()) {
            return fail(error, "Invalid or duplicate LGPK kernel ID or stage");
        }
        if (encoded.length() > maxEncodedBytes) {
            return fail(error, "LGPK packet exceeds the Godot GPU kernel size limit",
                Result::UnsupportedBinary);
        }
        auto& kernel = emitter.kernels[stage];
        auto* marshalls = Marshalls::get_singleton();
        if (!marshalls) {
            return fail(error, "Godot Base64 decoder unavailable", Result::NotReady);
        }
        kernel.id = id;
        kernel.packet = marshalls->base64_to_raw(encoded);
        if (marshalls->raw_to_base64(kernel.packet) != encoded) {
            return fail(error, "Invalid Base64 LGPK packet");
        }
        const auto result = validatePacket(kernel, static_cast<std::uint32_t>(stage), emitter.customFloatStride, used[stage], fieldUsed[stage],
            depthUsed[stage], error);
        if (result != Result::Ok) {
            error = "Kernel " + id + ": " + error;
            return result;
        }
    }
    if (emitter.kernels[0].id == emitter.kernels[1].id) {
        return fail(error, "Duplicate LGPK kernel ID");
    }
    auto seen = std::array<bool, 2>{};
    auto expectedFlowIds = std::array<Array, 2>{};
    for (auto i = 0; i < 2; ++i) {
        auto info = Dictionary{};
        if (!object(kernelEntries[i], info)) {
            return fail(error, "Invalid LGPK kernel metadata");
        }
        const auto stage = stageIndex(text(info, "stage"));
        auto flowMaps = Array{};
        if (stage < 0 || seen[stage] || text(info, "id") != emitter.kernels[stage].id ||
            number(info, "threadsX") != 64 || number(info, "dispatchGroupsX") != (emitter.capacity + 63) / 64 ||
            (info.has("flowMapResourceIds") && !array(info, "flowMapResourceIds", flowMaps))) {
            return fail(error, "LGPK kernels disagree with their metadata");
        }
        expectedFlowIds[stage] = flowMaps;
        seen[stage] = true;
    }

    auto flowIds = std::unordered_set<std::string>{};
    auto renderId = String{};
    // Renderer bindings 6: no render step has a texture; sprites and models take theirs from their materials.
    auto firstRenderer = Dictionary{};
    emitter.model = object(renderers[0], firstRenderer) && text(firstRenderer, "renderer") == "builtin:model";
    emitter.metaball = object(renderers[0], firstRenderer) && text(firstRenderer, "renderer") == "builtin:metaball";
    for (auto i = 0; i < 3; ++i) {
        auto step = Dictionary{};
        if (!object(flow[i], step)) {
            return fail(error, "Invalid LGPK flow entry");
        }
        const auto id = text(step, "id");
        const auto kind = text(step, "kind");
        if (!token(id) || !flowIds.insert(textKey(id)).second) {
            return fail(error, "Invalid or duplicate LGPK flow ID");
        }
        if (i < 2 && stageIndex(kind) == i && text(step, "kernelId") == emitter.kernels[i].id &&
            step.get("resourceId", Variant{}).get_type() == Variant::NIL) {
            continue;
        }
        if (i == 2 && kind == "RenderSprite" &&
            step.get("kernelId", Variant{}).get_type() == Variant::NIL) {
            renderId = id;
            if (step.get("resourceId", Variant{}).get_type() == Variant::NIL) {
                continue;
            }
        }
        return fail(error, "Unsupported or invalid LGPK Spawn → Update → RenderSprite flow",
            Result::UnsupportedBinary);
    }
    auto resourceIds = std::unordered_set<std::string>{};
    auto actualFlowIds = std::array<std::unordered_set<std::string>, 2>{};
    if (paths.size() + generated.size() != resources.size()) {
        return fail(error, "Missing or unexpected GPU texture paths");
    }
    auto spriteGeneratedSlots = 0u;
    for (auto i = 0u; i < kLbMaxFlowResources; ++i) {
        auto sampled = used[0][i] || used[1][i];
        auto fieldSampled = fieldUsed[0][i] || fieldUsed[1][i];
        const auto depthSampled = depthUsed[0][i] || depthUsed[1][i];
        if (i >= resources.size()) {
            if (sampled || fieldSampled || depthSampled) {
                return fail(error, "FlowMap instruction references an unknown texture slot");
            }
            continue;
        }
        auto resource = Dictionary{};
        if (!object(resources[i], resource) || number(resource, "register") != i) {
            return fail(error, "Invalid LGPK resource register");
        }
        auto id = text(resource, "id");
        auto kind = text(resource, "kind");
        const auto field = kind == "Field2D";
        // Scene Depth (W7c): the captured depth (LiberaFxGodotSceneDepth), delivered as builtin:kLbSceneDepth.
        if (kind == "SceneDepth") {
            const auto depthPath = paths.get(id, Variant{});
            if (!token(id) || !resourceIds.insert(textKey(id)).second || sampled || fieldSampled || generated.has(id) ||
                depthPath.get_type() != Variant::STRING || depthPath.operator String() != "builtin:sceneDepth")
                return fail(error, "Invalid LGPK Scene Depth resource");
            emitter.sceneDepthSlots[i] = true;
            continue;
        }
        if (depthSampled) return fail(error, "Scene Depth instruction references a non Scene Depth slot");
        // A sprite's generated texture slot (a fluid output declared on the program, as in Unreal): bound to
        // the program but never drawn, because a sprite samples textures through its material only.
        if (!emitter.model && kind == "Texture2D" && !sampled && !fieldSampled && generated.has(id)) {
            auto reference = Dictionary{};
            auto producer = NodeId{};
            const auto output = object(generated[id], reference) ? text(reference, "outputId") : String{};
            if (!token(id) || !resourceIds.insert(textKey(id)).second || paths.has(id) || reference.size() != 2 ||
                !nodeId(text(reference, "producerNodeId"), producer) ||
                (output != "DyeOutput" && output != "ColorOutput" && output != "FieldOutput"))
                return fail(error, "Invalid generated sprite texture slot");
            ++spriteGeneratedSlots;
            continue;
        }
        if (!token(id) || !resourceIds.insert(textKey(id)).second ||
            (field ? sampled : kind != "FlowMap2D" || fieldSampled)) {
            return fail(error, "Invalid LGPK FlowMap or Field resource");
        }
        if (field)
        {
            // Sample Field / Field Inside (#82): the contract fixes the packet encoding; the slot reads
            // its producer's FieldOutput on the producer plane.
            auto volume = false;
            const auto read = readFieldContract(resource, emitter.fieldEncodings[i], emitter.fieldComponents[i], volume, error);
            emitter.fieldVolumes[i] = volume;
            if (read != Result::Ok) return read;
            emitter.fieldSlots[i] = true;
        }
        auto pathValue = paths.get(id, Variant{});
        auto path = pathValue.get_type() == Variant::STRING ? pathValue.operator String() : String{};
        if (kind == "FlowMap2D")
        {
            auto mapping = Dictionary{};
            if (!object(resource.get("flowMap", Variant{}), mapping)) return fail(error, "Missing field sampling settings");
            const auto encoded = text(mapping, "encoding");
            // Fluid data reaches particles through Field2D slots; Flow Maps are static signed-normalized textures.
            if (!encoded.is_empty() && encoded != "SignedNormalized") return fail(error, "Unknown flow map encoding");
            const auto coordinates = text(mapping, "coordinates");
            if (!coordinates.is_empty() && coordinates != "WorldBounds")
                return fail(error, "Unknown flow map coordinate mode");
        }
        if (generated.has(id))
        {
            auto reference = Dictionary{};
            auto producer = NodeId{};
            if (paths.has(id) || !object(generated[id], reference) || reference.size() != 2 ||
                !nodeId(text(reference, "producerNodeId"), producer))
            {
                return fail(error, "Invalid generated GPU texture binding");
            }
            const auto output = text(reference, "outputId");
            if (field)
            {
                if (output != (emitter.fieldVolumes[i] ? "VolumeOutput" : "FieldOutput"))
                    return fail(error, "Generated output and declared sampling format disagree");
                emitter.fieldProducers[i] = producer;
            }
            else
            {
                return fail(error, "Flow Maps are static textures; sample a generated fluid through a Field instead");
            }
        }
        else if (field) {
            return fail(error, "Field2D slots read a generated producer output");
        }
        else if (path.is_empty() || path.length() > 4096 || !noNul(path)) {
            return fail(error, "Missing explicit GPU texture binding for " + id);
        }
        if (!generated.has(id)) {
            auto binding = textures.find(textKey(path));
            if (binding == textures.end() || binding->second.is_null()) {
                return fail(error, "Missing GPU Texture2D binding for " + path, Result::InvalidArgument);
            }
            if (sampled) {
                emitter.flowTextures[i] = binding->second;
            }
        }
        for (auto stage = 0u; stage < used.size(); ++stage) {
            if (used[stage][i] || fieldUsed[stage][i]) {
                actualFlowIds[stage].insert(textKey(id));
            }
        }
    }
    if (generated.size() != spriteGeneratedSlots +
        static_cast<std::uint32_t>(std::count(emitter.fieldSlots.begin(), emitter.fieldSlots.end(), true)))
    {
        return fail(error, "Generated GPU texture binding is undeclared or duplicated");
    }
    for (const auto& kernel : emitter.kernels)
    {
        const auto* bytes = kernel.packet.ptr();
        const auto count = word(bytes + 12);
        for (auto index = 0u; index < count; ++index)
        {
            const auto* instruction = bytes + kLbBlockBytes * (index + 1);
            const auto op = word(instruction);
            if (op == 52 || op == 53)
            {
                const auto slot = word(instruction + 24);
                if (slot >= kLbMaxFlowResources || !emitter.fieldSlots[slot] || word(instruction + 48) != emitter.fieldEncodings[slot] ||
                    (op == 52 && lanes(word(instruction + 20)) != emitter.fieldComponents[slot]))
                    return fail(error, "Field sampling packet disagrees with its field contract");
                continue;
            }
            if (op != 41) continue;
            // Flow maps are signed normalized (encoding 0).
            if (word(instruction + 48) != 0)
                return fail(error, "Field packet and resource metadata disagree");
        }
    }
    for (auto stage = 0u; stage < used.size(); ++stage) {
        auto& actual = actualFlowIds[stage];
        for (auto i = 0; i < expectedFlowIds[stage].size(); ++i) {
            auto value = expectedFlowIds[stage][i];
            if (value.get_type() != Variant::STRING || actual.erase(textKey(value.operator String())) != 1) {
                return fail(error, "FlowMap packets disagree with kernel resource metadata");
            }
        }
        if (!actual.empty()) {
            return fail(error, "FlowMap kernel resource metadata is incomplete");
        }
    }

    auto renderer = Dictionary{};
    if (!object(renderers[0], renderer) || text(renderer, "flowId") != renderId) {
        return fail(error, "LGPK renderer binding does not match the sprite flow");
    }
    // Under a Render Texture target the particles simulate and their renderer never draws into the scene: a sprite with
    // a Procedural or default material draws into the slot (#131), any other renderer through the slot's layer (#132).
    {
        auto target = render_targets::Target{};
        if (!render_targets::read(renderer, target)) {
            return fail(error, "Invalid GPU renderer target");
        }
        target.layer = target.renderTexture &&
            (emitter.model || emitter.metaball || text(renderer, "material") == "builtin:engine-material");
        emitter.target = target;
    }
    emitter.sort = draw_order::read(renderer, {}); // Global Order resolved by readEmitters (sort-order.md)
    emitter.bounds = bounds::read(renderer); // bounds.md
    const auto material = text(renderer, "material");
    const auto size = renderer.has("sizeScale") ? number(renderer, "sizeScale") : 1.0;
    // A sprite quad draws with the built-in default sprite material, a procedural or an engine material.
    if ((text(renderer, "renderer") != "builtin:sprite" && !emitter.model && !emitter.metaball) ||
        (!emitter.model && material != "builtin:default-sprite-alpha" && material != "builtin:default-sprite-additive" &&
            material != "builtin:default-metaball" &&
            material != "builtin:procedural-material" && (material != "builtin:engine-material" || !renderer.has("materials"))) ||
        !std::isfinite(size) || size <= 0 || size > 10000) {
        return fail(error, "Unsupported LGPK sprite renderer, material or sizeScale",
            Result::UnsupportedBinary);
    }
    if (emitter.metaball)
    {
        auto mb = Dictionary{};
        if (!object(renderer.get("metaball", Variant{}), mb))
            return fail(error, "Missing GPU metaball settings", Result::InvalidBinary);
        const auto iso = number(mb, "isoLevel");
        const auto voxel = number(mb, "voxelSize");
        const auto maxRes = number(mb, "maxGridResolution");
        if (!std::isfinite(iso) || iso <= 0 || iso > 100 ||
            !std::isfinite(voxel) || voxel <= 0 || voxel > 100 ||
            !std::isfinite(maxRes) || maxRes < 8 || maxRes > 96)
            return fail(error, "Invalid GPU metaball settings", Result::InvalidBinary);
        emitter.metaballIsoLevel = static_cast<float>(iso);
        emitter.metaballVoxelSize = static_cast<float>(voxel);
        emitter.metaballMaxGridResolution = static_cast<std::int32_t>(maxRes);
    }
    // Every sprite draws through its compiled Render Graph (renderer bindings v5); there is no fallback.
    const auto graphResult = readRenderGraph(renderer, emitter, error);
    if (graphResult != Result::Ok)
    {
        return graphResult;
    }
    emitter.additive = material == "builtin:default-sprite-additive";
    if (!emitter.model)
    {
        // The material is resolved against the player's bindings when the renderer is created.
        emitter.spritePayload = renderer;
        const auto frameBlend = renderer.get("frameBlend", false);
        if (frameBlend.get_type() != Variant::BOOL) return fail(error, "Invalid GPU sprite frame blending");
        emitter.frameBlend = frameBlend;
    }
    if (emitter.model && !object(renderer.get("model", Variant{}), emitter.modelPayload))
    {
        return fail(error, "A GPU model renderer has no model", Result::InvalidBinary);
    }
    if (renderer.get("proceduralMaterial", Variant{}).get_type() == Variant::STRING)
    {
        auto id = NodeId{};
        const auto source = text(renderer, "proceduralMaterial");
        if (!nodeId(source, id))
        {
            return fail(error, "Invalid procedural material identity");
        }
        emitter.proceduralMaterial = source.utf8().get_data();
    }
    const auto spriteResult = readParticleSprite(renderer.get("spriteAnimation", Variant{}), emitter.hasSpriteAnimation,
                                                 emitter.spriteAnimation);
    if (spriteResult != Result::Ok)
    {
        return fail(error, "Invalid GPU Sprite editor animation", Result::InvalidBinary);
    }
    if (emitter.hasSpriteAnimation && !emitter.spriteAnimation.gpuCompatible())
    {
        return fail(error, "Sprite timing exceeds GPU float precision", Result::InvalidBinary);
    }
    emitter.sizeScale = static_cast<float>(size);
    if (emitter.sizeScale == 0) {
        return fail(error, "GPU sprite sizeScale is below the Godot GPU float range",
            Result::UnsupportedBinary);
    }
    const auto topologies = readTopologyDraws(delivery, textures, emitter.capacity, emitter.topologyDraws, error);
    const auto source = topologies != Result::Ok ? topologies : readFieldSource(delivery, emitter.fieldSource, error);
    return source != Result::Ok ? source : readParticleFields(delivery, emitter.customFloatStride, emitter.particleFields, error);
}

// GpuProgramDelivery.fieldSource (#82 W6-3 / W8-5), validated like Unreal.
auto readFieldSource(const Dictionary& delivery, GpuFieldSourceConfig& out, String& error) -> Result
{
    out = GpuFieldSourceConfig{};
    if (!delivery.has("fieldSource")) return Result::Ok;
    auto source = Dictionary{};
    auto tags = Array{};
    if (!object(delivery.get("fieldSource", Variant{}), source) || !array(source, "tags", tags) || tags.is_empty() ||
        tags.size() > 64 || !std::isfinite(number(source, "cell")) || number(source, "cell") < 1e-3 ||
        number(source, "cell") > 1e4 || number(source, "slots") != GpuFieldReadbackState::Slots)
        return fail(error, "Invalid GPU Field source: 1 to 64 tags, a cell of 0.001 to 10000 and 1024 slots");
    for (auto index = 0; index < tags.size(); ++index)
    {
        if (tags[index].get_type() != Variant::STRING) return fail(error, "Invalid GPU Field source tag");
        const auto tag = static_cast<String>(tags[index]);
        if (tag.is_empty() || tag.length() > 256 || !noNul(tag)) return fail(error, "Invalid GPU Field source tag");
        out.tags.emplace_back(tag.utf8().get_data());
    }
    out.cell = static_cast<float>(number(source, "cell"));
    return Result::Ok;
}

// GpuProgramDelivery.topologyDraws (#82 W8-4), validated like Unreal and Unity.
auto readTopologyDraws(const Dictionary& delivery, const Textures& textures, std::uint32_t capacity,
    std::vector<GpuTopologyDraw>& out, String& error) -> Result
{
    out.clear();
    if (!delivery.has("topologyDraws")) return Result::Ok;
    auto entries = Array{};
    if (!array(delivery, "topologyDraws", entries) || entries.size() > 8)
        return fail(error, "Invalid GPU topology draws (at most 8)");
    const auto in = [](double value, double minimum, double maximum) {
        return std::isfinite(value) && value >= minimum && value <= maximum;
    };
    for (auto index = 0; index < entries.size(); ++index)
    {
        auto entry = Dictionary{};
        auto id = NodeId{};
        if (!object(entries[index], entry) || !nodeId(text(entry, "nodeId"), id))
            return fail(error, "Invalid GPU topology draw identity");
        auto draw = GpuTopologyDraw{};
        // Under a Render Texture target it draws through the slot's layer view (#132).
        if (!render_targets::read(entry, draw.target)) return fail(error, "Invalid GPU topology draw target");
        draw.target.layer = draw.target.renderTexture;
        draw.sort = draw_order::read(entry, {}); // Global Order resolved by readEmitters (sort-order.md)
        draw.bounds = bounds::read(entry); // bounds.md
        const auto rule = text(entry, "rule");
        const char* rules[] = {"chain", "trail", "radial", "spatial", "shortestPath", "propagation", "sequential", "custom"};
        auto known = false;
        for (auto id = 0u; id < 8u; ++id)
            if (rule == rules[id]) { draw.rule = id; known = true; }
        const auto trailPoints = number(entry, "trailPoints");
        const auto subdivisions = number(entry, "subdivisions");
        const auto values = std::array<double, 8>{number(entry, "maxAge"), number(entry, "maxSegment"), number(entry, "tailWidth"),
            number(entry, "tailAlpha"), number(entry, "minDistance"), number(entry, "width"), 0.0,
            number(entry, "sizeScale")};
        const auto vector = [&](const char* key, float* output, int width) {
            auto items = Array{};
            if (!array(entry, key, items) || items.size() != width) return false;
            for (auto lane = 0; lane < width; ++lane)
            {
                const auto value = number(items[lane]);
                if (!in(value, -3.0e38, 3.0e38)) return false;
                output[lane] = static_cast<float>(value);
            }
            return true;
        };
        const auto flag = [&](const char* key, bool& output) {
            const auto value = entry.get(key, Variant{});
            output = value.get_type() == Variant::BOOL && static_cast<bool>(value);
            return value.get_type() == Variant::BOOL;
        };
        const auto texture = text(entry, "texture");
        const auto whole = [&](const char* key, double maximum, std::uint32_t& output) {
            const auto value = number(entry, key);
            if (!in(value, 0, maximum) || value != std::floor(value)) return false;
            output = static_cast<std::uint32_t>(value);
            return true;
        };
        const auto real = [&](const char* key, double maximum, float& output) {
            const auto value = number(entry, key);
            output = static_cast<float>(value);
            return in(value, 0, maximum);
        };
        if (!real("radius", 1e15, draw.radius) || !whole("maxNeighbors", 64, draw.maxNeighbors) ||
            !real("maxDistance", 1e15, draw.maxDistance) || !whole("metric", 1, draw.metric) || !whole("falloff", 2, draw.falloff) ||
            !whole("aggregate", 3, draw.aggregate) || !whole("passes", 255, draw.passes) ||
            !real("blendWeight", 1, draw.blendWeight) || !flag("includeSelf", draw.includeSelf) ||
            !real("filterLength", 1e15, draw.filterLength) ||
            (draw.neighbours() && (draw.radius <= 0 || draw.maxNeighbors < 1 || capacity > 8192)) ||
            ((draw.rule == 4 || draw.rule == 5) && draw.passes < 1) || (draw.custom() && capacity > 8192))
            return fail(error, "Invalid GPU topology draw (neighbour rules: radius > 0, 1..64 neighbours, capacity <= 8192, passes 1..255)");
        if (!known || !in(subdivisions, 1, 16) ||
            subdivisions != std::floor(subdivisions) || !in(values[0], 0, 1e6) || !in(values[1], 0, 1e15) ||
            !in(values[2], 0, 1e6) || !in(values[3], 0, 1) || !in(values[4], 0, 1e6) || !in(values[5], 0, 1e6) ||
            !in(values[6], 0, 1e15) || !in(values[7], 1e-6, 10000) || !vector("center", draw.center.data(), 3) ||
            !vector("tint", draw.tint.data(), 4) || !vector("up", draw.up.data(), 3) || !flag("cameraFacing", draw.cameraFacing) ||
            !flag("crossRibbon", draw.crossRibbon) || !flag("additive", draw.additive) ||
            !whole("uvMode", 3, draw.uvMode) || !vector("uvParams", draw.uv.data(), 4) ||
            !liberafx::ribbon::validGpuUv(draw.uvMode, draw.uv.data()) ||
            texture.strip_edges().is_empty() || texture.length() > 4096 || !noNul(texture))
            return fail(error, "Invalid GPU topology draw");
        if ((draw.rule == 1 && (!in(trailPoints, 2, 4096) || trailPoints != std::floor(trailPoints) || values[0] <= 0 ||
                std::uint64_t{capacity} * static_cast<std::uint64_t>(trailPoints) > 2ull * 1024 * 1024)) ||
            (draw.rule != 1 && trailPoints != 0) || capacity < 1 || capacity > 65536)
            return fail(error, "GPU topology draw exceeds its limits (capacity 1..65536, trail 2..4096 points, capacity x points <= 2Mi)");
        if (draw.custom() != entry.has("custom"))
            return fail(error, "Invalid GPU topology draw: a Custom Topology needs its compiled rule graph");
        if (draw.custom() && readTopologyCustom(entry, draw, error) != Result::Ok) return Result::InvalidArgument;
        if (entry.has("renderGraph") && readTopologyRenderGraph(entry, draw, error) != Result::Ok) return Result::InvalidArgument;
        if (entry.has("drawMatrixRowNodeIds"))
        {
            auto rows = Array{};
            if (!array(entry, "drawMatrixRowNodeIds", rows) || rows.size() != 4)
                return fail(error, "Invalid GPU topology draw: its Draw Matrix needs four rows");
            for (auto row = 0; row < 4; ++row)
                if (rows[row].get_type() != Variant::STRING || !nodeId(static_cast<String>(rows[row]), draw.drawRows[row]))
                    return fail(error, "Invalid GPU topology draw Matrix row");
            draw.hasDrawRows = true;
        }
        draw.trailPoints = draw.rule == 1 ? static_cast<std::uint32_t>(trailPoints) : 0u;
        draw.subdivisions = static_cast<std::uint32_t>(subdivisions);
        draw.maxAge = static_cast<float>(values[0]);
        draw.maxSegment = static_cast<float>(values[1]);
        draw.tailWidth = static_cast<float>(values[2]);
        draw.tailAlpha = static_cast<float>(values[3]);
        draw.minDistance = static_cast<float>(values[4]);
        draw.width = static_cast<float>(values[5]);
        draw.sizeScale = static_cast<float>(values[7]);
        if (texture != "builtin:white")
        {
            const auto binding = textures.find(textKey(texture));
            if (binding == textures.end() || binding->second.is_null())
                return fail(error, "Missing GPU topology Texture2D binding for " + texture, Result::InvalidArgument);
            draw.texture = binding->second;
        }
        out.push_back(std::move(draw));
    }
    return Result::Ok;
}

auto readGeneratedDrawBindings(const Bytes& manifest, const Bytes& renderConfig,
    const std::vector<Fluid2DProgram>& fluids, std::vector<GeneratedGpuDrawTexture>& out,
    String& error) -> Result
{
    if (manifest.empty())
    {
        return Result::Ok;
    }
    auto document = Dictionary{};
    if (!object(JSON::parse_string(String::utf8(reinterpret_cast<const char*>(manifest.data()), manifest.size())), document))
    {
        return fail(error, "Invalid generated draw manifest");
    }
    const auto value = document.get("generatedDrawBindings", Variant{});
    if (value.get_type() == Variant::NIL)
    {
        return Result::Ok;
    }
    if (value.get_type() != Variant::ARRAY)
    {
        return fail(error, "generatedDrawBindings must be an array");
    }
    const auto entries = Array(value);
    auto render = Dictionary{};
    if (entries.size() > 64 || renderConfig.empty() ||
        !object(JSON::parse_string(String::utf8(reinterpret_cast<const char*>(renderConfig.data()), renderConfig.size())), render))
    {
        return fail(error, "Invalid generated draw binding configuration");
    }
    const auto nodesValue = render.get("nodes", Variant{});
    if (nodesValue.get_type() != Variant::ARRAY)
    {
        return fail(error, "Missing generated draw targets");
    }
    const auto nodes = Array(nodesValue);
    for (auto i = 0; i < entries.size(); ++i)
    {
        auto entry = Dictionary{};
        auto binding = GeneratedGpuDrawTexture{};
        if (!object(entries[i], entry) || entry.size() != 8 ||
            !nodeId(text(entry, "nodeId"), binding.nodeId) ||
            !nodeId(text(entry, "producerNodeId"), binding.producerNodeId))
        {
            return fail(error, "Invalid generated draw identity");
        }
        const auto slot = entry.get("slot", Variant{});
        const auto association = entry.get("association", Variant{});
        const auto index = entry.get("index", Variant{});
        const auto main = entry.get("mainTexture", Variant{});
        if (slot.get_type() != Variant::FLOAT && slot.get_type() != Variant::INT)
        {
            return fail(error, "Invalid generated draw slot");
        }
        const auto slotNumber = static_cast<double>(slot);
        const auto associationNumber = static_cast<double>(association);
        const auto indexNumber = static_cast<double>(index);
        if (!std::isfinite(slotNumber) || slotNumber < 0 || slotNumber > 127 || std::floor(slotNumber) != slotNumber ||
            (association.get_type() != Variant::FLOAT && association.get_type() != Variant::INT) || associationNumber != 2 ||
            (index.get_type() != Variant::FLOAT && index.get_type() != Variant::INT) || indexNumber != -1 ||
            main.get_type() != Variant::BOOL)
        {
            return fail(error, "Unsupported generated draw parameter");
        }
        binding.slot = static_cast<std::int32_t>(slotNumber);
        binding.mainTexture = static_cast<bool>(main);
        binding.name = text(entry, "name");
        binding.outputId = text(entry, "outputId");
        if ((!binding.mainTexture && binding.name.is_empty()) || binding.name.length() > 256 ||
            (binding.outputId != "ColorOutput" && binding.outputId != "DyeOutput" && binding.outputId != "FieldOutput") ||
            (binding.mainTexture && binding.outputId != "ColorOutput") ||
            std::none_of(fluids.begin(), fluids.end(), [&](const auto& fluid) { return fluid.nodeId == binding.producerNodeId; }))
        {
            return fail(error, "Invalid or cross-scope generated draw source");
        }
        auto found = false;
        for (auto n = 0; n < nodes.size(); ++n)
        {
            auto target = Dictionary{};
            auto id = NodeId{};
            if (object(nodes[n], target) && nodeId(text(target, "nodeId"), id) && id == binding.nodeId)
            {
                const auto kind = text(target, "kind");
                found = binding.mainTexture ? kind == "ribbon" : kind == "model";
            }
        }
        // A CPU / Direct Model renderer's Engine Material (its cpuParticles entry, by the renderer's node id).
        const auto cpuValue = render.get("cpuParticles", Variant{});
        const auto cpuNodes = cpuValue.get_type() == Variant::ARRAY ? Array(cpuValue) : Array{};
        for (auto n = 0; n < cpuNodes.size() && !binding.mainTexture; ++n)
        {
            auto target = Dictionary{};
            auto id = NodeId{};
            if (object(cpuNodes[n], target) && nodeId(text(target, "nodeId"), id) && id == binding.nodeId &&
                text(target, "kind") == "model")
                found = true;
        }
        if (!found || std::any_of(out.begin(), out.end(), [&](const auto& other) {
            return other.nodeId == binding.nodeId && (other.mainTexture || binding.mainTexture
                ? other.mainTexture == binding.mainTexture : other.slot == binding.slot && other.name == binding.name);
        }))
        {
            return fail(error, "Invalid or duplicate generated draw target");
        }
        out.push_back(std::move(binding));
    }
    return Result::Ok;
}

auto readEmitters(const Bytes& containers, const Bytes& manifest, const Bytes& renderConfig,
    const Textures& textureBindings, std::vector<EmitterConfig>& emitters,
    std::vector<Fluid2DProgram>& fluids, std::vector<Fluid3DProgram>& volumes, std::vector<NodeId>& parentScopes, String& error) -> Result
{
    parentScopes.clear();
    auto ids = std::vector<NodeId>{};
    auto programs = godot::Array{};
    auto fluidPrograms = godot::Array{};
    auto volumePrograms = godot::Array{};
    auto result = readContainerManifest(containers, manifest, ids, programs, fluidPrograms, volumePrograms, error);
    if (result != Result::Ok) {
        return result;
    }
    auto bindings = std::vector<std::pair<NodeId, MatrixRows>>{};
    result = readDrawMatrices(renderConfig, ids, bindings, error);
    if (result != Result::Ok) {
        return result;
    }
    auto particleTotal = 0u;
    auto emitterBindings = std::vector<std::pair<NodeId, MatrixRows>>{};
    result = readDrawMatrices(renderConfig, ids, emitterBindings, error, "gpuEmitterTransforms");
    if (result != Result::Ok) return result;
    struct BurstBinding { NodeId id; NodeId countNode; NodeId valueNode; };
    auto burstBindings = std::vector<BurstBinding>{};
    struct RateBinding { NodeId id; NodeId source; std::uint32_t component = 0; };
    auto rateBindings = std::vector<RateBinding>{};
    // #128 Owner Discontinuity: { nodeId, rowNodeIds[6] } per GPU Particle that reads it.
    auto discontinuityBindings = std::vector<std::pair<NodeId, std::array<NodeId, 6>>>{};
    if (!renderConfig.empty()) {
        auto cfg = Dictionary{};
        if (object(parseJson(renderConfig), cfg) && cfg.has("gpuBurstTriggers")) {
            auto arr = Array{};
            if (!array(cfg, "gpuBurstTriggers", arr)) return fail(error, "Invalid GPU burst trigger bindings");
            for (auto i = 0; i < arr.size(); ++i) {
                auto entry = Dictionary{};
                auto b = BurstBinding{};
                if (!object(arr[i], entry) || !nodeId(text(entry, "nodeId"), b.id) ||
                    !nodeId(text(entry, "countNodeId"), b.countNode) ||
                    !nodeId(text(entry, "valueNodeId"), b.valueNode)) {
                    return fail(error, "Invalid GPU burst trigger binding");
                }
                burstBindings.push_back(b);
            }
        }
        if (object(parseJson(renderConfig), cfg) && cfg.has("gpuSpawnRates")) {
            auto arr = Array{};
            if (!array(cfg, "gpuSpawnRates", arr) || arr.size() > 16)
                return fail(error, "Invalid GPU spawn rate bindings");
            for (auto i = 0; i < arr.size(); ++i) {
                auto entry = Dictionary{};
                auto binding = RateBinding{};
                if (!object(arr[i], entry) || !nodeId(text(entry, "nodeId"), binding.id) ||
                    !nodeId(text(entry, "sourceNodeId"), binding.source) ||
                    !unsignedSetting(entry, "sourceComponent", binding.component) || binding.component > 3 ||
                    std::any_of(rateBindings.begin(), rateBindings.end(), [&](const auto& item) { return item.id == binding.id; }))
                    return fail(error, "Invalid GPU spawn rate binding");
                rateBindings.push_back(binding);
            }
        }
        if (object(parseJson(renderConfig), cfg) && cfg.has("gpuDiscontinuity")) {
            auto arr = Array{};
            if (!array(cfg, "gpuDiscontinuity", arr) || arr.size() > 16)
                return fail(error, "Invalid GPU Owner Discontinuity bindings");
            for (auto i = 0; i < arr.size(); ++i) {
                auto entry = Dictionary{};
                auto rows = Array{};
                auto binding = std::pair<NodeId, std::array<NodeId, 6>>{};
                auto valid = object(arr[i], entry) && nodeId(text(entry, "nodeId"), binding.first) &&
                    array(entry, "rowNodeIds", rows) && rows.size() == 6 &&
                    std::none_of(discontinuityBindings.begin(), discontinuityBindings.end(),
                        [&](const auto& item) { return item.first == binding.first; });
                for (auto row = 0; valid && row < 6; ++row)
                    valid = rows[row].get_type() == Variant::STRING && nodeId(String(rows[row]), binding.second[row]);
                if (!valid) return fail(error, "Invalid GPU Owner Discontinuity binding");
                discontinuityBindings.push_back(binding);
            }
        }
    }
    for (auto i = 0; i < programs.size(); ++i) {
        auto program = godot::Dictionary{};
        auto delivery = godot::Dictionary{};
        auto id = std::array<std::uint8_t, 16>{};
        auto deliveryId = std::array<std::uint8_t, 16>{};
        if (!object(programs[i], program) || !nodeId(text(program, "nodeId"), id) ||
            !object(program.get("delivery", godot::Variant{}), delivery) ||
            !nodeId(text(delivery, "nodeId"), deliveryId) || deliveryId != id) {
            return fail(error, "Invalid packaged GPU emitter identity");
        }
        const auto matching = std::find(ids.begin(), ids.end(), id);
        if (matching == ids.end()) {
            return fail(error, "GPU program does not match a unique emitter snapshot");
        }
        ids.erase(matching);
        auto emitter = EmitterConfig{};
        emitter.nodeId = id;
        result = readEmitter(delivery, textureBindings, emitter, error);
        if (result != Result::Ok) {
            error = "GPU emitter " + text(program, "nodeId") + ": " + error;
            return result;
        }
        const auto rateBinding = std::find_if(rateBindings.begin(), rateBindings.end(), [&](const auto& item) { return item.id == id; });
        if (emitter.dynamicSpawnRate != (rateBinding != rateBindings.end()))
            return fail(error, "GPU spawn rate metadata and scope binding do not match");
        if (rateBinding != rateBindings.end()) {
            emitter.spawnRateNode = rateBinding->source;
            emitter.spawnRateComponent = rateBinding->component;
            rateBindings.erase(rateBinding);
        }
        if (emitter.capacity > kLbMaxParticles - particleTotal) {
            return fail(error, "Godot GPU scope capacity exceeds 1000000 particles",
                Result::UnsupportedBinary);
        }
        particleTotal += emitter.capacity;
        emitter.seed = word(id.data()) ^ word(id.data() + 4) ^ word(id.data() + 8) ^ word(id.data() + 12);
        const auto emitterBinding = std::find_if(emitterBindings.begin(), emitterBindings.end(), [&](const auto& item) { return item.first == id; });
        if (emitterBinding != emitterBindings.end()) {
            emitter.hasEmitterMatrix = true;
            emitter.emitterRows = emitterBinding->second;
        }
        auto binding = std::find_if(bindings.begin(), bindings.end(), [&](const auto& item) { return item.first == id; });
        if (binding != bindings.end()) {
            emitter.hasMatrix = true;
            emitter.matrixRows = binding->second;
        }
        const auto discontinuity = std::find_if(discontinuityBindings.begin(), discontinuityBindings.end(),
            [&](const auto& item) { return item.first == id; });
        if (discontinuity != discontinuityBindings.end()) {
            emitter.hasDiscontinuity = true;
            emitter.discontinuityRows = discontinuity->second;
            discontinuityBindings.erase(discontinuity);
        }
        auto burstBinding = std::find_if(burstBindings.begin(), burstBindings.end(), [&](const auto& item) { return item.id == id; });
        if (burstBinding != burstBindings.end()) {
            emitter.hasBurstTrigger = true;
            emitter.burstCountNode = burstBinding->countNode;
            emitter.burstValueNode = burstBinding->valueNode;
        }
        emitters.push_back(std::move(emitter));
    }
    if (!rateBindings.empty()) return fail(error, "GPU spawn rate requires an executable particle container");
    if (!discontinuityBindings.empty()) return fail(error, "GPU Owner Discontinuity requires an executable particle container");
    const auto sortGroups = draw_order::readGroups(renderConfig); // each Sort Group's Global Order
    const auto renderView = draw_order::readRenderView(renderConfig); // #128: the scope's Render View
    for (auto& emitter : emitters)
    {
        draw_order::resolve(emitter.sort, sortGroups);
        draw_order::inView(emitter.sort, renderView);
        emitter.bounds.view = renderView;
        for (auto& draw : emitter.topologyDraws)
        {
            draw_order::resolve(draw.sort, sortGroups);
            draw_order::inView(draw.sort, renderView);
            draw.bounds.view = renderView;
        }
    }
    result = readFluid2DPrograms(fluidPrograms, ids, bindings, fluids, error);
    if (result == Result::Ok) result = readFluid3DPrograms(volumePrograms, ids, bindings, volumes, error);
    if (result != Result::Ok) {
        return result;
    }
    // Local Field: Fluid 2D producers of ancestor scopes, and the scopes above this one (nearest first).
    auto ancestors = std::vector<NodeId>{};
    auto root = Dictionary{};
    if (!manifest.empty() && object(parseJson(manifest), root) && root.has("ancestorProducers"))
    {
        auto entries = Array{};
        if (!array(root, "ancestorProducers", entries)) return fail(error, "Invalid ancestor producers", Result::UnsupportedBinary);
        for (auto i = 0; i < entries.size(); ++i)
        {
            auto entry = Dictionary{};
            auto id = NodeId{};
            if (!object(entries[i], entry) || (text(entry, "kind") != "Fluid2D" && text(entry, "kind") != "Fluid3D") ||
                !nodeId(text(entry, "nodeId"), id) ||
                std::any_of(fluids.begin(), fluids.end(), [&](const auto& fluid) { return fluid.nodeId == id; }) ||
                std::any_of(volumes.begin(), volumes.end(), [&](const auto& volume) { return volume.nodeId == id; }))
                return fail(error, "Invalid or unsupported ancestor producer", Result::UnsupportedBinary);
            ancestors.push_back(id);
        }
        auto scopes = Array{};
        if (!ancestors.empty() && (!array(root, "parentScopes", scopes) || scopes.is_empty() || scopes.size() > 128))
            return fail(error, "Ancestor producers need their parent scopes", Result::UnsupportedBinary);
        for (auto i = 0; i < scopes.size(); ++i)
        {
            auto id = NodeId{};
            if (scopes[i].get_type() == Variant::NIL) { if (i != scopes.size() - 1) return fail(error, "Only the last parent scope is the root", Result::UnsupportedBinary); }
            else if (scopes[i].get_type() != Variant::STRING || !nodeId(String(scopes[i]), id)) return fail(error, "Invalid parent scope", Result::UnsupportedBinary);
            parentScopes.push_back(id);
        }
    }
    const auto visible = [&](const NodeId& producer) {
        return std::any_of(fluids.begin(), fluids.end(), [&](const auto& fluid) { return fluid.nodeId == producer; }) ||
            std::any_of(volumes.begin(), volumes.end(), [&](const auto& volume) { return volume.nodeId == producer; }) ||
            std::find(ancestors.begin(), ancestors.end(), producer) != ancestors.end();
    };
    for (const auto& emitter : emitters)
    {
        for (auto slot = 0u; slot < kLbMaxFlowResources; ++slot)
            if (emitter.fieldSlots[slot] && !visible(emitter.fieldProducers[slot]))
                return fail(error, "Field producer is not in this scope or an ancestor scope", Result::UnsupportedBinary);
    }
    if (!ids.empty()) {
        return fail(error, "GPU container snapshots contain unsupported or unclaimed node IDs",
            Result::UnsupportedBinary);
    }
    return Result::Ok;
}

} // namespace liberafx::godot_adapter::gpu_detail
