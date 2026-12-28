// #295 live instances of GPU Sprite / Model renderers (LiberaFxGodotGpuLive.h, docs/design/gpu-children.md §9).
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotShaderCache.h"
#include "Shaders/LiberaGpuLiveInstances.h"

#include <godot_cpp/variant/callable_custom.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <unordered_map>

namespace liberafx::godot_adapter::gpu_detail {
using namespace godot;
using namespace gpu_runtime_detail;

namespace {

// Main thread. Godot makes an indirect MultiMesh's commands (the index counts) when its mesh is set, not when the mesh
// changes in place, so each drawn model mesh is watched once: one connection per mesh, whatever draws it.
struct WatchedMesh {
    std::uint32_t revision = 1;
    bool lods = false;
    bool warned = false; // #386
    Callable changed;
};
std::unordered_map<std::uint64_t, WatchedMesh> watchedMeshes;
bool liveDraw = true; // setGpuLiveDraw

class MeshChanged final : public CallableCustom {
public:
    explicit MeshChanged(std::uint64_t mesh) : mesh_(mesh) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX model mesh changed"; }
    CompareEqualFunc get_compare_equal_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a == b; }; }
    CompareLessFunc get_compare_less_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a < b; }; }
    bool is_valid() const override { return true; }
    ObjectID get_object() const override { return ObjectID{}; }
    void call(const Variant**, int, Variant&, GDExtensionCallError& error) const override
    {
        error.error = GDEXTENSION_CALL_OK;
        if (const auto found = watchedMeshes.find(mesh_); found != watchedMeshes.end()) ++found->second.revision;
    }

private:
    std::uint64_t mesh_;
};

// Whether a mesh has LOD index buffers. Only an ArrayMesh can; its surfaces are read once per mesh.
auto hasLods(const Ref<Mesh>& mesh) -> bool
{
    auto* server = RenderingServer::get_singleton();
    if (!server || !Object::cast_to<ArrayMesh>(mesh.ptr())) return false;
    for (auto surface = 0; surface < mesh->get_surface_count(); ++surface)
        if (!Array(server->mesh_get_surface(mesh->get_rid(), surface).get("lods", Array{})).is_empty()) return true;
    return false;
}

auto watch(const Ref<Mesh>& mesh) -> WatchedMesh&
{
    const auto id = static_cast<std::uint64_t>(mesh->get_instance_id());
    if (const auto found = watchedMeshes.find(id); found != watchedMeshes.end()) return found->second;
    // Meshes that are gone leave the table as new ones come.
    for (auto item = watchedMeshes.begin(); item != watchedMeshes.end();)
        item = ObjectDB::get_instance(item->first) ? std::next(item) : watchedMeshes.erase(item);
    auto& entry = watchedMeshes[id];
    entry.lods = hasLods(mesh);
    entry.changed = Callable(memnew(MeshChanged(id)));
    mesh->connect("changed", entry.changed);
    return entry;
}

void warnLods(const Emitter& emitter, const Ref<Mesh>& mesh, WatchedMesh& entry)
{
    const auto* array = Object::cast_to<ArrayMesh>(mesh.ptr());
    if (entry.warned || !array) return;
    auto vertices = std::uint64_t{};
    for (auto surface = 0; surface < array->get_surface_count(); ++surface)
        vertices += static_cast<std::uint64_t>(array->surface_get_array_len(surface));
    if (vertices * emitter.capacity < kLbLodWarningVertices) return;
    entry.warned = true;
    auto name = mesh->get_path();
    if (name.is_empty()) name = mesh->get_name();
    UtilityFunctions::push_warning("LiberaFX: the mesh '", name.is_empty() ? String("(unnamed)") : name, "' of a GPU Model Renderer has LODs, so "
        "Godot draws all ", static_cast<std::int64_t>(emitter.capacity), " particle slots (", static_cast<std::int64_t>(vertices),
        " vertices each) instead of only the live ones. For a small particle mesh, turn \"Generate LODs\" off in its Import dock.");
}

} // namespace

void setGpuLiveDraw(bool enabled) noexcept
{
    liveDraw = enabled;
}

void releaseLiveMeshes()
{
    for (auto& [id, entry] : watchedMeshes)
        if (auto* mesh = Object::cast_to<Mesh>(ObjectDB::get_instance(id))) mesh->disconnect("changed", entry.changed);
    watchedMeshes.clear();
}

