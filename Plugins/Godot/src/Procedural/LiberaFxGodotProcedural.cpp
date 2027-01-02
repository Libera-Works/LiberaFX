// Procedural resources (Procedural Model, Texture and Material) per scope (#139): Core reads and checks them with the
// render configuration (draw::RenderDescription::procedural); this file evaluates and uploads them.
#include "LiberaFxGodotProcedural.h"
#include "../Renderer/Sprite/LiberaFxGodotSprites.h"
#include "../Renderer/LiberaFxGodotSceneEnvironment.h"
#include "../Renderer/LiberaFxGodotSurface.h"
#include "LiberaFxGodotProceduralMesh.h"
#include "LiberaFxGodotProceduralGpu.h"
#include "LiberaFxGodotTextureAssets.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/object.hpp>
#include <deque>
#include <map>
#include "liberafx/engine/Procedural/LbProceduralCache.h"
#include "liberafx/engine/Procedural/LbVertexAnimation.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

namespace liberafx::godot_adapter {
namespace procedural_godot {
using namespace godot;
using Id = ribbon_adapter::Id;
using Input = procedural_adapter::Input;
struct ResourceDefinition
{
    std::uint64_t bytes = 0;
    procedural_adapter::Definition native;
    procedural_adapter::Identity identity; // constant resources only, textures included
    std::vector<std::string> textures; // the Procedural Texture in each slot of the material, or an empty id
    struct Fluid final { std::size_t slot = 0; draw::Id producer{}; draw::TextureOutput output{}; };
    std::vector<Fluid> fluids; // #488: the slots that show a fluid
    std::uint32_t normalMaps = 0; // #423: a bit for each slot that the program reads as a normal map
    Ref<Texture2D> file; // #357: the asset that shows a constant texture, or null; of an Engine Texture (#647) always there
    std::shared_ptr<const vertex_animation::Animation> animation; // #351
};
using Bindings = std::unordered_map<std::string, Ref<Texture2D>>;
static auto findFile(const draw::ProceduralResource& resource, const Bindings& bindings) -> Ref<Texture2D>
{
    if (resource.kind == draw::ProceduralKind::EngineTexture)
    {
        const auto picture = bindings.find(resource.path);
        return picture == bindings.end() ? Ref<Texture2D>{} : picture->second;
    }
    if (resource.kind != draw::ProceduralKind::Texture || resource.identity.empty() || bindings.empty()) return {};
    const auto key = textureAssetKey(resource.nodeId);
    auto found = bindings.find(key);
    if (found == bindings.end()) found = bindings.find(key + ":" + textureAssetContent(resource.identity));
    return found == bindings.end() ? Ref<Texture2D>{} : found->second;
}
struct Definition
{
    std::map<std::string, ResourceDefinition> resources;
};
// The procedural resources of a scope's render configuration, keyed by id text (sprites::idText).
static auto prepare(const host::EffectPlan& plan, std::size_t scope, std::uint32_t level, const Bindings& bindings, Definition& output) -> Result
{
    const auto& package = plan.package();
    auto shared = std::shared_ptr<const draw::RenderDescription>{};
    auto error = draw::DescribeError{};
    if (const auto read = plan.render(scope, level, shared, &error, false); read != Result::Ok)
    {
        UtilityFunctions::push_error(String("LiberaFX procedural resources: ") + String::utf8(error.message.c_str()));
        return read;
    }
    for (const auto& resource : shared->procedural)
    {
        auto item = ResourceDefinition{};
        item.native = resource.definition;
        item.identity = resource.identity;
        item.bytes = draw::countedBytes(resource);
        item.file = findFile(resource, bindings);
        item.normalMaps = resource.normalMaps;
        if (resource.kind == draw::ProceduralKind::EngineTexture && item.file.is_null())
        {
            UtilityFunctions::push_error(String("LIBERA FX: the texture '") + String::utf8(resource.path.c_str()) + "' of a Procedural Material is not in this project.");
            return Result::InvalidArgument;
        }
        for (auto slot = std::size_t{}; slot < resource.textures.size(); ++slot)
        {
            const auto& producer = resource.textures[slot];
            const auto output = resource.textureOutputs[slot];
            const auto fluid = output != draw::TextureOutput::ProceduralTexture;
            if (fluid) item.fluids.push_back({slot, producer, output});
            item.textures.push_back(fluid || producer == draw::Id{} ? std::string{} : sprites::idText(producer));
        }
        if (resource.kind == draw::ProceduralKind::VertexAnimation)
        {
            for (const auto& entry : package.vertexAnimations)
                if (entry.key == resource.animation) item.animation = entry.animation;
            if (!item.animation) return Result::InvalidBinary;
            item.identity.assign(resource.animation.begin(), resource.animation.end());
        }
        output.resources.emplace(sprites::idText(resource.nodeId), std::move(item));
    }
    return Result::Ok;
}
struct Resource
{
    // A material's pixel program: shared by every effect of the template while its inputs are constant (#300), else this
    // resource's own, uploaded when a value changes.
    std::shared_ptr<Ref<ImageTexture>> programTexture;
    bool sharedProgram = false;
    double localTime = 0;
    procedural_adapter::Identity key;
    std::array<std::shared_ptr<Resource>, LIBERA_PIXEL_MAX_TEXTURES> retainedDependencies;
    std::unique_ptr<procedural_adapter::Resource> native;
    std::unique_ptr<ProceduralMesh> mesh;
    std::unique_ptr<ProceduralPackageRenderer::ModelAnimation> animation; // #351: then there is no native
    std::uint64_t animationBytes = 0;
    // The evaluated texture. A material's is made on the first request (a texture that reads it): a draw that runs the program in its pixels never needs it (#300).
    std::unique_ptr<ProceduralGpu> gpu;
    Ref<Texture2D> file; // #357: the asset that shows the texture instead; then there is no gpu
    bool enginePicture = false; // #647: an Engine Texture: file alone, with sRGB values
    auto texture() const -> Ref<Texture2D> { return file.is_valid() ? file : gpu ? Ref<Texture2D>(gpu->texture()) : Ref<Texture2D>{}; }
    std::uint64_t revision = 0;
    std::array<std::uint64_t, LIBERA_PIXEL_MAX_TEXTURES> dependencies{};
};
// #351: the resting mesh and the texture that moves it, in the player's axes and units.
static auto makeAnimation(const vertex_animation::Animation& source, const CoordinateBasis& basis, Resource& resource) -> Result
{
    auto made = vertex_animation::Texture{};
    if (const auto result = vertex_animation::makeTexture(source, basis, made); result != Result::Ok) return result;
    const auto vertices = vertex_animation::restingMesh(source);
    auto view = LiberaProceduralModelView{};
    view.vertices = vertices.data(); view.indices = source.indices.data();
    view.vertexCount = static_cast<std::uint32_t>(vertices.size()); view.indexCount = static_cast<std::uint32_t>(source.indices.size());
    view.vertexRevision = view.indexRevision = 1;
    resource.mesh = std::make_unique<ProceduralMesh>();
    if (vertices.empty() || !resource.mesh->initialize(view, basis)) return Result::InvalidBinary;
    // The Compatibility renderer has no textures of 16 bit fractions: the same numbers as floats there.
    const auto* server = RenderingServer::get_singleton();
    const auto fractions = server && server->get_rendering_device();
    auto bytes = PackedByteArray{};
    bytes.resize(static_cast<std::int64_t>(made.texels.size() * (fractions ? sizeof(std::uint16_t) : sizeof(float))));
    if (fractions) std::memcpy(bytes.ptrw(), made.texels.data(), made.texels.size() * sizeof(std::uint16_t));
    else
    {
        auto* out = reinterpret_cast<float*>(bytes.ptrw());
        for (const auto texel : made.texels) *out++ = static_cast<float>(texel) / 65535.0f;
    }
    const auto image = Image::create_from_data(static_cast<int>(made.width), static_cast<int>(made.height), false,
        fractions ? Image::FORMAT_RGBA16 : Image::FORMAT_RGBAF, bytes);
    if (image.is_null()) return Result::InsufficientWork;
    auto animation = std::make_unique<ProceduralPackageRenderer::ModelAnimation>();
    animation->texture = ImageTexture::create_from_image(image);
    animation->boxMin = Vector3(made.boxMin[0], made.boxMin[1], made.boxMin[2]);
    animation->boxSize = Vector3(made.boxSize[0], made.boxSize[1], made.boxSize[2]);
    animation->frames = static_cast<float>(source.frames);
    animation->rowsPerFrame = static_cast<float>(made.rowsPerFrame);
    animation->loop = source.loop;
    animation->pieces = source.movement == vertex_animation::Movement::Pieces;
    resource.animationBytes = static_cast<std::uint64_t>(bytes.size()) + vertices.size() * sizeof(vertices[0]) + source.indices.size() * 4;
    resource.animation = std::move(animation);
    return Result::Ok;
}
static auto programImage(const std::vector<float>& rows) -> Ref<Image>
{
    const auto height = procedural::programTextureHeight(rows.size() / 4);
    auto bytes = PackedByteArray{}; bytes.resize(static_cast<std::int64_t>(procedural::kLbProgramTextureWidth * height * 16));
    procedural::programTexels(rows.data(), rows.size(), reinterpret_cast<float*>(bytes.ptrw()));
    return Image::create_from_data(static_cast<int>(procedural::kLbProgramTextureWidth), static_cast<int>(height), false, Image::FORMAT_RGBAF, bytes);
}
static void makeProgram(Resource& resource)
{
    const auto constant = procedural_adapter::constantProgram(resource.native->definition());
    if (constant.empty())
    {
        resource.programTexture = std::make_shared<Ref<ImageTexture>>(ImageTexture::create_from_image(programImage(resource.native->rows())));
        return;
    }
    static auto programs = procedural_adapter::StaticResourceCache<Ref<ImageTexture>>{};
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(constant.data());
    const auto key = procedural_adapter::Identity(bytes, bytes + constant.size() * sizeof(constant[0]));
    resource.sharedProgram = true;
    resource.programTexture = programs.find(key);
    if (resource.programTexture) return;
    resource.programTexture = std::make_shared<Ref<ImageTexture>>(ImageTexture::create_from_image(programImage(constant)));
    programs.insert(key, resource.programTexture);
}
// One texture of one pixel for every player while any holds it (#265: materials that agree batch; a texture is compared by identity). Held by
// the players only, so it goes with the last of them. kept: its id.
static auto onePixel(std::uint64_t& kept, const Color& color) -> Ref<ImageTexture>
{
    auto texture = Ref<ImageTexture>(Object::cast_to<ImageTexture>(ObjectDB::get_instance(kept)));
    if (texture.is_valid()) return texture;
    auto image = Image::create(1, 1, false, Image::FORMAT_RGBA8);
    image->fill(color);
    texture = ImageTexture::create_from_image(image);
    kept = texture->get_instance_id();
    return texture;
}
// What a material reads in place of a picture that is not there: of a fluid (#488) or of a Procedural Texture (#645).
static auto noPicture() -> Ref<ImageTexture>
{
    static auto kept = std::uint64_t{};
    return onePixel(kept, Color(0, 0, 0, 0));
}
// The evaluated texture of resource, made now when nothing asked before.
static auto ensureTexture(Resource& resource) -> bool
{
    if (resource.gpu || resource.file.is_valid()) return true;
    auto textures = ProceduralGpu::Textures{};
    for (auto i = std::size_t{}; i < textures.size(); ++i)
    {
        auto* dependency = resource.retainedDependencies[i].get();
        if (!dependency) continue;
        if (!ensureTexture(*dependency)) return false;
        textures[i] = dependency->texture();
    }
    auto gpu = std::make_unique<ProceduralGpu>(); auto error = String{};
    if (!gpu->initialize(resource.native->definition(), textures, error))
    {
        UtilityFunctions::push_error(error);
        return false;
    }
    // Evaluated already this frame (or constant): the texture catches up; from here on update keeps it.
    if (resource.revision != 0 && !gpu->update(resource.native->rows(), resource.localTime)) return false;
    resource.gpu = std::move(gpu);
    return true;
}
struct Scope
{
    const Definition* definition = nullptr;
    std::map<std::string, std::shared_ptr<Resource>> resources;
    Id container{};
    std::uint64_t instance = 0;
    double started = 0;
    std::uint64_t picture = 0; // #515: ScopePause::picture that its resources were made for, or 0
    bool visible = true;
    std::vector<EffectMemoryShare> memory; // of its resources; one that several scopes share counts once (#394)
};
}

struct ProceduralPackageRenderer::Impl
{
    procedural_godot::Definition rootDefinition;
    std::map<procedural_godot::Id, procedural_godot::Definition> templates;
    std::vector<std::unique_ptr<procedural_godot::Scope>> scopes;
    // #394: every draw asks for its scope in every frame, so an effect with many instances must not look through all of them.
    struct ScopeKey
    {
        procedural_godot::Id container{};
        std::uint64_t instance = 0;
        auto operator==(const ScopeKey& other) const -> bool { return instance == other.instance && container == other.container; }
    };
    struct ScopeHash
    {
        auto operator()(const ScopeKey& key) const noexcept -> std::size_t
        {
            auto hash = std::uint64_t{};
            std::memcpy(&hash, key.container.data(), sizeof(hash));
            return static_cast<std::size_t>((hash ^ key.instance) * 11400714819323198485ull >> 16);
        }
    };
    std::unordered_map<ScopeKey, procedural_godot::Scope*, ScopeHash> index; // the live scopes
    auto find(const procedural_godot::Id& container, std::uint64_t instance) const -> const procedural_godot::Scope*
    {
        const auto found = index.find({container, instance});
        return found == index.end() ? nullptr : found->second;
    }
    godot::Node3D* owner = nullptr;
    CoordinateBasis basis = CoordinateBasis::godot();
    godot::Ref<godot::ImageTexture> white;
    godot::Ref<godot::ImageTexture> black; // noPicture, once a material needs it
    FluidPicture fluidPicture;
    scene_environment::Fog fog; // in this frame
    SpawnableHost* host = nullptr;
    std::shared_ptr<KeptResources> kept;
    std::string effectName;
    auto create(const procedural_godot::Definition& definition, const procedural_godot::Id& container,
        std::uint64_t instance, double time, godot::String& error) -> Result;
};
using namespace procedural_godot;

auto ProceduralPackageRenderer::Impl::create(const Definition& definition, const Id& container,
    std::uint64_t instance, double time, godot::String& error) -> Result
{
    if (definition.resources.empty())
    {
        return Result::Ok;
    }
    if (!owner)
    {
        return Result::InsufficientWork;
    }
    auto scope = std::make_unique<Scope>(); scope->definition = &definition; scope->container = container;
    scope->instance = instance; scope->started = time;
    for (const auto& [id, data] : definition.resources) // #647: the materials below bind them
    {
        if (data.native.kind != LIBERA_PROCEDURAL_KIND_ENGINE_TEXTURE) continue;
        auto picture = std::make_shared<Resource>();
        picture->file = data.file;
        picture->enginePicture = true;
        picture->revision = 1;
        scope->resources.emplace(id, std::move(picture));
    }
    for (auto phase = 0u; phase < 4; ++phase) // the values of draw::ProceduralKind
    {
        for (const auto& [id, data] : definition.resources)
        {
            if (data.native.kind != phase)
            {
                continue;
            }
            static auto cache = procedural_adapter::StaticResourceCache<Resource>{};
            // #162: a model's vertices are converted into the player's basis, so the basis is part of its key.
            auto key = data.identity;
            if (!key.empty() && (phase == 0 || data.animation))
            {
                for (const auto axis : basis.axes) key.push_back(static_cast<std::uint8_t>(static_cast<std::int8_t>(axis)));
                const auto* units = reinterpret_cast<const std::uint8_t*>(&basis.unitsPerMetre);
                key.insert(key.end(), units, units + sizeof(basis.unitsPerMetre));
            }
            // #357: a texture that an asset shows, and a material that reads one, are shared only where the asset is the same.
            const auto addFile = [&key](std::uint8_t slot, const Ref<Texture2D>& file)
            {
                if (key.empty() || file.is_null()) return;
                const auto unique = static_cast<std::uint64_t>(file->get_instance_id());
                const auto* id = reinterpret_cast<const std::uint8_t*>(&unique);
                key.push_back(slot);
                key.insert(key.end(), id, id + sizeof(unique));
            };
            // No texture asset is kept: that may be of somebody else.
            auto files = data.file.is_valid();
            const auto keep = [&](const std::shared_ptr<Resource>& made)
            {
                if (made->key.empty() || !kept) return;
                if (!files) kept->keep(basis, made);
                else if (made->sharedProgram) kept->keep(basis, made->programTexture);
            };
            addFile(0xFF, data.file);
            for (auto slot = std::size_t{}; slot < data.textures.size(); ++slot)
                if (!data.textures[slot].empty())
                {
                    const auto& file = definition.resources.at(data.textures[slot]).file;
                    addFile(static_cast<std::uint8_t>(slot), file);
                    files |= file.is_valid();
                }
            if (auto shared = cache.find(key))
            {
                keep(shared);
                scope->resources.emplace(id, std::move(shared));
                continue;
            }
            auto retainedResource = std::make_shared<Resource>();
            auto& resource = *retainedResource;
            resource.key = key;
            resource.file = data.file;
            if (phase == 1 && resource.file.is_null() && !RenderingServer::get_singleton()->get_rendering_device())
            {
                resource.file = noPicture(); // #645: Core says what is left out
                if (const auto line = draw::pictureLeftOut(effectName, id, data.native.name, data.identity.empty()); !line.empty())
                    UtilityFunctions::push_warning(String("LIBERA FX: ") + String::utf8(line.c_str()));
            }
            if (data.animation)
            {
                if (const auto made = makeAnimation(*data.animation, basis, resource); made != Result::Ok) return made;
                cache.insert(key, retainedResource);
                keep(retainedResource);
                scope->resources.emplace(id, std::move(retainedResource));
                continue;
            }
            resource.native = std::make_unique<procedural_adapter::Resource>(data.native);
            const auto result = resource.native->initialize();
            if (result != LIBERA_OK)
            {
                return static_cast<Result>(result);
            }
            if (phase == 0)
            {
                auto view = LiberaProceduralModelView{}; // empty while its Point Set has no points: update makes the mesh
                resource.mesh = std::make_unique<ProceduralMesh>();
                if (resource.native->view(view) != LIBERA_OK || !resource.mesh->initialize(view, basis))
                {
                    return Result::InvalidBinary;
                }
            }
            else
            {
                for (auto i = std::size_t{}; i < data.textures.size(); ++i)
                {
                    if (data.textures[i].empty()) continue;
                    resource.retainedDependencies[i] = scope->resources.at(data.textures[i]);
                    if (!ensureTexture(*resource.retainedDependencies[i])) return Result::NotReady;
                }
                if (phase == 1 && !ensureTexture(resource)) return Result::NotReady;
                if (phase == 2) makeProgram(resource);
            }
            cache.insert(key, retainedResource);
            keep(retainedResource);
            scope->resources.emplace(id, std::move(retainedResource));
        }
    }
    for (const auto& [id, resource] : scope->resources)
    {
        auto why = std::string{};
        scope->memory.push_back(host->takeGraphicsMemory(definition.resources.at(id).bytes + resource->animationBytes,
            reinterpret_cast<std::uintptr_t>(resource.get()), effectName, &why));
        if (scope->memory.back()) continue;
        error = godot::String::utf8(why.c_str());
        return Result::InsufficientWork;
    }
    index[{container, instance}] = scope.get();
    scopes.push_back(std::move(scope));
    return Result::Ok;
}

ProceduralPackageRenderer::ProceduralPackageRenderer() : impl_(std::make_unique<Impl>()) {}
ProceduralPackageRenderer::~ProceduralPackageRenderer() = default;
auto ProceduralPackageRenderer::prepare(const host::EffectPlan& plan, const Bindings& textures) -> Result
{
    const auto& package = plan.package();
    const auto level = featureLevel(package); // #391
    auto result = procedural_godot::prepare(plan, 0, level, textures, impl_->rootDefinition);
    if (result != Result::Ok)
    {
        return result;
    }
    auto scope = std::size_t{};
    for (const auto& item : package.templates)
    {
        auto definition = Definition{}; result = procedural_godot::prepare(plan, ++scope, level, textures, definition);
        if (result != Result::Ok)
        {
            return result;
        }
        impl_->templates.emplace(item.containerId, std::move(definition));
    }
    return Result::Ok;
}
void ProceduralPackageRenderer::setKept(std::shared_ptr<KeptResources> kept) { impl_->kept = std::move(kept); }
void ProceduralPackageRenderer::setFluidPictures(FluidPicture pictures) { impl_->fluidPicture = std::move(pictures); }
auto ProceduralPackageRenderer::showsDye(const draw::Id& container, const std::string& resourceId) const -> bool
{
    const auto found = impl_->templates.find(container);
    const auto& definition = container == draw::Id{} || found == impl_->templates.end() ? impl_->rootDefinition : found->second;
    const auto resource = definition.resources.find(resourceId);
    return resource != definition.resources.end() && std::any_of(resource->second.fluids.begin(), resource->second.fluids.end(),
        [](const auto& fluid) { return fluid.output == draw::TextureOutput::FluidDye; });
}
void ProceduralPackageRenderer::prepareNothing(const SpawnablePackage& package)
{
    for (const auto& item : package.templates) impl_->templates.emplace(item.containerId, Definition{});
}
auto ProceduralPackageRenderer::attach(Node3D& owner, const CoordinateBasis& basis, SpawnableHost& host, const std::string& effectName, godot::String& error) -> Result
{
    impl_->owner = &owner;
    impl_->basis = basis;
    static auto white = std::uint64_t{};
    impl_->white = onePixel(white, Color(1, 1, 1, 1));
    impl_->host = &host;
    impl_->effectName = effectName;
    return impl_->create(impl_->rootDefinition, {}, 0, 0, error);
}
auto ProceduralPackageRenderer::handleEvent(const SpawnableHostEvent& event, godot::String& error) -> Result
{
    auto id = Id{}; std::copy_n(event.containerId, 16, id.begin());
    if (event.kind == SpawnableHostEventKind::Spawn)
    {
        const auto found = impl_->templates.find(id);
        return found == impl_->templates.end() ? Result::InvalidBinary : impl_->create(found->second, id, event.instanceId, event.time, error);
    }
    if (event.kind == SpawnableHostEventKind::Stop || event.kind == SpawnableHostEventKind::Destroy ||
        event.kind == SpawnableHostEventKind::ForceTerminated)
    {
        for (auto scope = impl_->scopes.begin(); scope != impl_->scopes.end();)
        {
            if (((*scope)->container == id && (*scope)->instance == event.instanceId) ||
                event.kind == SpawnableHostEventKind::ForceTerminated && event.instanceId == 0)
            {
                impl_->index.erase({(*scope)->container, (*scope)->instance});
                scope = impl_->scopes.erase(scope);
            }
            else
            {
                ++scope;
            }
        }
    }
    return Result::Ok;
}
auto ProceduralPackageRenderer::update(SpawnableHost& host, double time) -> Result
{
    if (impl_->owner && !impl_->scopes.empty()) impl_->fog = scene_environment::fog(*impl_->owner);
    for (auto& scope : impl_->scopes)
    {
        scope->visible = scope->instance != 0 || !host.rootFinished();
        if (!scope->visible)
        {
            continue;
        }
        const auto read = [&](const Id& source, double* values, std::uint8_t& width) -> LiberaResult
        {
            return static_cast<LiberaResult>(scope->instance == 0 ? host.rootValue(source.data(), values, width) :
                host.childValue(scope->container.data(), scope->instance, source.data(), values, width));
        };
        auto hostScope = SpawnableScope{};
        if (scope->instance != 0)
        {
            hostScope.kind = SpawnableScopeKind::Instance;
            std::copy(scope->container.begin(), scope->container.end(), hostScope.containerId);
            hostScope.instanceId = scope->instance;
        }
        const auto points = [&](std::uint32_t index, point_set::PointSet& set)
        {
            return host.pointSet(hostScope, index, set) == Result::Ok;
        };
        const auto pause = host.scopePause(hostScope); // #515
        if (pause.can) scope->started = pause.start;
        if (pause.picture != 0 && pause.picture == scope->picture) continue;
        scope->picture = pause.picture;
        const auto localTime = std::max(0.0, time - scope->started);
        for (auto phase = 0u; phase < 3; ++phase)
        {
            for (auto& [id, retainedResource] : scope->resources)
            {
                auto& resource = *retainedResource;
                const auto& definition = scope->definition->resources.at(id);
                if (definition.native.kind != phase)
                {
                    continue;
                }
                if (!resource.key.empty() && resource.revision != 0)
                {
                    continue;
                }
                auto dirty = false;
                const auto result = resource.native->update(read, localTime, dirty, points);
                if (const auto message = resource.native->takeMessage(); !message.empty())
                    UtilityFunctions::push_warning(String("LIBERA FX: ") + String::utf8(message.c_str()));
                resource.localTime = localTime;
                if (result != LIBERA_OK)
                {
                    return static_cast<Result>(result);
                }
                for (auto slot = std::size_t{}; slot < definition.textures.size(); ++slot)
                {
                    if (!definition.textures[slot].empty())
                    {
                        const auto revision = scope->resources.at(definition.textures[slot])->revision;
                        dirty = dirty || revision != resource.dependencies[slot]; resource.dependencies[slot] = revision;
                    }
                }
                if (!dirty)
                {
                    continue;
                }
                if (resource.mesh)
                {
                    auto view = LiberaProceduralModelView{};
                    if (resource.native->view(view) != LIBERA_OK || !resource.mesh->update(view))
                    {
                        return Result::InvalidBinary;
                    }
                }
                else if (resource.gpu && !resource.gpu->update(resource.native->rows(), localTime))
                {
                    return Result::NotReady;
                }
                if (resource.programTexture && !resource.sharedProgram)
                    (*resource.programTexture)->update(programImage(resource.native->rows()));
                ++resource.revision;
            }
        }
    }
    return Result::Ok;
}
auto ProceduralPackageRenderer::hasResources() const -> bool
{
    return !impl_->rootDefinition.resources.empty() || std::any_of(impl_->templates.begin(), impl_->templates.end(),
        [](const auto& item) { return !item.second.resources.empty(); });
}
// The parameters of a material with a Pixel Program. #593: made once, as a StringName from text looks in the engine's table.
// A name that the plugin keeps is never destroyed: at the end of the process the engine can be gone first. It is not one of the engine's
// "static" names either: those read the text inside this library, which a reload of the extension takes away.
struct PixelNames final
{
    godot::StringName pixelProgram{"pixel_program"};
    godot::StringName pixelCount{"pixel_count"};
    godot::StringName pixelOutput{"pixel_output"};
    godot::StringName pixelTime{"pixel_time"};
    godot::StringName pixelEmission{"pixel_emission"};
    godot::StringName pixelSurface{"pixel_surface"};
    godot::StringName liberaMetresPerUnit{"libera_metres_per_unit"};
    godot::StringName pictureSlots{"libera_picture_slots"};
    godot::StringName numberSlots{"libera_number_slots"};
    godot::StringName fog{"libera_fog"};
    godot::StringName fogHeight{"libera_fog_height"};
    std::deque<godot::StringName> textures; // a new one leaves the others where they are

