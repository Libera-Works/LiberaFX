// #88 Topology backend in Godot. See LiberaFxGodotTopologyCompute.h.
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaFxGodotTopologyCompute.h"
#include "../../Gpu/LiberaFxGodotShaderCache.h"
#include "../../Gpu/Shaders/LiberaGpuTopology.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter {

using namespace godot;

// The process's local RenderingDevice and the five kernels, made on first use. Main thread only.
class TopologyComputeDevice final {
public:
    RenderingDevice* device = nullptr;
    RID shaders[5], pipelines[5];

    // Shared while any Ribbon renderer holds it (freed with the last one, never at static teardown); a device that
    // could not be made is not tried again.
    static auto shared() -> std::shared_ptr<TopologyComputeDevice>
    {
        static auto failed = false;
        static auto current = std::weak_ptr<TopologyComputeDevice>{};
        if (auto instance = current.lock()) return instance;
        if (failed) return {};
        auto created = std::make_shared<TopologyComputeDevice>();
        if (!created->create())
        {
            failed = true;
            return {};
        }
        current = created;
        return created;
    }

    ~TopologyComputeDevice()
    {
        if (!device) return;
        liberafx::godot_adapter::releaseSharedCompute(*device);
        memdelete(device);
    }

    auto buffer(std::uint64_t bytes, const PackedByteArray& data = {}) -> RID
    {
        return device->storage_buffer_create(static_cast<std::uint32_t>(bytes), data);
    }

private:
    auto create() -> bool
    {
        auto* server = RenderingServer::get_singleton();
        device = server ? server->create_local_rendering_device() : nullptr;
        if (!device) return false;
        const char* sources[5] = {liberafx::gpu::shaders::kLbGpuTopologyTrail, liberafx::gpu::shaders::kLbGpuTopologyNeighbors,
            liberafx::gpu::shaders::kLbGpuTopologySeed, liberafx::gpu::shaders::kLbGpuTopologyRelax,
            liberafx::gpu::shaders::kLbGpuTopologyBuild};
        for (auto kernel = 0; kernel < 5; ++kernel)
        {
            auto error = String{};
            if (!liberafx::godot_adapter::sharedCompute(*device, sources[kernel], "LiberaTopologyCompute", shaders[kernel], pipelines[kernel], error))
            {
                UtilityFunctions::push_warning("Libera topology compute: topologies stay on the CPU. ", error);
                return false;
            }
        }
        return true;
    }
};

namespace {
auto storage(std::int32_t binding, const RID& resource) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
    uniform->set_binding(binding);
    uniform->add_id(resource);
    return uniform;
}

auto bytesOf(const void* data, std::uint64_t size) -> PackedByteArray
{
    auto bytes = PackedByteArray{};
    bytes.resize(static_cast<std::int64_t>(size));
    if (size) std::memcpy(bytes.ptrw(), data, static_cast<std::size_t>(size));
    return bytes;
}

auto zeros(std::uint64_t size) -> PackedByteArray
{
    auto bytes = PackedByteArray{};
    bytes.resize(static_cast<std::int64_t>(size));
    bytes.fill(0);
    return bytes;
}
}

TopologyCompute::TopologyCompute() : device_(TopologyComputeDevice::shared()) {}

auto TopologyCompute::available() const -> bool { return static_cast<bool>(device_); }

TopologyCompute::~TopologyCompute() { release(); }

void TopologyCompute::release()
{
    if (!device_) return;
    if (history_.is_valid()) device_->device->free_rid(history_);
    if (meta_.is_valid()) device_->device->free_rid(meta_);
    history_ = meta_ = RID{};
    historyCount_ = metaCount_ = 0;
}

