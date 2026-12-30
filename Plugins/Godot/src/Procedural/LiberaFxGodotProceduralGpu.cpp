#include "LiberaFxGodotProceduralGpu.h"
#include "../Gpu/LiberaFxGodotGpuWork.h"
#include "LiberaFxGodotRenderTaskQueue.h"
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <vector>

namespace liberafx::godot_adapter {
using namespace godot;
namespace procedural_gpu_detail {
// #268: the procedural compute program, the sampler and the 1x1 white texture are the same for every
// procedural texture: made once per RenderingDevice and shared while any texture uses them (render thread only).
struct Shared final
{
    RenderingDevice* device = nullptr;
    gpu_detail::GpuWorkPrograms programs; // sharedCompute owns them (#304)
    RID sampler, white;
    ~Shared()
    {
        for (const auto& rid : {sampler, white})
        {
            if (device && rid.is_valid())
            {
                device->free_rid(rid);
            }
        }
    }
};
auto sharedSlot() -> std::weak_ptr<Shared>&
{
    static auto slot = std::weak_ptr<Shared>{};
    return slot;
}
auto program(RenderingDevice& device, gpu_detail::GpuWorkPrograms& programs, String& detail) -> bool
{
    return programs.create(device, gpu_work::Module::Procedural, detail) == Result::Ok;
}
auto makeShared(RenderingDevice& device, String& detail) -> std::shared_ptr<Shared>
{
    if (auto existing = sharedSlot().lock(); existing && existing->device == &device)
    {
        return existing;
    }
    auto shared = std::make_shared<Shared>();
    shared->device = &device;
    if (!program(device, shared->programs, detail))
    {
        return {};
    }
    auto format = Ref<RDTextureFormat>{}; format.instantiate();
    format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
    format->set_width(1); format->set_height(1); format->set_depth(1); format->set_array_layers(1); format->set_mipmaps(1);
    format->set_format(RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM);
    format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT);
    auto view = Ref<RDTextureView>{}; view.instantiate();
    auto whiteBytes = PackedByteArray{}; whiteBytes.resize(4);
    std::memset(whiteBytes.ptrw(), 255, 4);
    auto data = TypedArray<PackedByteArray>{}; data.append(whiteBytes);
    shared->white = device.texture_create(format, view, data);
    auto sampler = Ref<RDSamplerState>{}; sampler.instantiate();
    sampler->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    sampler->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    sampler->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_REPEAT);
    sampler->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_REPEAT);
    shared->sampler = device.sampler_create(sampler);
    if (!shared->white.is_valid() || !shared->sampler.is_valid())
    {
        detail = "Cannot create the procedural GPU shader.";
        return {};
    }
    sharedSlot() = shared;
    return shared;
}
} // namespace procedural_gpu_detail
auto createProceduralTextureProgram(RenderingDevice& device, String& detail) -> bool
{
    auto programs = gpu_detail::GpuWorkPrograms{};
    return procedural_gpu_detail::program(device, programs, detail);
}
struct ProceduralGpu::State
{
    Ref<detail::GpuRenderTaskQueue> queue;
    Ref<Texture2DRD> output;
    RenderingDevice* device = nullptr;
    std::shared_ptr<procedural_gpu_detail::Shared> shared;
    RID buffer, image;
    // Render thread: the rows, the picture, the white texture and those of the slots that have one, for Core's list.
    std::vector<RID> given;
    std::array<std::uint32_t, LIBERA_PIXEL_MAX_TEXTURES> slots{};
    gpu_detail::GpuKeptBuffers kept;
    gpu_work::Builder builder;
    Textures dependencies;
    std::uint32_t steps = 0, resolution = 0, bandLines = 0;
    std::int32_t result = 0;
    std::size_t rowFloats = 0;
    struct Upload
    {
        std::atomic<bool> busy{false};
        PackedByteArray rows;
        float time = 0;
    };
    std::array<Upload, 3> uploads;
    std::atomic<bool> failed{false};
    // The list of one band of lines.
    auto band(std::uint32_t line, float time) -> gpu_work::List
    {
        auto input = gpu_work::ProceduralBandInput{};
        input.stepCount = steps;
        input.result = result;
        input.resolution = resolution;
        input.localTime = time;
        input.firstLine = line;
        input.lines = bandLines;
        input.rows = 0;
        input.output = 1;
        input.textures = slots.data();
        builder.reset();
        gpu_work::addProceduralBand(builder, input);
        return builder.view();
    }
    void release()
    {
        if (!device)
        {
            return;
        }
        kept.release(*device);
        for (const auto& rid : {buffer, image})
        {
            if (rid.is_valid())
            {
                device->free_rid(rid);
            }
        }
        shared.reset();
        device = nullptr;
    }
};
ProceduralGpu::ProceduralGpu() : state_(std::make_shared<State>())
{
    state_->queue.instantiate();
}
ProceduralGpu::~ProceduralGpu()
{
    const auto state = state_;
    if (state->output.is_valid())
    {
        state->output->set_texture_rd_rid(RID{});
    }
    state->queue->enqueue([state]() { state->release(); });
    if (auto* server = RenderingServer::get_singleton())
    {
        server->force_sync();
    }
}
auto ProceduralGpu::initialize(const procedural_adapter::Definition& definition,
    const Textures& textures, String& error) -> bool
{
    auto state = state_;
    state->steps = definition.pixel.stepCount;
    state->result = definition.pixel.output;
    state->resolution = definition.resolution;
    state->rowFloats = definition.rows.size();
    state->bandLines = libera_procedural_pixel_bake_lines(&definition.pixel, definition.rows.data(), procedural_adapter::rowCount(definition));
    const auto bytes = static_cast<std::uint32_t>(std::max<std::size_t>(state->rowFloats, 4) * sizeof(float));
    state->dependencies = textures;
    for (auto& upload : state->uploads)
    {
        upload.rows.resize(bytes);
        upload.rows.fill(0);
    }
    auto* server = RenderingServer::get_singleton();
    if (!server)
    {
        error = "Procedural textures require RenderingServer.";
        return false;
    }
    auto detail = std::make_shared<String>();
    state->queue->enqueue([state, detail, bytes]()
    {
        auto* server = RenderingServer::get_singleton();
        state->device = server ? server->get_rendering_device() : nullptr;
        if (!state->device)
        {
            *detail = "Procedural textures require a global RenderingDevice (Forward+ or Mobile).";
            return;
        }
        auto* device = state->device;
        const auto problem = procedural_adapter::textureSizeProblem(state->resolution,
            static_cast<std::uint64_t>(device->limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D)));
        if (!problem.empty())
        {
            *detail = String::utf8(problem.c_str());
            return;
        }
        state->shared = procedural_gpu_detail::makeShared(*device, *detail);
        if (!state->shared)
        {
            return;
        }
        state->buffer = device->storage_buffer_create(bytes);
        auto format = Ref<RDTextureFormat>{}; format.instantiate();
        format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
        format->set_width(state->resolution); format->set_height(state->resolution);
        format->set_format(RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT);
        format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT |
            RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT); // #357: an import reads it back
        auto view = Ref<RDTextureView>{}; view.instantiate();
        state->image = device->texture_create(format, view);
        if (!state->image.is_valid())
        {
            *detail = vformat("Cannot create a Procedural Texture of %d x %d pixels (%d KiB of graphics memory).", state->resolution,
                state->resolution, static_cast<std::int64_t>(state->resolution) * state->resolution / 128);
            return;
        }
        state->given = {state->buffer, state->image, state->shared->white};
        for (auto i = 0; i < LIBERA_PIXEL_MAX_TEXTURES; ++i)
        {
            const auto baked = Ref<Texture2DRD>(state->dependencies[i]);
            // #357: a dependency can be an asset, which has its RenderingDevice texture in the RenderingServer.
            const auto source = baked.is_valid() ? baked->get_texture_rd_rid() :
                state->dependencies[i].is_valid() ? server->texture_get_rd_texture(state->dependencies[i]->get_rid()) : RID{};
            state->slots[i] = source.is_valid() ? static_cast<std::uint32_t>(state->given.size()) : 2u;
            if (source.is_valid()) state->given.push_back(source);
        }
        state->kept.sampler = state->shared->sampler;
        if (!state->buffer.is_valid() || !gpu_detail::prepareGpuWork(*device, state->shared->programs, state->band(0, 0), state->given.data(),
                static_cast<std::uint32_t>(state->given.size()), state->kept))
        {
            *detail = "Cannot allocate procedural GPU resources.";
        }
    });
    server->force_sync();
    if (!detail->is_empty() || !state->image.is_valid())
    {
        error = *detail;
        return false;
    }
    state->output.instantiate(); state->output->set_texture_rd_rid(state->image);
    return true;
}
auto ProceduralGpu::update(const std::vector<float>& rows, double time) -> bool
{
    auto state = state_;
    if (state->failed || rows.size() != state->rowFloats)
    {
        return false;
    }
    for (auto i = 0u; i < state->uploads.size(); ++i)
    {
        auto expected = false;
        auto& upload = state->uploads[i];
        if (!upload.busy.compare_exchange_strong(expected, true))
        {
            continue;
        }
        std::memcpy(upload.rows.ptrw(), rows.data(), rows.size() * sizeof(float));
        upload.time = static_cast<float>(time);
        const auto queued = state->queue->enqueue([state, i]()
        {
            auto& upload = state->uploads[i];
            if (!state->device || !state->shared || state->device->buffer_update(state->buffer, 0, upload.rows.size(), upload.rows) != OK)
            {
                state->failed = true;
                upload.busy = false;
                return;
            }
            // A long bake is several dispatches, each a band of lines, so that none holds the GPU too long.
            for (auto line = 0u; line < state->resolution; line += state->bandLines)
            {
                auto unused = RID{};
                if (!gpu_detail::recordGpuWork(*state->device, state->shared->programs, state->band(line, upload.time), state->given.data(),
                        static_cast<std::uint32_t>(state->given.size()), state->kept, gpu_work::kLbUnbound, unused))
                {
                    UtilityFunctions::push_error("LiberaFX: a Procedural Texture could not be filled.");
                    break;
                }
            }
            upload.busy = false;
        });
        if (!queued)
        {
            upload.busy = false;
        }
        return queued;
    }
    // Bounded upload storage: never grow a queue of large per-frame snapshots.
    return false;
}
auto ProceduralGpu::texture() const -> Ref<Texture2DRD> { return state_->output; }
}
