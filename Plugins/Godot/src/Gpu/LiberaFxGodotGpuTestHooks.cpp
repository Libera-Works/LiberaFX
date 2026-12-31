// Verification only: particle/fluid readback and fluid test controls.
#include "LiberaFxGodotGpuPool.h"
#include "LiberaFxGodotGpuImpl.h"
#include "LiberaFxGodotTestReadback.h"
#include "Shaders/LiberaGpuMetaball.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"


namespace liberafx::godot_adapter {

namespace gpu_runtime_detail {
// A system's own particles: its slot when pooled, else its whole buffer. Render thread.
auto readOwnParticles(godot::RenderingDevice& device, const Emitter& emitter) -> godot::PackedByteArray
{
    const auto& resources = emitter.particleResources();
    finishRecordedWork(device);
    if (!resources.poolPlace.chunk) return device.buffer_get_data(resources.particles);
    return device.buffer_get_data(resources.particles, resources.particleBase * emitter.particleStride(),
        emitter.capacity * emitter.particleStride());
}
} // namespace gpu_runtime_detail

auto PackageGpuRenderer::testReadTopology(std::size_t emitterIndex, std::size_t topologyIndex,
    godot::Dictionary& fields, godot::String& error) -> Result
{
    if (!Thread::is_main_thread() || !impl_ || emitterIndex >= impl_->emitters.size())
        return fail(error, "Topology readback requires an active emitter", Result::InvalidArgument);
    const auto& emitter = impl_->emitters[emitterIndex];
    const auto& topologies = emitter.particleResources().topologies;
    fields["topologies"] = static_cast<std::int64_t>(topologies.size());
    if (topologyIndex >= topologies.size()) return fail(error, "No such GPU topology", Result::InvalidArgument);
    const auto& topology = topologies[topologyIndex];
    auto counters = PackedByteArray{}, points = PackedByteArray{}, image = PackedByteArray{};
    const auto result = impl_->runOnRenderThread([&]() {
        counters = impl_->device->buffer_get_data(topology.counters, 0, 32); // neighbour rules keep more words after these
        image = impl_->device->texture_get_data(topology.output, 0);
        if (counters.size() != 32 || image.size() < 32) return Result::NotReady;
        auto built = std::uint32_t{};
        std::memcpy(&built, counters.ptr(), 4);
        const auto shown = std::min({built, 256u, topology.pointCapacity});
        if (shown > 0) points = impl_->device->buffer_get_data(topology.points, 0, shown * 48u);
        return points.size() == static_cast<std::int64_t>(shown) * 48 ? Result::Ok : Result::NotReady;
    }, error);
    if (result != Result::Ok) return error.is_empty() ? fail(error, "GPU topology readback failed", result) : result;
    auto counterValues = PackedInt64Array{}, published = PackedInt64Array{};
    for (auto index = 0; index < 8; ++index)
    {
        auto value = std::uint32_t{}, texel = std::uint32_t{};
        std::memcpy(&value, counters.ptr() + index * 4, 4);
        std::memcpy(&texel, image.ptr() + index * 4, 4);
        counterValues.push_back(value);
        published.push_back(texel);
    }
    auto pointValues = PackedFloat32Array{};
    pointValues.resize(points.size() / 4);
    if (points.size() > 0) std::memcpy(pointValues.ptrw(), points.ptr(), points.size());
    fields["counters"] = counterValues;
    fields["published"] = published;
    fields["points"] = pointValues;
    return Result::Ok;
}

auto PackageGpuRenderer::testReadPointSets(std::size_t emitterIndex, godot::Dictionary& fields, godot::String& error) -> Result
{
    if (!Thread::is_main_thread() || !impl_ || emitterIndex >= impl_->emitters.size())
        return fail(error, "Point Set readback requires an active emitter", Result::InvalidArgument);
    auto& emitter = impl_->emitters[emitterIndex];
    fields["capacity"] = static_cast<std::int64_t>(emitter.capacity);
    auto publishes = Array{};
    const auto bytesOf = [](const std::vector<std::uint32_t>& words) {
        auto bytes = PackedByteArray{};
        bytes.resize(static_cast<std::int64_t>(words.size() * 4));
        if (!words.empty()) std::memcpy(bytes.ptrw(), words.data(), words.size() * 4);
        return bytes;
    };
    for (const auto& shared : emitter.particleResources().pointSetSnapshots)
    {
        auto& snapshot = *shared;
        const auto& config = snapshot.config;
        auto region = PackedByteArray{}, source = PackedByteArray{}, segments = PackedByteArray{}, counters = PackedByteArray{};
        const GpuTopologyResources* topology = config.particles() ? nullptr : &emitter.particleResources().topologies.at(config.topology);
        // A fresh snapshot of the source as it is now, and the very buffers it read: the CPU reference sees the same input.
        const auto result = impl_->runOnRenderThread([&]() {
            auto& device = *impl_->device;
            if (!recordPointSetSnapshot(device, impl_->pointSetPipelines, snapshot)) return Result::NotReady;
            region = device.buffer_get_data(snapshot.region, 0, config.regionWords * 4u);
            // #175: an Event Points publish reads the Events buffer (2 x capacity copies, as this frame's steps recorded them).
            if (!topology) source = device.buffer_get_data(gpu_point_set::eventKinds(config.events) != 0 ? emitter.events : emitter.particles);
            else
            {
                source = device.buffer_get_data(topology->points, 0, topology->pointCapacity * 48u);
                segments = device.buffer_get_data(topology->segments, 0, topology->pointCapacity * 4u);
                counters = device.buffer_get_data(topology->counters, 0, 8);
            }
            return region.size() == static_cast<std::int64_t>(config.regionWords) * 4 && !source.is_empty() ? Result::Ok : Result::NotReady;
        }, error);
        if (result != Result::Ok) return error.is_empty() ? fail(error, "GPU Point Set readback failed", result) : result;
        auto reference = std::vector<std::uint32_t>{};
        auto topologyCounts = std::array<std::uint32_t, 2>{};
        if (!topology)
        {
            // The copies of events have every row.
            const auto layout = gpu_point_set::eventKinds(config.events) != 0 ? liberafx::gpu::kLbGpuFullParticleLayout : emitter.particleLayout;
            if (source.size() < static_cast<std::int64_t>(config.slots) * liberafx::gpu::gpuParticleBytes(layout)) return fail(error, "Short particle readback", Result::NotReady);
            liberafx::gpu_point_set::publishParticles(source.ptr(),
                config.slots, config.points, reference, config.events, layout);
        }
        else
        {
            if (counters.size() != 8 || segments.size() != static_cast<std::int64_t>(topology->pointCapacity) * 4)
                return fail(error, "Short topology readback", Result::NotReady);
            std::uint32_t built = 0, segmentCount = 0;
            std::memcpy(&built, counters.ptr(), 4);
            std::memcpy(&segmentCount, counters.ptr() + 4, 4);
            liberafx::gpu_point_set::publishTopology(reinterpret_cast<const liberafx::gpu_point_set::TopologyPoint*>(source.ptr()), built,
                reinterpret_cast<const std::uint32_t*>(segments.ptr()), segmentCount, topology->pointCapacity, config.points,
                config.primitives, reference);
            topologyCounts = {built, segmentCount};
        }
        auto item = Dictionary{};
        item["set"] = static_cast<std::int64_t>(config.set);
        item["topology"] = config.particles() ? std::int64_t{-1} : static_cast<std::int64_t>(config.topology);
        item["points"] = static_cast<std::int64_t>(config.points);
        item["primitives"] = static_cast<std::int64_t>(config.primitives);
        item["region_words"] = static_cast<std::int64_t>(config.regionWords);
        item["events"] = static_cast<std::int64_t>(config.events);
        item["source"] = gpu_point_set::eventKinds(config.events) != 0 ? source : PackedByteArray{}; // #175: the Events copies the reference read
        item["built"] = static_cast<std::int64_t>(topologyCounts[0]); // topology: Counters[0] and [1] as read
        item["segments"] = static_cast<std::int64_t>(topologyCounts[1]);
        item["region"] = region;
        item["reference"] = bytesOf(reference);
        item["read_back"] = snapshot.readBack.load();
        {
            std::lock_guard<std::mutex> guard(snapshot.lock);
            item["queued"] = static_cast<std::int64_t>(snapshot.queued);
        }
        item["handed_over"] = static_cast<std::int64_t>(snapshot.handedOver);
        publishes.push_back(item);
    }
    fields["publishes"] = publishes;
    return Result::Ok;
}

auto PackageGpuRenderer::testReadDecals(std::size_t emitterIndex, godot::Dictionary& fields, godot::String& error) -> Result
{
    if (!Thread::is_main_thread() || !impl_ || emitterIndex >= impl_->emitters.size())
        return fail(error, "Decal readback requires an active emitter", Result::InvalidArgument);
    const auto& emitter = impl_->emitters[emitterIndex];
    const auto& state = emitter.particleResources().decals;
    if (!emitter.decal || !state) return fail(error, "Not a GPU decal emitter", Result::InvalidArgument);
    auto positions = PackedVector3Array{}, sizes = PackedVector3Array{};
    for (auto index = 0u; index < state->active && index < state->placed.size(); ++index)
    {
        const auto& transform = state->placed[index];
        positions.push_back(transform.origin);
        sizes.push_back(Vector3(transform.basis.get_column(0).length(), transform.basis.get_column(1).length(),
            transform.basis.get_column(2).length()));
    }
    std::lock_guard<std::mutex> guard(state->lock);
    fields["active"] = static_cast<std::int64_t>(state->active);
    fields["queued"] = static_cast<std::int64_t>(state->queued);
    fields["received"] = static_cast<std::int64_t>(state->received);
    fields["positions"] = positions;
    fields["sizes"] = sizes;
    return Result::Ok;
}

auto PackageGpuRenderer::testReadMetaball(std::size_t emitterIndex, godot::Dictionary& fields, godot::String& error) -> Result
{
    if (!Thread::is_main_thread() || !impl_ || emitterIndex >= impl_->emitters.size())
        return fail(error, "Metaball readback requires an active emitter", Result::InvalidArgument);
    auto& emitter = impl_->emitters[emitterIndex];
    auto& surface = emitter.particleResources().metaballSurface;
    if (!emitter.metaball || !surface.drawArgs.is_valid()) return fail(error, "Not a GPU metaball emitter", Result::InvalidArgument);
    auto args = PackedByteArray{}, bounds = PackedByteArray{}, image = PackedByteArray{};
    const auto result = impl_->runOnRenderThread([&]() {
        args = impl_->device->buffer_get_data(surface.drawArgs, 0, 16);
        bounds = impl_->device->buffer_get_data( // Bounds, which the work list makes
            surface.work.get(*impl_->device, gpu_work::Module::Metaball, gpu::shaders::GpuMetaballSlot::Bounds, 4, 16), 0, 64);
        image = impl_->device->texture_get_data(surface.output, 0);
        return args.size() == 16 && bounds.size() == 64 &&
            image.size() >= static_cast<std::int64_t>(surface.rows + 1u) * 4096 * 16 ? Result::Ok : Result::NotReady;
    }, error);
    if (result != Result::Ok) return error.is_empty() ? fail(error, "GPU metaball readback failed", result) : result;
    auto drawn = std::uint32_t{};
    std::memcpy(&drawn, args.ptr(), 4);
    auto published = 0.0f;
    std::memcpy(&published, image.ptr() + static_cast<std::size_t>(surface.rows) * 4096 * 16, 4);
    auto boundWords = PackedInt64Array{};
    for (auto index = 0; index < 16; ++index)
    {
        auto value = std::uint32_t{};
        std::memcpy(&value, bounds.ptr() + index * 4, 4);
        boundWords.push_back(value);
    }
    // The first 64 published vertices: position xyz, normal xyz (texels 0 and 1 of each).
    auto vertices = PackedFloat32Array{};
    const auto shown = std::min(static_cast<std::uint32_t>(published), 64u);
    for (auto vertex = 0u; vertex < shown; ++vertex)
    {
        const auto* texels = reinterpret_cast<const float*>(image.ptr()) + static_cast<std::size_t>(vertex) * 16;
        for (const auto lane : {0, 1, 2, 4, 5, 6}) vertices.push_back(texels[lane]);
    }
    fields["draw_vertices"] = static_cast<std::int64_t>(drawn);
    fields["published"] = static_cast<std::int64_t>(published);
    fields["max_vertices"] = static_cast<std::int64_t>(surface.maxVertices);
    fields["bounds"] = boundWords;
    fields["vertices"] = vertices;
    return Result::Ok;
}

auto PackageGpuRenderer::testReadParticleState(std::size_t emitterIndex,
    godot::Dictionary& fields, godot::String& error) -> Result
{
    if (!Thread::is_main_thread() || !impl_ || emitterIndex >= impl_->emitters.size())
    {
        return fail(error, "Particle diagnostic readback requires an active emitter", Result::InvalidArgument);
    }
    const auto& emitter = impl_->emitters[emitterIndex];
    const auto& resourceOwner = emitter.particleResources();
    auto bytes = PackedByteArray{};
    auto spawnState = PackedByteArray{}; // #212
    auto previous = PackedByteArray{}, drawn = PackedByteArray{}; // #250
    const auto result = impl_->runOnRenderThread([&]() {
        bytes = gpu_runtime_detail::readOwnParticles(*impl_->device, emitter);
        if (resourceOwner.previousParticles.is_valid()) previous = impl_->device->buffer_get_data(resourceOwner.previousParticles);
        if (resourceOwner.drawnParticles.is_valid()) drawn = impl_->device->buffer_get_data(resourceOwner.drawnParticles);
        if (resourceOwner.spawnState.is_valid()) spawnState = impl_->device->buffer_get_data(resourceOwner.spawnState);
        return bytes.size() == emitter.capacity * emitter.particleStride() ? Result::Ok : Result::NotReady;
    }, error);
    if (result != Result::Ok)
    {
        return result;
    }
    auto values = PackedFloat32Array{};
    const auto fullBytes = std::size_t{emitter.capacity} * liberafx::gpu::kLbGpuFullParticleBytes;
    if (values.resize(static_cast<std::int64_t>(fullBytes / 4)) != OK)
    {
        return fail(error, "Could not allocate particle diagnostic data", Result::InsufficientWork);
    }
    // The tests get every row (LiberaGpuLayout.gd); one that the program does not store has its defaults.
    const auto whole = [&](const PackedByteArray& stored) {
        auto full = PackedByteArray{};
        if (stored.is_empty() || full.resize(static_cast<std::int64_t>(fullBytes)) != OK) return full;
        liberafx::gpu::fullGpuParticles(full.ptrw(), stored.ptr(), emitter.capacity, emitter.particleLayout);
        return full;
    };
    liberafx::gpu::fullGpuParticles(values.ptrw(), bytes.ptr(), emitter.capacity, emitter.particleLayout);
    fields["capacity"] = static_cast<std::int64_t>(emitter.capacity);
    fields["borrowed"] = emitter.borrowed; // the particles of an emitter in front (#562)
    fields["state"] = values;
    fields["spawn_state"] = spawnState; // #212: SpawnState words (LbGpuEventSpawn.h), zero without an event spawn
    // #250: the particles before the last step and the particles drawn (empty without a fixed step).
    fields["previous"] = whole(previous);
    fields["previous_valid"] = resourceOwner.previousValid;
    fields["drawn"] = whole(drawn);
    fields["ownership_contract"] = verifyEmitterOwnership();
    return Result::Ok;
}

auto PackageGpuRenderer::testReadFluidFields(godot::Dictionary& fields,
    godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testReadFields(fields, error);
}

void PackageGpuRenderer::testFluidFields(godot::Array& out) const
{
    if (!impl_) return;
    if (impl_->fluids) impl_->fluids->testFluidFields(out);
    if (impl_->volumes) impl_->volumes->testFluidFields(out);
}

void PackageGpuRenderer::testFluidTimes(godot::Array& out) const
{
    if (!impl_) return;
    if (impl_->fluids) impl_->fluids->testFluidTimes(out);
    if (impl_->volumes) impl_->volumes->testFluidTimes(out);
}

void PackageGpuRenderer::testParticleFields(godot::Array& out) const
{
    if (!impl_) return;
    for (const auto& emitter : impl_->emitters)
    {
        for (const auto& gather : emitter.particleGathers)
        {
            auto item = godot::Dictionary{};
            std::lock_guard<std::mutex> guard(gather->lock);
            item["grids"] = gather->deliveries;
            out.append(item);
        }
        if (!emitter.fieldReadback) continue;
        auto item = godot::Dictionary{};
        std::lock_guard<std::mutex> guard(emitter.fieldReadback->lock);
        item["points"] = emitter.fieldReadback->deliveries;
        out.append(item);
    }
}

auto PackageGpuRenderer::testReadFluid3D(godot::Dictionary& fields, godot::String& error) -> Result
{
    if (!impl_ || !impl_->volumes) return fail(error, "Test package has no Fluid 3D renderer", Result::NotReady);
    return impl_->volumes->testReadPublished(fields, error);
}

auto PackageGpuRenderer::testDisableFluidSourceAndZeroForces(godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testDisableSourceAndZeroForces(error);
}

auto PackageGpuRenderer::testSetFluidPressureIterations(std::uint32_t iterations,
    godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testSetPressureIterations(iterations, error);
}

auto PackageGpuRenderer::testSetFluidDrawMatrix(const godot::PackedFloat64Array& values,
    godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testSetDrawMatrix(values, error);
}

} // namespace liberafx::godot_adapter