    auto texture(std::size_t slot) -> const godot::StringName&
    {
        while (textures.size() <= slot)
            textures.emplace_back(godot::String("_Texture_") + godot::String::num_uint64(textures.size()));
        return textures[slot];
    }
};
static auto pixelNames() -> PixelNames&
{
    static auto& names = *new PixelNames();
    return names;
}
auto ProceduralPackageRenderer::bindMaterial(const std::uint8_t* container, std::uint64_t instance,
    const std::string& resourceId, const godot::Ref<godot::ShaderMaterial>& material, float* particleTime) const -> bool
{
    if (!impl_ || material.is_null())
    {
        return false;
    }
    auto target = procedural_godot::Id{};
    if (container)
    {
        std::memcpy(target.data(), container, target.size());
    }
    if (const auto* scope = impl_->find(target, instance))
    {
        const auto found = scope->resources.find(resourceId);
        if (found == scope->resources.end() || !found->second || !found->second->programTexture)
        {
            return false;
        }
        auto& names = pixelNames();
        const auto& resource = *found->second;
        const auto& definition = resource.native->definition();
        material->set_shader_parameter(names.pixelProgram, *resource.programTexture);
        material->set_shader_parameter(names.pixelCount, static_cast<int>(procedural::programCount(definition.pixel)));
        material->set_shader_parameter(names.pixelOutput, definition.pixel.output);
        // Zero when the program does not read it, so the time keeps no two materials apart.
        const auto time = resource.native->usesTime() ? resource.localTime : 0.0;
        if (particleTime) *particleTime = static_cast<float>(time);
        material->set_shader_parameter(names.pixelTime, particleTime && timePerParticle && resource.native->usesTime() ? -1.0 : time);
        material->set_shader_parameter(names.pixelEmission, definition.emission);
        material->set_shader_parameter(names.pixelSurface, procedural_adapter::surfaceValue(definition));
        if (definition.blend == procedural_adapter::Blend::Additive) // #647: the others have Godot's own fog
        {
            const auto fog = definition.receivesFog ? impl_->fog : scene_environment::Fog{};
            material->set_shader_parameter(names.fog, fog.distance);
            material->set_shader_parameter(names.fogHeight, fog.height);
        }
        // #162: Depth / Camera Fade read host-unit depths; the shader turns them into metres with the effect's basis.
        material->set_shader_parameter(names.liberaMetresPerUnit,
            impl_->basis.unitsPerMetre > 0.0 ? 1.0 / impl_->basis.unitsPerMetre : 1.0);
        auto pictures = 0, numbers = 0;
        const auto normalMaps = scope->definition->resources.at(resourceId).normalMaps;
        auto* server = godot::RenderingServer::get_singleton();
        for (auto slot = 0u; slot < resource.retainedDependencies.size(); ++slot)
        {
            const auto texture = resource.retainedDependencies[slot] ?
                resource.retainedDependencies[slot]->texture() : godot::Ref<godot::Texture2D>(impl_->white);
            if (resource.retainedDependencies[slot] && resource.retainedDependencies[slot]->enginePicture)
            {
                // #423: source_color reads the sRGB twin of a format that has one. Compatibility has none and no number to take back.
                if ((normalMaps >> slot & 1u) == 0) pictures |= 1 << slot;
                else if (server && texture.is_valid())
                {
                    const auto twin = server->texture_get_rd_texture(texture->get_rid(), true);
                    if (twin.is_valid() && twin != server->texture_get_rd_texture(texture->get_rid())) numbers |= 1 << slot;
                }
            }
            material->set_shader_parameter(names.texture(slot), texture);
        }
        material->set_shader_parameter(names.pictureSlots, pictures);
        material->set_shader_parameter(names.numberSlots, numbers);
        for (const auto& fluid : scope->definition->resources.at(resourceId).fluids)
        {
            auto picture = impl_->fluidPicture ? impl_->fluidPicture(fluid.producer, target, instance, fluid.output) : godot::Ref<godot::Texture2D>{};
            if (picture.is_null())
            {
                if (impl_->black.is_null()) impl_->black = procedural_godot::noPicture(); // no flow and no colour: white would be a wind
                picture = impl_->black;
            }
            material->set_shader_parameter(names.texture(fluid.slot), picture);
        }
        return true;
    }
    return false;
}

auto ProceduralPackageRenderer::resolveModelMesh(const std::uint8_t* container, std::uint64_t instance,
    const std::string& resourceId, godot::Ref<godot::Mesh>& mesh) const -> bool
{
    if (!impl_) return false;
    auto target = procedural_godot::Id{};
    if (container) std::memcpy(target.data(), container, target.size());
    if (const auto* scope = impl_->find(target, instance))
    {
        const auto found = scope->resources.find(resourceId);
        if (found == scope->resources.end() || !found->second || !found->second->mesh) return false;
        mesh = found->second->mesh->mesh();
        return mesh.is_valid();
    }
    return false;
}

auto ProceduralPackageRenderer::modelAnimation(const std::uint8_t* container, std::uint64_t instance,
    const std::string& resourceId) const -> const ModelAnimation*
{
    if (!impl_) return nullptr;
    auto target = procedural_godot::Id{};
    if (container) std::memcpy(target.data(), container, target.size());
    const auto* scope = impl_->find(target, instance);
    if (!scope) return nullptr;
    const auto found = scope->resources.find(resourceId);
    return found == scope->resources.end() || !found->second ? nullptr : found->second->animation.get();
}

void ProceduralPackageRenderer::ModelAnimation::bind(const godot::Ref<godot::ShaderMaterial>& material) const
{
    material->set_shader_parameter("animation_texture", texture);
    material->set_shader_parameter("animation_box_min", boxMin);
    material->set_shader_parameter("animation_box_size", boxSize);
    material->set_shader_parameter("animation_frames", frames);
    material->set_shader_parameter("animation_rows", rowsPerFrame);
    material->set_shader_parameter("animation_loops", loop);
    material->set_shader_parameter("animation_pieces", pieces);
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
auto ProceduralPackageRenderer::testModelMeshes() const -> std::vector<godot::Ref<godot::Mesh>>
{
    auto meshes = std::vector<godot::Ref<godot::Mesh>>{};
    if (!impl_) return meshes;
    for (const auto& scope : impl_->scopes)
    {
        for (const auto& [id, resource] : scope->resources)
        {
            if (resource && resource->mesh) meshes.push_back(resource->mesh->mesh());
        }
    }
    return meshes;
}
#endif

auto ProceduralPackageRenderer::resolveMaterialFormat(const std::uint8_t* container, std::uint64_t instance,
    const std::string& resourceId, procedural_adapter::Blend& blend, bool& doubleSided, bool* readsLodFade,
    bool* readsNormal) const -> bool
{
    if (!impl_) return false;
    auto target = procedural_godot::Id{};
    if (container) std::memcpy(target.data(), container, target.size());
    if (const auto* scope = impl_->find(target, instance))
    {
        const auto found = scope->resources.find(resourceId);
        if (found == scope->resources.end() || !found->second || !found->second->native) return false;
        if (readsLodFade) *readsLodFade |= procedural_adapter::readsLodFade(found->second->native->definition()); // #285
        if (readsNormal) *readsNormal |= procedural_adapter::readsNormal(found->second->native->definition()); // #501
        const auto& definition = found->second->native->definition();
        blend = definition.receivesFog ? definition.blend : surface::withoutFog(definition.blend);
        doubleSided = found->second->native->definition().doubleSided;
        return true;
    }
    return false;
}
}