auto GpuLivePipelines::create(RenderingDevice& device, String& error) -> Result
{
    if (ready()) return Result::Ok;
    using namespace liberafx::gpu::shaders;
    const char* sources[] = {kLbGpuLiveInstancesMark, kLbGpuLiveInstancesBlocks, kLbGpuLiveInstancesFinish, kLbGpuLiveInstancesCompact};
    const char* names[] = {"GPU live instances Mark", "GPU live instances Blocks", "GPU live instances Finish", "GPU live instances Compact"};
    for (auto index = 0u; index < Count; ++index)
    {
        if (!liberafx::godot_adapter::sharedCompute(device, sources[index], String("LiberaFX ") + names[index], shaders[index], pipelines[index], error))
            return Result::NotReady;
    }
    return Result::Ok;
}

// The kernels write a MultiMesh's own buffer: a transform of three rows, then the custom data, which is the colour.
static_assert(gpu::kLbInstanceTransform0 == 0 && gpu::kLbInstanceTransform2 == 2 && gpu::kLbInstanceColor == 3 && gpu::kLbInstanceRowCount == 4);

void allocateInstances(const GpuLiveResources& live, MultiMesh& multiMesh)
{
    const auto count = multiMesh.get_instance_count();
    if (live.enabled)
    {
        // The resource has no indirect flag; the server's allocation (zeroed) replaces the resource's.
        if (auto* server = RenderingServer::get_singleton())
            server->multimesh_allocate_data(multiMesh.get_rid(), count, RenderingServer::MULTIMESH_TRANSFORM_3D, false, true, true);
        return;
    }
    auto zero = PackedFloat32Array{};
    zero.resize(static_cast<std::int64_t>(count) * gpu::kLbInstanceBytes / sizeof(float));
    zero.fill(0.0f);
    multiMesh.set_buffer(zero);
}

void decideLive(const Emitter& emitter, const Ref<Mesh>& mesh, GpuLiveResources& live)
{
    live.enabled = live.lodsDrawCapacity = false;
    // A Render Texture slot reads the instance rows itself and a decal has no instances.
    if (!liveDraw || emitter.target.renderTexture || emitter.withoutNode() || emitter.metaball ||
        emitter.capacity * spriteParts(emitter) < kLbLiveMinimumInstances) return;
    // Godot picks a mesh LOD per draw but an indirect command holds the full mesh's index count. No mesh yet: a Procedural
    // Model, which has no LODs.
    if (mesh.is_valid() && emitter.model)
        if (auto& entry = watch(mesh); entry.lods)
        {
            live.lodsDrawCapacity = true;
            warnLods(emitter, mesh, entry);
            return;
        }
    live.enabled = true;
}

auto readsParticleState(const Emitter& emitter, const Ref<ShaderMaterial>& material) -> bool
{
    if (emitter.spriteMaterial.kind == sprites::MaterialKind::Procedural) return true;
    const auto shader = material.is_valid() ? material->get_shader() : Ref<Shader>{};
    return shader.is_valid() && shader->get_code().contains("particle_state");
}

void publishInstanceCount(Emitter& emitter)
{
    auto& resources = emitter.particleResources();
    if (resources.multiMesh.is_null()) return;
    resources.multiMesh->set_visible_instance_count(static_cast<std::int32_t>(emitter.capacity * spriteParts(emitter)));
    auto& live = resources.live;
    const auto mesh = resources.multiMesh->get_mesh();
    live.surfaces = mesh.is_valid() ? static_cast<std::uint32_t>(mesh->get_surface_count()) : 0u;
    if (!live.enabled || !emitter.model || live.surfaces == 0) return;
    const auto id = static_cast<std::uint64_t>(mesh->get_instance_id());
    const auto revision = watch(mesh).revision;
    if (live.meshId == id && live.meshRevision != revision)
    {
        // Changed in place: setting another mesh and this one again makes the commands anew.
        auto* server = RenderingServer::get_singleton();
        auto other = Ref<QuadMesh>{};
        other.instantiate();
        const auto renew = [&](const Ref<MultiMesh>& drawn) {
            if (drawn.is_null()) return;
            server->multimesh_set_mesh(drawn->get_rid(), other->get_rid());
            server->multimesh_set_mesh(drawn->get_rid(), mesh->get_rid());
        };
        renew(resources.multiMesh);
        for (auto& variant : resources.viewVariants) renew(variant.multiMesh);
    }
    live.meshId = id;
    live.meshRevision = revision;
}

