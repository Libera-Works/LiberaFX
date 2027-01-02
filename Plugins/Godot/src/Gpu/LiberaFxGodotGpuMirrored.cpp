#include "LiberaFxGodotGpuMirrored.h"
#include "../Renderer/LiberaFxGodotLodFadeMaterial.h"
#include "LiberaFxGodotGpuDetail.h"

#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/callable_custom.hpp>

#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {
using namespace godot;
using namespace gpu_runtime_detail;

namespace {
class MirrorCallable final : public CallableCustom {
public:
    explicit MirrorCallable(std::shared_ptr<GpuMirrorWatch> watch) : watch_(std::move(watch)) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX mirrored model readback"; }
    CompareEqualFunc get_compare_equal_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a == b; }; }
    CompareLessFunc get_compare_less_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a < b; }; }
    bool is_valid() const override { return true; }
    ObjectID get_object() const override { return ObjectID{}; }
    int get_argument_count(bool& valid) const override
    {
        valid = true;
        return 1;
    }
    void call(const Variant** arguments, int count, Variant&, GDExtensionCallError& error) const override
    {
        error.error = GDEXTENSION_CALL_OK;
        if (count >= 1 && arguments[0]->get_type() == Variant::PACKED_BYTE_ARRAY)
            if (const auto bytes = PackedByteArray(*arguments[0]); bytes.size() >= 4)
            {
                auto word = std::uint32_t{};
                std::memcpy(&word, bytes.ptr(), 4);
                watch_->seen = word != 0;
                watch_->answered = true;
            }
        watch_->pending = false;
    }

private:
    std::shared_ptr<GpuMirrorWatch> watch_;
};
} // namespace

auto recordMirroredModels(RenderingDevice& device, const GpuWorkPrograms& programs, std::uint32_t instances, std::uint32_t turn, const RID& buffer,
    const RID& mirrored, const RID& groups, GpuKeptBuffers& kept, RID& seen) -> bool
{
    seen = RID{};
    auto input = gpu_work::MirroredModelsInput{};
    input.instances = instances;
    input.split = mirrored.is_valid() ? 1u : 0u;
    input.firstRow = -1; // the second node is mirrored (kMirror)
    input.turn = turn;
    auto& builder = perThread<gpu_work::Builder>([] {});
    builder.reset();
    const auto indirect = groups.is_valid() ? gpu_work::IndirectGroups{2, gpu_work::kLbLiveInstanceGroups} : gpu_work::IndirectGroups{};
    const auto word = gpu_work::addMirroredModels(builder, input, 0, 1, indirect);
    if (word == gpu_work::kLbUnbound) return true;
    const RID given[]{buffer, mirrored, groups};
    return recordGpuWork(device, programs, builder.view(), given, 3, kept, word, seen);
}

void askMirrored(RenderingDevice& device, const RID& seen, const std::shared_ptr<GpuMirrorWatch>& watch)
{
    if (!seen.is_valid() || watch->pending.exchange(true)) return;
    if (device.buffer_get_data_async(seen, Callable(memnew(MirrorCallable(watch))), 0, 4) != OK) watch->pending = false;
}

auto recordMirror(RenderingDevice& device, const GpuWorkPrograms& programs, Emitter& emitter) -> bool
{
    auto& resources = emitter.particleResources();
    auto* server = RenderingServer::get_singleton();
    if (!emitter.model || resources.multiMesh.is_null() || !server) return true;
    auto& mirror = resources.mirror;
    const auto split = mirror.multiMesh.is_valid();
    if (!split && (mirror.watch->seen || mirror.watch->pending)) return true;
    const auto moved = split ? server->multimesh_get_buffer_rd_rid(mirror.multiMesh->get_rid()) : RID{};
    if (split && !moved.is_valid()) return true;
    auto seen = RID{};
    if (!recordMirroredModels(device, programs, emitter.capacity, mirror.turn++, server->multimesh_get_buffer_rd_rid(resources.multiMesh->get_rid()), moved,
            resources.live.enabled ? resources.live.counts : RID{}, mirror.work, seen)) return false;
    if (split) return recordLiveCommands(device, resources.live, mirror.multiMesh);
    askMirrored(device, seen, mirror.watch);
    return true;
}

void updateMirror(const GpuLiveResources& live, GpuMirror& mirror, const Ref<MultiMesh>& multiMesh, GeometryInstance3D& node,
    material_parameters::Values* parameters, const std::array<float, 4>* lodFade)
{
    if (!mirror.watch->seen || multiMesh.is_null() || !node.is_inside_tree()) return;
    auto* second = Object::cast_to<MultiMeshInstance3D>(ObjectDB::get_instance(mirror.visualId));
    if (mirror.multiMesh.is_null())
    {
        mirror.multiMesh.instantiate();
        mirror.multiMesh->set_transform_format(MultiMesh::TRANSFORM_3D);
        mirror.multiMesh->set_use_custom_data(true);
        mirror.multiMesh->set_instance_count(multiMesh->get_instance_count());
        mirror.multiMesh->set_mesh(multiMesh->get_mesh());
        allocateInstances(live, **mirror.multiMesh);
        second = memnew(MultiMeshInstance3D);
        second->set_as_top_level(true);
        second->set_multimesh(mirror.multiMesh);
        mirror.visualId = second->get_instance_id();
        node.add_child(second); // hidden and freed with it
    }
    if (!second) return;
    if (mirror.multiMesh->get_mesh() != multiMesh->get_mesh()) mirror.multiMesh->set_mesh(multiMesh->get_mesh());
    mirror.multiMesh->set_visible_instance_count(multiMesh->get_visible_instance_count());
    auto box = multiMesh->get_custom_aabb();
    box.position.x = -box.position.x - box.size.x;
    if (mirror.multiMesh->get_custom_aabb() != box) mirror.multiMesh->set_custom_aabb(box);
    const auto place = node.get_global_transform() * Transform3D(Basis::from_scale(Vector3(-1, 1, 1)), Vector3());
    if (second->get_global_transform() != place) second->set_global_transform(place);
    second->set_layer_mask(node.get_layer_mask());
    second->set_sorting_offset(node.get_sorting_offset());
    second->set_sorting_use_aabb_center(node.is_sorting_use_aabb_center());
    second->set_cast_shadows_setting(node.get_cast_shadows_setting());
    if (second->get_material_override() != node.get_material_override()) second->set_material_override(node.get_material_override());
    if (parameters) parameters->place(second->get_instance()); // an instance keeps its number
    if (lodFade)
    {
        double fade[4];
        std::copy(lodFade->begin(), lodFade->end(), fade);
        lod_fade_material::apply(second->get_instance(), fade);
    }
}

} // namespace liberafx::godot_adapter::gpu_detail