auto TopologyCompute::run(const LiberaTopologyComputeFrame& frame, LiberaTopologyComputeReadback& readback) -> LiberaResult
{
    if (!device_) return LIBERA_NOT_READY;
    if (frame.structSize < sizeof(LiberaTopologyComputeFrame) || frame.version != LIBERA_TOPOLOGY_COMPUTE_VERSION ||
        frame.particleCount != frame.constants.capacity || (frame.particleCount && !frame.particles))
        return LIBERA_INVALID_ARGUMENT;
    auto& device = *device_->device;
    const auto historyCount = std::max(frame.historyCount, 1u);
    const auto metaCount = std::max(frame.metaCount, 1u);
    const auto pointCount = std::max(frame.pointCount, 3u);
    const auto segmentCount = std::max(frame.segmentCount, 1u);
    const auto counterCount = std::max(frame.counterCount, 16u);
    if (!frame.keepState || historyCount != historyCount_ || metaCount != metaCount_ || !history_.is_valid() || !meta_.is_valid())
    {
        release();
        history_ = device_->buffer(std::uint64_t{16} * historyCount, zeros(std::uint64_t{16} * historyCount));
        meta_ = device_->buffer(std::uint64_t{16} * metaCount, zeros(std::uint64_t{16} * metaCount));
        historyCount_ = historyCount;
        metaCount_ = metaCount;
    }
    // Godot needs a buffer of at least one particle.
    const auto particleBytes = liberafx::gpu::gpuParticleBytes(frame.constants.particleLayout) * std::max<std::uint64_t>(frame.particleCount, 1u);
    auto particleData = frame.particleCount ? bytesOf(frame.particles, particleBytes) : zeros(particleBytes);
    const RID particles = device_->buffer(particleBytes, particleData);
    const RID points = device_->buffer(std::uint64_t{16} * pointCount);
    const RID segments = device_->buffer(std::uint64_t{4} * segmentCount);
    const RID counters = device_->buffer(std::uint64_t{4} * counterCount, zeros(std::uint64_t{4} * counterCount));
    const RID rows = device_->buffer(sizeof(frame.pointRows), bytesOf(frame.pointRows, sizeof(frame.pointRows)));
    const RID pointValues = device_->buffer(4, zeros(4)); // #225: a CPU topology has no value rows, but Godot needs every binding
    const RID history = history_, meta = meta_;
    auto result = LIBERA_INTERNAL_ERROR;
    RID sets[5];
    if (particles.is_valid() && points.is_valid() && segments.is_valid() && counters.is_valid() && rows.is_valid() && pointValues.is_valid() &&
        history.is_valid() && meta.is_valid())
    {
        auto valid = true;
        for (auto kernel = 0; kernel < 5; ++kernel)
        {
            auto bindings = TypedArray<RDUniform>{};
            const RID resources[9] = {particles, history, meta, points, segments, counters, rows, particles, pointValues}; // #277 Drawn
            for (auto binding = 0; binding < 9; ++binding) bindings.append(storage(binding, resources[binding]));
            sets[kernel] = device.uniform_set_create(bindings, device_->shaders[kernel], 0);
            valid = valid && sets[kernel].is_valid();
        }
        auto push = bytesOf(&frame.constants, sizeof(frame.constants));
        const auto groups = std::max(1u, (frame.constants.capacity + LIBERA_TOPOLOGY_COMPUTE_THREADS - 1u) / LIBERA_TOPOLOGY_COMPUTE_THREADS);
        const auto list = valid ? device.compute_list_begin() : -1;
        if (list >= 0)
        {
            for (auto index = 0u; index < frame.dispatchCount; ++index)
            {
                const auto& dispatch = frame.dispatches[index];
                if (dispatch.kernel > LIBERA_TOPOLOGY_KERNEL_BUILD) { valid = false; break; }
                std::memcpy(push.ptrw() + 4, &dispatch.rule, 4);
                for (auto repeat = 0u; repeat < dispatch.repeat; ++repeat)
                {
                    device.compute_list_bind_compute_pipeline(list, device_->pipelines[dispatch.kernel]);
                    device.compute_list_bind_uniform_set(list, sets[dispatch.kernel], 0);
                    device.compute_list_set_push_constant(list, push, static_cast<std::uint32_t>(push.size()));
                    device.compute_list_dispatch(list, groups, 1, 1);
                    device.compute_list_add_barrier(list);
                }
            }
            device.compute_list_end();
            device.submit();
            device.sync();
            if (valid)
            {
                const auto counterBytes = device.buffer_get_data(counters, 0, 4);
                const auto used = counterBytes.size() == 4 ? *reinterpret_cast<const std::uint32_t*>(counterBytes.ptr()) : 0u;
                counters_.assign(1, used);
                const auto floats = std::min<std::uint64_t>(std::uint64_t{used} * 12u, std::uint64_t{pointCount} * 4u);
                points_.resize(static_cast<std::size_t>(floats));
                if (floats)
                {
                    const auto data = device.buffer_get_data(points, 0, static_cast<std::uint32_t>(floats * 4u));
                    if (static_cast<std::uint64_t>(data.size()) == floats * 4u) std::memcpy(points_.data(), data.ptr(), data.size());
                    else valid = false;
                }
                result = valid && counterBytes.size() == 4 ? LIBERA_OK : LIBERA_INTERNAL_ERROR;
            }
        }
    }
    for (auto& set : sets) if (set.is_valid()) device.free_rid(set);
    for (const auto& buffer : {particles, points, segments, counters, rows, pointValues}) if (buffer.is_valid()) device.free_rid(buffer);
    if (result != LIBERA_OK) return result;
    readback = {};
    readback.structSize = sizeof(readback);
    readback.counterCount = static_cast<std::uint32_t>(counters_.size());
    readback.counters = counters_.data();
    readback.points = points_.data();
    readback.pointFloats = points_.size();
    return LIBERA_OK;
}
}
