// LiberaFxEffect verification hooks (LIBERAFX_GODOT_TEST_HOOKS).
#include "LiberaFxGodotSceneDepth.h"
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuBatch.h"
#include "LiberaFxGodotGpuWorldBatch.h"
#include "LiberaFxGodotGpuPool.h"
#include "../Gpu/LiberaFxGodotFluidFieldReadback.h"
#include "../Gpu/LiberaFxGodotShaderCache.h"
#include "../Gpu/LiberaFxGodotComputeFiles.h"
#include "../Renderer/Sprite/LiberaFxGodotCpuSpriteBatches.h"

namespace liberafx::godot_adapter {

#ifdef LIBERAFX_GODOT_TEST_HOOKS
Dictionary LiberaFxEffect::_test_span_times()
{
    auto& times = spanTimes();
    auto out = Dictionary{};
    out["process"] = times.process;
    out["queue"] = times.queue;
    out["world"] = times.world;
    out["complete"] = times.complete;
    out["render"] = times.render;
    out["frames"] = times.frames;
    times = {};
    return out;
}

std::int64_t LiberaFxEffect::_test_procedural_bytes()
{
    const auto* procedural = playback_ && playback_->renderer ? playback_->renderer->testProcedural() : nullptr;
    return procedural ? static_cast<std::int64_t>(procedural->retainedBytes()) : 0;
}

godot::Array LiberaFxEffect::_test_read_model_vertices()
{
    auto out = godot::Array{};
    const auto* procedural = playback_ && playback_->renderer ? playback_->renderer->testProcedural() : nullptr;
    if (!procedural) return out;
    for (const auto& mesh : procedural->testModelMeshes())
    {
        if (mesh.is_valid() && mesh->get_surface_count() != 0) out.append(mesh->surface_get_arrays(0)[godot::Mesh::ARRAY_VERTEX]);
    }
    return out;
}

int LiberaFxEffect::_test_break_clock()
{
    if (!playback_ || !playback_->packageHost) return code(Result::NotReady);
    return code(playback_->packageHost->advance(playback_->elapsed + 1000, 0));
}

Dictionary LiberaFxEffect::_test_gpu_dispatch_counts()
{
    const auto counts = gpu_runtime_detail::takeGpuDispatchCounts();
    auto out = Dictionary{};
    out["lists"] = static_cast<std::int64_t>(counts.lists);
    out["dispatches"] = static_cast<std::int64_t>(counts.dispatches);
    out["uploads"] = static_cast<std::int64_t>(counts.uploads);
    out["groups"] = static_cast<std::int64_t>(counts.groups);
    return out;
}

void LiberaFxEffect::_test_set_gpu_live_draw(bool enabled)
{
    gpu_detail::setGpuLiveDraw(enabled);
}

void LiberaFxEffect::_test_set_gpu_live_only(bool enabled)
{
    gpu_runtime_detail::setGpuLiveOnly(enabled);
}

void LiberaFxEffect::_test_set_gpu_batching(bool enabled)
{
    gpu_runtime_detail::setGpuBatching(enabled);
}

void LiberaFxEffect::_test_set_cpu_sprites_on_gpu(bool enabled)
{
    gpu_detail::setCpuSpritesOnGpu(enabled);
}

void LiberaFxEffect::_test_set_time_per_particle(bool enabled) { ProceduralPackageRenderer::timePerParticle = enabled; }

void LiberaFxEffect::_test_set_draw_batching(bool enabled)
{
    cpu_sprite_batches::setEnabled(enabled);
}

Dictionary LiberaFxEffect::_test_draw_batching()
{
    auto batches = std::int64_t{};
    auto members = std::int64_t{};
    if (auto* world = is_inside_tree() ? shared_world() : nullptr) cpu_sprite_batches::stats(world, batches, members);
    auto out = Dictionary{};
    out["batches"] = batches;
    out["members"] = members;
    out["enabled"] = cpu_sprite_batches::enabled();
    out["members_detail"] = is_inside_tree() && shared_world() ? cpu_sprite_batches::describe(shared_world()) : godot::Array{};
    return out;
}

void LiberaFxEffect::_test_trim_gpu_pools()
{
    gpu_runtime_detail::requestGpuPoolTrim();
}

void LiberaFxEffect::_test_begin_gpu_world_batch()
{
    gpu_runtime_detail::beginGpuWorldBatch();
}

std::int64_t LiberaFxEffect::_test_end_gpu_world_batch()
{
    return code(gpu_runtime_detail::endGpuWorldBatch());
}

void LiberaFxEffect::_test_release_gpu_world_batch()
{
    gpu_runtime_detail::releaseGpuWorldBatch();
}

// #278: the shared GPU pools now (every player's): pools, chunks, allocated and used slots, their bytes.
Dictionary LiberaFxEffect::_test_gpu_batch_memory()
{
    const auto totals = gpu_runtime_detail::gpuPoolTotals();
    auto out = Dictionary{};
    out["pools"] = static_cast<std::int64_t>(totals.pools);
    out["chunks"] = static_cast<std::int64_t>(totals.chunks);
    out["slots"] = static_cast<std::int64_t>(totals.slots);
    out["used"] = static_cast<std::int64_t>(totals.usedSlots);
    out["bytes"] = static_cast<std::int64_t>(totals.bytes);
    out["used_bytes"] = static_cast<std::int64_t>(totals.usedBytes);
    out["allocations"] = static_cast<std::int64_t>(totals.allocations);
    return out;
}

Dictionary LiberaFxEffect::_test_shader_cache()
{
    auto out = Dictionary{};
    out["compiles"] = static_cast<std::int64_t>(shaderCacheCompiles());
    out["hits"] = static_cast<std::int64_t>(shaderCacheHits());
    out["entries"] = static_cast<std::int64_t>(shaderCacheEntries()); // #385
    out["programs"] = static_cast<std::int64_t>(sharedComputeCreated()); // #304: compute shaders + pipelines made
    out["programs_reused"] = static_cast<std::int64_t>(sharedComputeReused());
    const auto files = compute_files::counts(); // #311
    out["files_read"] = static_cast<std::int64_t>(files.read);
    out["files_written"] = static_cast<std::int64_t>(files.written);
    out["files_damaged"] = static_cast<std::int64_t>(files.damaged);
    out["files_refused"] = static_cast<std::int64_t>(files.refused);
    out["files_removed"] = static_cast<std::int64_t>(files.removed);
    return out;
}

Dictionary LiberaFxEffect::_test_selected_gpu_spatial(std::int64_t operation)
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu || operation < 0 || operation > 22)
    {
        fields["result"] = code(Result::NotReady);
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testSelectedSpatial(static_cast<std::uint32_t>(operation), fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

Dictionary LiberaFxEffect::_test_read_gpu_particles(std::int64_t emitter)
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu || emitter < 0)
    {
        fields["result"] = code(Result::NotReady);
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testReadParticleState(static_cast<std::size_t>(emitter), fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

Dictionary LiberaFxEffect::_test_read_gpu_topology(std::int64_t emitter, std::int64_t topology)
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu || emitter < 0 || topology < 0)
    {
        fields["result"] = code(Result::NotReady);
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testReadTopology(static_cast<std::size_t>(emitter), static_cast<std::size_t>(topology),
        fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

Dictionary LiberaFxEffect::_test_read_gpu_metaball(std::int64_t emitter)
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu || emitter < 0)
    {
        fields["result"] = code(Result::NotReady);
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testReadMetaball(static_cast<std::size_t>(emitter), fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

Dictionary LiberaFxEffect::_test_read_gpu_point_sets(std::int64_t emitter)
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu || emitter < 0)
    {
        fields["result"] = code(Result::NotReady);
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testReadPointSets(static_cast<std::size_t>(emitter), fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

Dictionary LiberaFxEffect::_test_read_gpu_decals(std::int64_t emitter)
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu || emitter < 0)
    {
        fields["result"] = code(Result::NotReady);
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testReadDecals(static_cast<std::size_t>(emitter), fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

bool LiberaFxEffect::_test_set_cpu_scene_depth(const godot::PackedFloat32Array& depth, std::int64_t width,
    std::int64_t height, const godot::PackedFloat64Array& camera, double p00, double p11)
{
    auto* shared = LiberaSharedEffectWorld::of(*this);
    if (!shared || camera.size() != 16 || width < 0 || height < 0 || depth.size() != width * height) return false;
    auto image = CpuSceneDepthImage{};
    image.width = static_cast<int>(width);
    image.height = static_cast<int>(height);
    image.depth.assign(depth.ptr(), depth.ptr() + depth.size());
    for (auto i = 0; i < 16; ++i) image.camera[i] = camera[i];
    image.p00 = p00;
    image.p11 = p11;
    shared->set_scene_depth_for_test(image);
    return width > 0 && height > 0;
}

// #168/#175: one case of gpu-particle-sort.json through the GPU sort passes. info: capacity, stride, position offset, mode
// (#226 then the plan of a Cells / Buckets case).
Dictionary LiberaFxEffect::_test_gpu_particle_sort(const godot::PackedByteArray& particles,
    const godot::PackedFloat32Array& outputs, const godot::PackedFloat32Array& camera, const godot::PackedInt64Array& info)
{
    auto fields = Dictionary{};
    auto detail = String{};
    auto order = godot::PackedInt64Array{};
    // #226: a Cells / Buckets case appends its 528-word plan after the four numbers.
    auto plan = godot::PackedInt64Array{};
    if (info.size() == 4 + 528)
        for (auto index = 4; index < info.size(); ++index) plan.push_back(info[index]);
    const auto result = info.size() != 4 && info.size() != 4 + 528 ? Result::InvalidArgument
        : gpu_runtime_detail::testParticleSort(particles, outputs, camera, std::uint32_t(info[0]), std::uint32_t(info[1]),
            std::uint32_t(info[2]), std::uint32_t(info[3]), order, detail, plan.is_empty() ? nullptr : &plan);
    fields["result"] = code(result);
    fields["error"] = detail;
    fields["order"] = order;
    return fields;
}

bool LiberaFxEffect::_test_set_scene_depth(const godot::PackedFloat32Array& depth, int64_t width, int64_t height,
                                               const PackedFloat64Array& rows, double p00, double p11)
{
    if (rows.size() != 12) return false;
    auto basis = godot::Basis{};
    auto origin = godot::Vector3{};
    for (auto row = 0; row < 3; ++row) {
        basis.rows[row] = godot::Vector3(real_t(rows[row * 4]), real_t(rows[row * 4 + 1]), real_t(rows[row * 4 + 2]));
        origin[row] = real_t(rows[row * 4 + 3]);
    }
    return setSceneDepthForTest(depth, int(width), int(height), godot::Transform3D(basis, origin), float(p00), float(p11));
}

Dictionary LiberaFxEffect::_test_scene_depth_info()
{
    const auto& state = kLbSceneDepth();
    auto info = Dictionary{};
    info["width"] = state.width;
    info["height"] = state.height;
    info["p00"] = state.p00;
    info["p11"] = state.p11;
    auto rows = PackedFloat64Array{};
    for (auto row = 0; row < 3; ++row) {
        for (auto column = 0; column < 3; ++column) rows.append(state.worldToView.basis.rows[row][column]);
        rows.append(state.worldToView.origin[row]);
    }
    info["rows"] = rows;
    auto* server = godot::RenderingServer::get_singleton();
    auto* device = server ? server->get_rendering_device() : nullptr;
    if (device && state.texture.is_valid()) {
        const auto bytes = device->texture_get_data(state.texture, 0);
        const auto index = (int64_t(state.height / 2) * state.width + state.width / 2) * 4;
        if (bytes.size() >= index + 4) info["center"] = bytes.decode_float(index);
    }
    return info;
}

PackedFloat64Array LiberaFxEffect::_test_read_cpu_particles(const String& systemId)
{
    auto values = PackedFloat64Array{};
    auto id = std::array<std::uint8_t, 16>{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost || !parse_node_id(systemId, id)) return values;
    auto count = std::size_t{};
    if (playback_->packageHost->cpuParticleCount(SpawnableScope{}, id.data(), count) != Result::Ok) return values;
    auto batch = std::array<CpuParticleSnapshot, 256>{};
    for (auto first = std::size_t{}; first < count; first += batch.size()) {
        auto written = std::size_t{};
        if (playback_->packageHost->cpuParticleRead(SpawnableScope{}, id.data(), first, batch.data(), nullptr,
                std::min(batch.size(), count - first), written) != Result::Ok) break;
        for (auto index = std::size_t{}; index < written; ++index) {
            const auto& particle = batch[index];
            values.push_back(static_cast<double>(particle.id));
            for (const auto value : {particle.position[0], particle.position[1], particle.position[2], particle.color[0],
                     particle.color[1], particle.color[2], particle.color[3], particle.size[0], particle.size[1]})
                values.push_back(value);
        }
    }
    return values;
}

Dictionary LiberaFxEffect::_test_cpu_sprite_parity()
{
    auto out = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->renderer || !playback_->packageHost)
    {
        out["result"] = code(Result::NotReady);
        return out;
    }
    out["result"] = code(playback_->renderer->testCpuSpriteParity(*playback_->packageHost, out));
    return out;
}

// #285 stage 2: a CPU model draw on the GPU route against the CPU path (testCpuSpriteParity with model).
Dictionary LiberaFxEffect::_test_cpu_model_parity()
{
    auto out = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->renderer || !playback_->packageHost)
    {
        out["result"] = code(Result::NotReady);
        return out;
    }
    out["result"] = code(playback_->renderer->testCpuSpriteParity(*playback_->packageHost, out, true));
    return out;
}

Dictionary LiberaFxEffect::_test_read_fluid_fields()
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu) {
        fields["result"] = code(Result::NotReady);
        fields["error"] = "No active Fluid2D package on the main thread";
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testReadFluidFields(fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

// Fluid 3D: the first root volume's Published grid (two vectors per cell), size and time.
Dictionary LiberaFxEffect::_test_read_fluid_3d()
{
    auto fields = Dictionary{};
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu) {
        fields["result"] = code(Result::NotReady);
        fields["error"] = "No active Fluid 3D package on the main thread";
        return fields;
    }
    auto detail = String{};
    const auto result = playback_->gpu->testReadFluid3D(fields, detail);
    fields["result"] = code(result);
    fields["error"] = detail;
    return fields;
}

// Fluid Field sources (field-kinds.md §7.1): one {kind, tag, deliveries, max_speed} per tagged fluid.
Array LiberaFxEffect::_test_fluid_fields()
{
    auto out = Array{};
    if (Thread::is_main_thread() && playback_ && playback_->gpu) playback_->gpu->testFluidFields(out);
    return out;
}

// The seconds that each fluid has simulated: every Fluid 2D, then every Fluid 3D.
Array LiberaFxEffect::_test_fluid_times()
{
    auto out = Array{};
    if (Thread::is_main_thread() && playback_ && playback_->gpu) playback_->gpu->testFluidTimes(out);
    return out;
}

// GPU particles that Fields read (#549): one {grids} per Particle Field that gathers them, one {points} per system World Fields collect.
Array LiberaFxEffect::_test_particle_fields()
{
    auto out = Array{};
    if (Thread::is_main_thread() && playback_ && playback_->gpu) playback_->gpu->testParticleFields(out);
    return out;
}

void LiberaFxEffect::_test_lose_fluid_readbacks(int count)
{
    gpu_detail::loseFluidReadbacks = count;
}

int LiberaFxEffect::_test_disable_fluid_source_and_zero_forces()
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu) {
        gpuError_ = "No active Fluid2D package on the main thread";
        return code(Result::NotReady);
    }
    return code(playback_->gpu->testDisableFluidSourceAndZeroForces(gpuError_));
}

int LiberaFxEffect::_test_set_fluid_pressure_iterations(std::int64_t iterations)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu ||
        iterations < 1 || iterations > 128) {
        gpuError_ = "Invalid test pressure iteration count or inactive Fluid2D package";
        return code(Result::InvalidArgument);
    }
    return code(playback_->gpu->testSetFluidPressureIterations(
        static_cast<std::uint32_t>(iterations), gpuError_));
}

int LiberaFxEffect::_test_set_fluid_draw_matrix(const PackedFloat64Array& values)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->gpu) {
        gpuError_ = "No active Fluid2D package on the main thread";
        return code(Result::NotReady);
    }
    return code(playback_->gpu->testSetFluidDrawMatrix(values, gpuError_));
}
#endif

} // namespace liberafx::godot_adapter
