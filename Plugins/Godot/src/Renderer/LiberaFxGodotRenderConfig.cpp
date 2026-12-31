// #139: a scope's render configuration through Core. liberafx::draw::describeRender reads the JSON and applies the
// engine-neutral rules (targets, Sort Groups, bounds, Render Graph outputs, the Material pin merge, ribbons); this
// file turns its descriptions into Godot draws: it resolves meshes, materials and textures from the player's
// bindings and rejects what Godot cannot draw.
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotRenderTarget.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::godot_adapter {

namespace render_detail {

auto sameId(const std::array<std::uint8_t, 16>& left,
            const std::uint8_t* right) -> bool
{
    return std::memcmp(left.data(), right, left.size()) == 0;
}

auto toReal(double value, godot::real_t& out) -> bool
{
    if (!std::isfinite(value) ||
        std::abs(value) > static_cast<double>(std::numeric_limits<godot::real_t>::max())) {
        return false;
    }
    out = static_cast<godot::real_t>(value);
    return std::isfinite(static_cast<double>(out));
}

}

namespace {

auto text(const std::string& value) -> godot::String
{
    return godot::String::utf8(value.c_str());
}

auto whiteTexture() -> godot::Ref<godot::Texture2D>
{
    auto image = godot::Image::create(1, 1, false, godot::Image::FORMAT_RGBA8);
    image->fill(godot::Color(1, 1, 1, 1));
    return godot::ImageTexture::create_from_image(image);
}

template <class Bindings>
auto find(const Bindings& bindings, const std::string& path) -> typename Bindings::mapped_type
{
    const auto found = bindings.find(path);
    return found == bindings.end() ? typename Bindings::mapped_type{} : found->second;
}

// A Core input as the renderer's (a graph value read each frame when connected, else its defaults).
template <class Out>
void copyInput(const draw::Input& in, Out& out)
{
    out.sourceNodeId = in.source.value_or(draw::Id{});
    out.connected = in.source.has_value();
    out.defaults = in.defaults;
    out.width = static_cast<std::uint8_t>(in.width);
    out.sourceComponent = static_cast<std::uint8_t>(in.sourceComponent);
}

// A draw's place: its target (layer: drawn through a Render Texture slot's layer view, #132), its Draw Stack key
// (sort-order.md) and its package bounds (bounds.md), in the scope's Render View (#128).
auto place(const draw::Draw& described, const godot::String& view, bool layer, render_targets::Target& target,
    draw_order::Key& sort, bounds::Box& box) -> bool
{
    if (!render_targets::fromCore(described.target, layer, target)) return false;
    sort = draw_order::fromCore(described.target, view);
    box = bounds::fromCore(described.bounds, view);
    return true;
}

} // namespace

auto PackageRenderRenderer::readDraws(const host::EffectPlan& plan, std::size_t scope, std::uint32_t featureLevel,
    const MeshBindings& meshBindings, const TextureBindings& textureBindings,
    const MaterialBindings& materialBindings, std::vector<Draw>& out, std::vector<CpuParticleDraw>& cpuParticles,
    const std::vector<GeneratedGpuDrawTexture>* generated, godot::String& renderView,
    godot::PackedStringArray& unmerged, MissingRenderers& missing, godot::String& problem) -> Result
{
    out.clear();
    cpuParticles.clear();
    renderView = "Game";
    auto shared = std::shared_ptr<const draw::RenderDescription>{};
    auto error = draw::DescribeError{};
    if (const auto read = plan.render(scope, featureLevel, shared, &error, false); read != Result::Ok)
    {
        godot::UtilityFunctions::push_error(godot::String("LiberaFX render configuration: ") + text(error.message));
        return read;
    }
    const auto& description = *shared;
    const auto view = draw_order::renderView(description.renderView); // #128: every draw's key carries the scope's view
    const auto levels = lod_views::share(description.levels); // #146/#185: every draw's key names its quality / LOD entry
    auto draws = std::vector<Draw>{};
    auto particles = std::vector<CpuParticleDraw>{};
    auto gpu = std::shared_ptr<const gpu_payload::ScopePayload>{}; // what is wrong with it, the GPU part says
    const auto gpuParticles = plan.gpu(scope, featureLevel, gpu, nullptr) == Result::Ok && gpu && !gpu->programs.empty();
    for (const auto& described : description.draws)
    {
        auto result = Result::Ok;
        if (const auto reason = text(described.unmerged); !reason.is_empty() && !unmerged.has(reason)) unmerged.append(reason); // #300
        if (described.kind == draw::Kind::RadialBlur) continue; // #556: SpawnableHost::radialBlurPoints gives its places
        if (described.kind == draw::Kind::Ribbon)
        {
            draws.emplace_back();
            result = readRibbon(described, view, textureBindings, materialBindings, generated, draws.back());
            draws.back().sort.levels = {levels, described.target.levels};
        }
        else if (described.kind == draw::Kind::Sprite || described.kind == draw::Kind::Model ||
            described.kind == draw::Kind::Metaball || described.kind == draw::Kind::Decal || described.kind == draw::Kind::Light)
        {
            particles.emplace_back();
            auto& particle = particles.back();
            result = described.kind == draw::Kind::Sprite
                ? readCpuSprite(described, textureBindings, materialBindings, particle)
                : described.kind == draw::Kind::Model
                ? readCpuModel(described, meshBindings, textureBindings, materialBindings, generated, particle)
                : described.kind == draw::Kind::Light
                ? readCpuLight(described, particle)
                : described.kind == draw::Kind::Decal
                ? readCpuDecal(described, textureBindings, materialBindings, generated, particle)
                : readCpuMetaball(described, textureBindings, materialBindings, generated, particle);
            if (result == Result::Ok) result = material_parameters::check(described.materialParameters, problem); // #300
            if (result == Result::Ok && !described.materialParameters.empty())
            {
                particle.materialParameters = described.materialParameters;
                const auto& model = particle.modelDraw;
                const auto mesh = particle.model ? find(meshBindings, model.assetIdentity) : godot::Ref<godot::Mesh>{};
                auto reads = material_parameters::reads(particle.material.engine) ||
                    (particle.engineMaterialOnProcedural() && material_parameters::reads(model.materials.at(0)));
                for (auto slot = 0; mesh.is_valid() && slot < mesh->get_surface_count(); ++slot)
                {
                    const auto bound = model.materials.find(slot);
                    reads |= material_parameters::reads(bound != model.materials.end() ? bound->second : mesh->surface_get_material(slot));
                }
                material_parameters::noteUnread((particle.proceduralModel.empty() && !particle.proceduralOnEngineModel()) || particle.engineMaterialOnProcedural() ? described.materialParameters
                        : material_parameters::withoutOwn(described.materialParameters), reads,
                    described.model ? described.model->assetPath : described.material,
                    described.model ? described.model->materials : described.materials, unmerged);
            }
            // Under a Render Texture target, sprites with the default or a Procedural Material draw into the slot
            // with the RenderTargetSprite pass (#131); models, metaballs and Engine Material sprites draw through
            // the slot's layer view (#132).
            const auto layer = described.kind != draw::Kind::Sprite || particle.material.kind == sprites::MaterialKind::Engine;
            if (result == Result::Ok && !place(described, view, layer, particle.target, particle.sort, particle.bounds))
                result = Result::InvalidBinary;
            particle.sort.levels = {levels, described.target.levels};
            particle.mayShareBatch = draw::mayShareBatch(description, static_cast<std::size_t>(&described - description.draws.data()), gpuParticles);
        }
        // #302 a project's own renderer: nothing registers one in Godot yet, so its draw is left out, counted and named.
        else if (described.kind == draw::Kind::Project && described.project)
        {
            const auto name = text(described.project->name);
            if (!missing.names.has(name)) missing.names.append(name);
            ++missing.draws;
        }
        // Debug draws are preview-only and described only on request: Godot playbacks keep none.
        else if (described.kind != draw::Kind::DebugText && described.kind != draw::Kind::DebugModel)
        {
            godot::UtilityFunctions::push_error("LiberaFX render configuration: unknown renderer kind ",
                static_cast<std::int64_t>(described.kind)); // #302: never left out without a word
            return Result::UnsupportedBinary;
        }
        if (result != Result::Ok) {
            return result;
        }
    }
    out = std::move(draws);
    cpuParticles = std::move(particles);
    renderView = view;
    return Result::Ok;
}

// What every CPU particle renderer shares: its node id, the system whose particles it draws, its Render Graph with the output offsets Core checked, and
// its Draw Matrix rows.
auto PackageRenderRenderer::readCpuCommon(const draw::Draw& described, CpuParticleDraw& draw) -> Result
{
    draw.nodeId = described.nodeId;
    draw.systemNodeId = described.systemNodeId;
    draw.renderGraph = described.renderGraph;
    draw.sortMode = described.sortMode; // #168
    draw.sortMethod = described.sortMethod; // #226
    draw.sortResolution = described.sortResolution;
    if (!draw.renderGraph) return Result::InvalidBinary;
    for (auto slot = 0u; slot < draw.renderSlots.size(); ++slot)
        if (described.renderSlots[slot] >= 0) draw.renderSlots[slot] = static_cast<std::uint32_t>(described.renderSlots[slot]);
    if (described.drawMatrix) draw.drawRows.assign(described.drawMatrix->begin(), described.drawMatrix->end());
    draw.viewDependent = described.viewDependent; // #285, sprites and models alike
    return Result::Ok;
}

// A CPU sprite: its Render Graph (position, right, up, size, color), its material (sprite-materials.md), its sprite
// timeline and frame blending, and its Procedural Material's custom slots.
auto PackageRenderRenderer::readCpuSprite(const draw::Draw& described, const TextureBindings& textureBindings,
    const MaterialBindings& materialBindings, CpuParticleDraw& draw) -> Result
{
    if (const auto read = readCpuCommon(described, draw); read != Result::Ok) return read;
    draw.drawScale = described.drawScale;
    draw.frameBlend = described.frameBlend;
    if (const auto& animation = described.spriteAnimation)
    {
        // Godot's sprite timeline limits: 32 parts per frame, 1.2 million values.
        if (animation->partCount > 32 || animation->values.size() > 1'200'000 ||
            draw.spriteAnimation.configure(animation->values.data(), animation->values.size(), animation->partCount) !=
                Result::Ok)
            return Result::InvalidBinary;
        draw.hasSpriteAnimation = true;
    }
    auto source = sprites::materialSource(described);
    source.soft = described.soft; // #219
    const auto result = prepareSpriteMaterial(source, textureBindings, materialBindings, draw.material);
    if (result != Result::Ok) return result;
    draw.proceduralMaterial = draw.material.procedural;
    // #151 fix 2b: the Render Graph as a GPU program, when Core compiled one (gpuRenderFallback says why not).
    if (described.gpuRenderGraph && described.gpuRenderGraph->program)
        draw.gpuProgram = std::make_shared<const liberafx::draw::CpuSpriteGpuProgram>(*described.gpuRenderGraph);
    for (const auto slot : described.materialCustomSlots)
    {
        if (slot < 0 || slot >= 1000000) return Result::InvalidBinary;
        draw.materialCustomSlots.push_back(static_cast<std::uint32_t>(slot));
    }
    return Result::Ok;
}

// A CPU model renderer: its Render Graph (position, axes, scale, color) and its model (Core applied the card's
// Material pin), or the procedural scope's mesh for a Procedural Model.
auto PackageRenderRenderer::readCpuModel(const draw::Draw& described, const MeshBindings& meshBindings,
    const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
    const std::vector<GeneratedGpuDrawTexture>* generated, CpuParticleDraw& draw) -> Result
{
    draw.model = true;
    if (const auto read = readCpuCommon(described, draw); read != Result::Ok) return read;
    if (described.proceduralModel)
    {
        // The procedural scope's mesh, coloured by its Procedural Material (or white), or drawn with an Engine Material (#380).
        draw.proceduralModel = sprites::idText(*described.proceduralModel);
        if (described.proceduralMaterial) draw.proceduralMaterial = sprites::idText(*described.proceduralMaterial);
        if (!described.model || described.model->materials.empty()) return Result::Ok;
        if (described.proceduralMaterial) return Result::InvalidBinary;
        draw.modelDraw.nodeId = described.nodeId;
        return readModelMaterials(*described.model, 1, {}, textureBindings, materialBindings, generated, draw.modelDraw);
    }
    if (!described.model) return Result::InvalidBinary;
    if (described.proceduralMaterial) // #380: on every surface of the engine's mesh, in place of its own materials
    {
        if (!described.model->materials.empty()) return Result::InvalidBinary;
        draw.proceduralMaterial = sprites::idText(*described.proceduralMaterial);
    }
    // #285 stage 2: the Render Graph as a GPU program for the MultiMesh route, when Core compiled one.
    if (described.gpuRenderGraph && described.gpuRenderGraph->program)
        draw.gpuProgram = std::make_shared<const liberafx::draw::CpuSpriteGpuProgram>(*described.gpuRenderGraph);
    // The model draw goes by the renderer's node id, the target of its generated textures.
    return readModel(*described.model, described.nodeId, meshBindings, textureBindings, materialBindings, generated,
        draw.modelDraw);
}

// A model with its materials: the bound mesh, its material overrides by surface, the shader parameters its textures
// and material inputs set (checked against the shaders' uniforms) and Fluid 2D outputs bound to it.
auto PackageRenderRenderer::readModel(const draw::Model& model, const draw::Id& nodeId, const MeshBindings& meshBindings,
    const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
    const std::vector<GeneratedGpuDrawTexture>* generated, Draw& draw) -> Result
{
    draw = Draw{};
    draw.nodeId = nodeId;
    draw.assetIdentity = model.assetPath;
    if (draw.assetIdentity.empty() || draw.assetIdentity.size() > 512) {
        return Result::InvalidBinary;
    }
    const auto mesh = find(meshBindings, draw.assetIdentity);
    if (!mesh.is_valid()) {
        return Result::InvalidArgument;
    }
    return readModelMaterials(model, mesh->get_surface_count(), mesh, textureBindings, materialBindings, generated, draw);
}

auto PackageRenderRenderer::readModelMaterials(const draw::Model& model, std::int32_t surfaces, const godot::Ref<godot::Mesh>& mesh,
    const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
    const std::vector<GeneratedGpuDrawTexture>* generated, Draw& draw) -> Result
{
    if (generated)
    {
        for (const auto& binding : *generated)
            if (binding.nodeId == draw.nodeId) draw.generatedTextures.push_back(binding);
    }
    // A model has no main texture to replace.
    if (std::any_of(draw.generatedTextures.begin(), draw.generatedTextures.end(),
            [](const auto& binding) { return binding.mainTexture; }))
        return Result::InvalidBinary;
    const auto hasSlot = [surfaces](std::int32_t slot) { return slot >= 0 && slot < surfaces; };
    for (const auto& item : model.materials) {
        if (!hasSlot(item.slot) || item.path.empty()) {
            return Result::InvalidBinary;
        }
        const auto material = find(materialBindings, item.path);
        if (!material.is_valid()) {
            return Result::InvalidArgument;
        }
        if (!draw.materials.emplace(item.slot, material).second) {
            return Result::InvalidBinary;
        }
    }
    const auto addParameter = [&](std::int32_t surface, std::int32_t association, std::int32_t index,
                                  const std::string& name, const Input& input,
                                  const godot::Ref<godot::Texture2D>& texture) -> Result {
        if (!hasSlot(surface) || name.empty()) {
            return Result::InvalidBinary;
        }
        if (association != 2 || index != -1) {
            return Result::UnsupportedBinary;
        }
        auto override = draw.materials.find(surface);
        auto material = override != draw.materials.end()
            ? override->second : mesh.is_valid() ? mesh->surface_get_material(surface) : godot::Ref<godot::Material>{};
        auto shaderMaterial = godot::Ref<godot::ShaderMaterial>(material);
        if (shaderMaterial.is_null()) {
            return Result::InvalidArgument;
        }
        auto shader = shaderMaterial->get_shader();
        if (shader.is_null() || shader->get_mode() != godot::Shader::MODE_SPATIAL) {
            return Result::InvalidArgument;
        }
        const auto uniformName = godot::StringName(text(name));
        auto type = godot::Variant::NIL;
        auto uniforms = shader->get_shader_uniform_list();
        for (auto i = 0; i < uniforms.size(); ++i) {
            const auto uniform = godot::Dictionary(uniforms[i]);
            const auto declared = uniform.get("name", godot::Variant{});
            const auto declaredType = uniform.get("type", godot::Variant{});
            if ((declared.get_type() == godot::Variant::STRING || declared.get_type() == godot::Variant::STRING_NAME) &&
                declaredType.get_type() == godot::Variant::INT && godot::StringName(declared) == uniformName) {
                type = static_cast<godot::Variant::Type>(static_cast<std::int64_t>(declaredType));
                break;
            }
        }
        if ((texture.is_valid() && type != godot::Variant::OBJECT) ||
            (!texture.is_valid() && input.width == 1 && type != godot::Variant::FLOAT) ||
            (!texture.is_valid() && input.width == 4 && type != godot::Variant::VECTOR4 &&
                type != godot::Variant::COLOR)) {
            return Result::InvalidArgument;
        }
        if (std::any_of(draw.parameters.begin(), draw.parameters.end(), [&](const auto& parameter) {
            return parameter.slot == surface && parameter.name == uniformName;
        })) {
            return Result::InvalidBinary;
        }
        draw.materials.try_emplace(surface, material);
        draw.parameters.push_back({surface, uniformName, input, texture, type});
        return Result::Ok;
    };
    for (const auto& item : model.textures) {
        if (item.path.empty()) {
            continue;
        }
        const auto texture = find(textureBindings, item.path);
        if (!texture.is_valid()) {
            return Result::InvalidArgument;
        }
        if (const auto result = addParameter(item.slot, item.association, item.index, item.name, {}, texture);
            result != Result::Ok) {
            return result;
        }
    }
    // Generated textures: a white stand-in until the producer's output is bound per scope (makeCpuModelRenderable).
    for (const auto& binding : draw.generatedTextures)
    {
        const auto result = addParameter(binding.slot, binding.association, binding.index,
            binding.name.utf8().get_data(), {}, whiteTexture());
        if (result != Result::Ok) {
            return result;
        }
    }
    for (const auto& item : model.inputs) {
        auto input = Input{};
        copyInput(item, input);
        if (item.parameter) {
            // A scalar sets a float uniform, a vector a vec4 or colour.
            if (item.parameter->vector ? input.width != 4 : input.width != 1) {
                return Result::InvalidBinary;
            }
            const auto& parameter = *item.parameter;
            if (const auto result = addParameter(parameter.slot, parameter.association, parameter.index, parameter.name,
                    input, {}); result != Result::Ok) {
                return result;
            }
            continue;
        }
        // Placement (position, rotation, scale) comes from the renderer's Render Graph. Models take no tint: only
        // the unconnected white default is accepted.
        if (item.id == "tint") {
            if (input.width != 4 || input.connected || input.defaults != std::array<double, 4>{1, 1, 1, 1}) {
                return Result::UnsupportedBinary;
            }
        } else if (item.id != "position" && item.id != "rotation" && item.id != "scale") {
            return Result::UnsupportedBinary;
        }
    }
    return Result::Ok;
}

// A Ribbon renderer: its place, its texture (bound, generated or a procedural plane's stand-in), Core's ribbon
// definition, and its host material (slot 0) with the textures and material inputs it sets.
auto PackageRenderRenderer::readRibbon(const draw::Draw& described, const godot::String& view,
    const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
    const std::vector<GeneratedGpuDrawTexture>* generated, Draw& draw) -> Result
{
    draw = Draw{};
    draw.ribbon = true;
    draw.nodeId = described.nodeId;
    // Under a Render Texture target it draws through the slot's layer view (#132).
    if (!place(described, view, true, draw.target, draw.sort, draw.bounds)) {
        return Result::InvalidBinary;
    }
    draw.assetIdentity = described.material;
    if (draw.assetIdentity.empty() || draw.assetIdentity.size() > 512 || !described.ribbon) {
        return Result::InvalidBinary;
    }
    if (generated)
    {
        for (const auto& binding : *generated)
            if (binding.nodeId == draw.nodeId) draw.generatedTextures.push_back(binding);
    }
    const auto generatedMain = std::any_of(draw.generatedTextures.begin(), draw.generatedTextures.end(),
        [](const auto& binding) { return binding.mainTexture; });
    auto texture = godot::Ref<godot::Texture2D>{};
    if (draw.assetIdentity == "builtin:generated-texture")
    {
        // A Fluid 2D output, bound per scope (makeRenderable): white until then.
        if (!generatedMain) return Result::InvalidBinary;
        texture = whiteTexture();
    }
    else if (generatedMain)
    {
        return Result::InvalidBinary;
    }
    else if (draw.assetIdentity == "builtin:procedural-texture" || draw.assetIdentity == "builtin:procedural-material" ||
             draw.assetIdentity == "builtin:engine-material" || draw.assetIdentity == "builtin:default-ribbon")
    {
        // #181: the look is the Material pin (procedural, engine, or the built-in vertex-coloured ribbon); the
        // procedural resource's texture replaces the white one on update.
        texture = whiteTexture();
    }
    else
    {
        texture = find(textureBindings, draw.assetIdentity);
    }
    if (described.proceduralTexture) draw.proceduralTexture = sprites::idText(*described.proceduralTexture);
    if (described.proceduralMaterial) draw.proceduralMaterial = sprites::idText(*described.proceduralMaterial);
    if (!texture.is_valid() || texture->get_width() <= 0 || texture->get_height() <= 0)
    {
        godot::UtilityFunctions::push_error(godot::String("Ribbon texture is unbound or invalid: ") + text(draw.assetIdentity));
        return Result::InvalidArgument;
    }
    auto error = godot::String{};
    draw.ribbonViewDependent = described.viewDependent; // #285
    draw.ribbonPicture = described.showsPicture();
    if (!RibbonRenderer::prepare(*described.ribbon, texture, draw.ribbonDefinition, error))
    {
        godot::UtilityFunctions::push_error(error);
        return Result::InvalidBinary;
    }
    draw.ribbonTexture = texture;
    for (const auto& item : described.materials) // Core allows one slot
    {
        if (item.slot != 0 || item.path.empty()) return Result::InvalidBinary;
        const auto material = find(materialBindings, item.path);
        if (!material.is_valid()) return Result::InvalidArgument;
        draw.materials.emplace(0, material);
    }
    const auto hostMaterial = draw.materials.find(0);
    const auto shaderMaterial = hostMaterial != draw.materials.end()
        ? godot::Ref<godot::ShaderMaterial>(hostMaterial->second)
        : godot::Ref<godot::ShaderMaterial>{};
    for (const auto& item : described.textures)
    {
        if (item.slot != 0) return Result::InvalidBinary;
        if (item.path.empty()) continue;
        const auto bound = find(textureBindings, item.path);
        if (!bound.is_valid() || shaderMaterial.is_null()) return Result::InvalidArgument;
        auto parameter = Draw::Parameter{};
        parameter.name = godot::StringName(text(item.name));
        parameter.texture = bound;
        parameter.type = godot::Variant::OBJECT;
        draw.parameters.push_back(std::move(parameter));
    }
    // Material inputs set host material parameters each update; the ribbon's own inputs are in its definition.
    for (const auto& item : described.inputs)
    {
        if (!item.parameter) continue;
        if (shaderMaterial.is_null()) return Result::InvalidArgument;
        if (item.parameter->slot != 0 || (item.width != 1 && item.width != 4)) return Result::InvalidBinary;
        auto parameter = Draw::Parameter{};
        parameter.name = godot::StringName(text(item.parameter->name));
        copyInput(item, parameter.input);
        parameter.type = item.width == 1 ? godot::Variant::FLOAT : godot::Variant::VECTOR4;
        draw.parameters.push_back(std::move(parameter));
    }
    return Result::Ok;
}

auto PackageRenderRenderer::prepareSpriteMaterial(const sprites::MaterialSource& renderer,
    const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
    sprites::MaterialChoice& choice) -> Result
{
    return sprites::readMaterial(renderer,
        [&](const godot::String& path) { return find(textureBindings, path.utf8().get_data()); },
        [&](const godot::String& path) { return find(materialBindings, path.utf8().get_data()); }, choice);
}

auto PackageRenderRenderer::uuidString(const std::uint8_t* bytes) -> godot::String
{
    auto id = draw::Id{};
    std::copy(bytes, bytes + id.size(), id.begin());
    return text(sprites::idText(id));
}

} // namespace liberafx::godot_adapter
