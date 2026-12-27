// #574 (docs/design/shared-plugin-code.md): the one executor of Core's GPU work lists in Godot (liberafx/engine/Gpu/LbGpuWork.h). Core
// decides what runs, on which buffers and with which constants; this records it on a RenderingDevice. It knows no feature. The device's
// thread. Without a RenderingDevice (Compatibility) nobody asks for a list.
#pragma once

#include "liberafx/engine/Gpu/LbGpuWork.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

struct GpuWorkKernel {
    const char *name, *source;
};

// A shader module as the executor needs it. The shader SDK writes one for each module (Modules/*.generated.cpp).
struct GpuWorkModule {
    const GpuWorkKernel* kernels;
    std::uint32_t kernelCount, resources, constantsSize;
};
auto gpuParticleSortModule() -> const GpuWorkModule&;

// The compute programs of one module, shared by every player and owned by sharedCompute: never free them here.
struct GpuWorkPrograms {
    std::vector<godot::RID> shaders, pipelines;

    auto ready() const -> bool { return !pipelines.empty(); }
    auto create(godot::RenderingDevice& device, gpu_work::Module module, godot::String& error) -> Result;
};

// The buffers that lists make for one renderer, and the uniform sets of its kernels. They are kept from list to list; a buffer grows.
class GpuKeptBuffers final {
public:
    // The buffer of this name, with at least count entries. A new one is zeroed. Not valid: no memory.
    auto get(godot::RenderingDevice& device, std::uint32_t module, std::uint32_t slot, std::uint32_t stride, std::uint32_t count) -> godot::RID;
    // The set of a kernel. A buffer that is not valid is one the kernel does not read; Godot wants one all the same.
    auto uniforms(godot::RenderingDevice& device, const godot::RID& shader, std::vector<godot::RID>& buffers) -> godot::RID;
    void release(godot::RenderingDevice& device);

    // Room for recordGpuWork, kept from frame to frame: the buffers of the list, a set for each run of dispatches, one binding, and the bytes
    // of the constants and of the contents that a list brings.
    std::vector<godot::RID> listBuffers, listSets, bound;
    godot::PackedByteArray push, upload;

private:
    struct Buffer {
        std::uint32_t module, slot;
        std::uint64_t bytes;
        godot::RID buffer;
    };
    struct Set {
        godot::RID shader, set;
        std::vector<godot::RID> buffers;
    };
    std::vector<Buffer> kept;
    std::vector<Set> sets;
};

// Records a list whose dispatches are all of one module, in one compute list. given: the external buffers. result: a resource of the list,
// whose buffer comes back in resultBuffer.
auto recordGpuWork(godot::RenderingDevice& device, const GpuWorkPrograms& programs, const gpu_work::List& list, const godot::RID* given,
    std::uint32_t givenCount, GpuKeptBuffers& kept, std::uint32_t result, godot::RID& resultBuffer) -> bool;

} // namespace liberafx::godot_adapter::gpu_detail