auto recordLiveOrder(RenderingDevice& device, const GpuLivePipelines& pipelines, Emitter& emitter) -> bool
{
    auto& resources = emitter.particleResources();
    auto& live = resources.live;
    if (!live.enabled) return true;
    if (!pipelines.ready()) return false;
    const auto sorted = resources.particleSort.size != 0;
    const auto words = (emitter.capacity + 31) / 32;
    const auto blocks = (words + 127) / 128;
    if (!live.uniforms.back().is_valid())
    {
        auto zero = PackedByteArray{};
        zero.resize(32);
        zero.fill(0);
        live.live = device.storage_buffer_create((words + blocks) * 4);
        if (!sorted) live.order = device.storage_buffer_create(emitter.capacity * 8);
        live.counts = device.storage_buffer_create(32, zero, RenderingDevice::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT);
        if (!live.live.is_valid() || !live.counts.is_valid() || (!sorted && !live.order.is_valid())) return false;
        for (auto kernel = 0u; kernel < GpuLivePipelines::Count; ++kernel)
        {
            auto bindings = TypedArray<RDUniform>{};
            bindings.append(storageUniform(0, resources.drawParticles()));
            bindings.append(storageUniform(1, live.live));
            bindings.append(storageUniform(2, sorted ? resources.particleSort.order : live.order));
            bindings.append(storageUniform(3, live.counts));
            live.uniforms[kernel] = device.uniform_set_create(bindings, pipelines.shaders[kernel], 0);
            if (!live.uniforms[kernel].is_valid()) return false;
        }
    }
    auto push = PackedByteArray{};
    if (push.resize(16) != OK) return false;
    push.fill(0);
    putWord(push.ptrw(), emitter.capacity);
    putWord(push.ptrw() + 4, resources.drawBase());
    putWord(push.ptrw() + 8, std::max(1u, spriteParts(emitter)));
    const auto list = device.compute_list_begin();
    if (list < 0) return false;
    const auto run = [&](GpuLivePipelines::Kernel kernel, std::uint32_t threads) {
        device.compute_list_bind_compute_pipeline(list, pipelines.pipelines[kernel]);
        device.compute_list_bind_uniform_set(list, live.uniforms[kernel], 0);
        device.compute_list_set_push_constant(list, push, 16);
        device.compute_list_dispatch(list, (threads + 63) / 64, 1, 1);
    };
    run(GpuLivePipelines::Mark, words);
    device.compute_list_add_barrier(list);
    if (blocks > 1)
    {
        run(GpuLivePipelines::Blocks, blocks);
        device.compute_list_add_barrier(list);
    }
    run(GpuLivePipelines::Finish, 1);
    if (!sorted) run(GpuLivePipelines::Compact, words); // reads what Finish reads and writes another buffer
    device.compute_list_end();
    return true;
}

void dispatchInstances(RenderingDevice& device, std::int64_t list, const GpuLiveResources& live, std::uint32_t offset,
    std::uint32_t groups)
{
    if (live.enabled) device.compute_list_dispatch_indirect(list, live.counts, offset);
    else device.compute_list_dispatch(list, groups, 1, 1);
}

auto recordLiveCommands(RenderingDevice& device, Emitter& emitter) -> bool
{
    auto& resources = emitter.particleResources();
    if (!resources.live.enabled || resources.multiMesh.is_null()) return true;
    auto* server = RenderingServer::get_singleton();
    const auto commands = server ? server->multimesh_get_command_buffer_rd_rid(resources.multiMesh->get_rid()) : RID{};
    if (!commands.is_valid()) return true; // no mesh yet: nothing is drawn
    // One command of 5 words per surface; word 1 is the instance count.
    for (auto surface = 0u; surface < resources.live.surfaces; ++surface)
        if (device.buffer_copy(resources.live.counts, commands, kLbLiveInstances, surface * 20 + 4, 4) != OK) return false;
    return true;
}

void releaseLive(RenderingDevice& device, GpuLiveResources& live)
{
    for (auto& set : live.uniforms)
    {
        if (set.is_valid() && device.uniform_set_is_valid(set)) device.free_rid(set);
        set = RID{};
    }
    for (auto* resource : {&live.live, &live.order, &live.counts})
    {
        if (resource->is_valid()) device.free_rid(*resource);
        *resource = RID{};
    }
}

} // namespace liberafx::godot_adapter::gpu_detail
