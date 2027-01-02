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
#include <atomic>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

// Room that a place in the code keeps for its thread: auto& builder = perThread<gpu_work::Builder>([] {}); (the lambda names the place). It is
// never freed: GCC on Windows runs the destructor of a thread_local after its memory is gone, and the two threads that record, the game's and
// the one that draws, stay until the program ends.
template <typename T, typename Place> auto perThread(Place) -> T&
{
    static thread_local T* kept = nullptr;
    static_assert(std::is_trivially_destructible_v<decltype(kept)>);
    if (!kept) kept = new T{};
    return *kept;
}

struct GpuWorkKernel {
    const char *name, *source;
};

// What a resource of a module is in Godot. Its textures bring the sampler along (GpuKeptBuffers::sampler), so a sampler has no binding.
// Image: a texture to write.
enum class GpuWorkSlot : std::uint8_t { Buffer, Texture, Sampler, Image };

// A shader module as the executor needs it. The shader SDK writes one for each module (Modules/*.generated.cpp).
struct GpuWorkModule {
    const GpuWorkKernel* kernels;
    std::uint32_t kernelCount, resources, constantsSize;
    std::uint32_t declaredSize; // of the constants without the padding at the end: what push constants must have
    const GpuWorkSlot* slots = nullptr; // one for each resource; none: all are buffers
};
auto gpuParticleSortModule() -> const GpuWorkModule&;
auto gpuParametersModule() -> const GpuWorkModule&;
auto gpuSpriteModule() -> const GpuWorkModule&;
auto gpuModelModule() -> const GpuWorkModule&;
auto gpuRenderModule() -> const GpuWorkModule&;
auto gpuRenderBatchModule() -> const GpuWorkModule&;
auto gpuDrawBoxModule() -> const GpuWorkModule&;
auto gpuStripBoxModule() -> const GpuWorkModule&;
auto gpuMetaballModule() -> const GpuWorkModule&;
auto fakeLightRowsModule() -> const GpuWorkModule&;
auto gpuParticleBlendModule() -> const GpuWorkModule&;
auto gpuReachModule() -> const GpuWorkModule&;
auto gpuPointSetParticlesModule() -> const GpuWorkModule&;
auto gpuPointSetTopologyModule() -> const GpuWorkModule&;
auto gpuPointSetInstallModule() -> const GpuWorkModule&;
auto gpuConstraintModule() -> const GpuWorkModule&;
auto gpuTopologyModule() -> const GpuWorkModule&;
auto gpuTopologyJoinedModule() -> const GpuWorkModule&;
auto gpuTopologyCustomModule() -> const GpuWorkModule&;
auto gpuTopologyInterpolateModule() -> const GpuWorkModule&;
auto gpuTopologyRenderModule() -> const GpuWorkModule&;
auto gpuTopologySurfaceModule() -> const GpuWorkModule&;
auto gpuFieldReduceModule() -> const GpuWorkModule&;
auto gpuFieldGatherModule() -> const GpuWorkModule&;
auto gpuParticleModule() -> const GpuWorkModule&;
auto fluid3DModule() -> const GpuWorkModule&;
auto fluid3DSurfaceEventsModule() -> const GpuWorkModule&;
auto fluid3DTextureModule() -> const GpuWorkModule&;
auto fluid3DLightModule() -> const GpuWorkModule&;
auto fluid3DLightPointsModule() -> const GpuWorkModule&;
auto proceduralModule() -> const GpuWorkModule&;
auto fluidModule() -> const GpuWorkModule&;
auto gpuLiveModule() -> const GpuWorkModule&;
auto gpuMirroredModule() -> const GpuWorkModule&;

// The compute programs of one module, shared by every player and owned by sharedCompute: never free them here.
struct GpuWorkPrograms {
    std::vector<godot::RID> shaders, pipelines;
    gpu_work::Module module = gpu_work::Module::ParticleSort;

    auto ready() const -> bool { return !pipelines.empty(); }
    // kernels: a bit for each one wanted; the others can follow in a later call. first: other GLSL for kernel 0 (#326), under this name.
    auto create(godot::RenderingDevice& device, gpu_work::Module module, godot::String& error, std::uint32_t kernels = 0xffffffffu,
        const GpuWorkKernel* first = nullptr) -> Result;
};

// The buffers that lists make for one renderer, and the uniform sets of its kernels. They are kept from list to list; a buffer grows.
class GpuKeptBuffers final {
public:
    // The buffer of this name, with at least count entries. Not valid: no memory. A new one holds anything: every list writes a buffer before it
    // reads it, brings contents, or asks for a clear (Resource::clear). Large ones are asked for at setup, not in the first recorded frame.
    // slot: a name out of the module's generated header (Shaders/<module>.h, for example GpuRenderSlot::Outputs), never a number.
    template <typename Slot>
    auto get(godot::RenderingDevice& device, gpu_work::Module module, Slot slot, std::uint32_t stride, std::uint32_t count) -> godot::RID
    {
        static_assert(std::is_enum_v<Slot>, "a slot is a name out of the module's generated header");
        return numbered(device, static_cast<std::uint32_t>(module), static_cast<std::uint32_t>(slot), stride, count);
    }
    // The same by number: for the executor, which has it from the list.
    auto numbered(godot::RenderingDevice& device, std::uint32_t module, std::uint32_t slot, std::uint32_t stride, std::uint32_t count) -> godot::RID;
    // Use this buffer for a name instead of making one: it stays the caller's. Before each list that uses it.
    template <typename Slot>
    void lend(gpu_work::Module module, Slot slot, std::uint64_t bytes, const godot::RID& buffer)
    {
        static_assert(std::is_enum_v<Slot>, "a slot is a name out of the module's generated header");
        lendNumbered(static_cast<std::uint32_t>(module), static_cast<std::uint32_t>(slot), bytes, buffer);
    }
    // Constants that are too many for push constants; number: which of the different ones in the list. Uploaded when they changed. Not inside a
    // compute list.
    auto constants(godot::RenderingDevice& device, std::uint32_t module, std::uint32_t number, const std::uint8_t* values, std::uint32_t bytes) -> godot::RID;
    // The set of a kernel; parameters: its uniform buffer, if it has one. A buffer or texture that is not valid is one the kernel does not read;
    // Godot wants one all the same. The stand-ins for textures are 2D: a list names its own for a volume.
    auto uniforms(godot::RenderingDevice& device, const godot::RID& shader, std::vector<godot::RID>& buffers, const godot::RID& parameters = {},
        const GpuWorkSlot* slots = nullptr) -> godot::RID;
    auto bytes() const -> std::uint64_t; // of the buffers it made
    void release(godot::RenderingDevice& device);

    // Room for recordGpuWork, kept from frame to frame: the buffers of the list, a set for each run of dispatches, one binding, and the bytes
    // of the constants and of the contents that a list brings.
    std::vector<godot::RID> listBuffers, listSets, bound;
    std::vector<std::uint32_t> listConstants; // where the different constants of the list that have a uniform buffer lie in its data
    godot::PackedByteArray push, upload;
    godot::RID sampler; // the caller's, for modules with textures: linear, and it clamps or repeats as the module wants; set before each list

private:
    void lendNumbered(std::uint32_t module, std::uint32_t slot, std::uint64_t bytes, const godot::RID& buffer);

    struct Buffer {
        std::uint32_t module, slot;
        std::uint64_t bytes;
        godot::RID buffer;
        bool lent;
    };
    struct Constants {
        std::uint32_t module, number;
        std::vector<std::uint8_t> values;
        godot::RID buffer;
    };
    struct Set {
        godot::RID shader, set, parameters;
        std::vector<godot::RID> buffers;
    };
    std::vector<Buffer> kept;
    std::vector<Constants> uniformBuffers;
    godot::RID noTexture, noImage; // for bindings that a kernel does not read
    std::vector<Set> sets;
};

// The programs of the modules that a list uses: of one, or of several that lie behind each other.
struct GpuWorkProgramSpan {
    const GpuWorkPrograms* first;
    std::uint32_t count;

    GpuWorkProgramSpan(const GpuWorkPrograms& one) : first(&one), count(1) {}
    template <std::size_t Count>
    GpuWorkProgramSpan(const std::array<GpuWorkPrograms, Count>& several) : first(several.data()), count(static_cast<std::uint32_t>(Count)) {}
};

// Copies the first bytes of a buffer for the CPU (0: all of it), outside a compute list. Some frames later Core gets them with the tag
// (gpu::loneReadbacks), or learns that they are lost: also when this returns false.
auto copyForCpu(godot::RenderingDevice& device, const godot::RID& buffer, std::uint32_t bytes, std::uint32_t tag) -> bool;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
inline std::atomic<int> loseReadbacks{0}; // the next copies come back empty
#endif

// Records a list in one compute list; with Repeats or read-backs in several, and then without open and into. given: the external buffers. result: a resource of the list,
// whose buffer comes back in resultBuffer. open: the compute list stays open for passes of the caller, who ends it. into: a compute list that is
// open already and has a barrier behind its last pass; it stays open, with a barrier behind. A list with contents or clears is refused there: Godot has none inside one.
// False: nobody sees the list, and its read-backs are lost.
auto recordGpuWork(godot::RenderingDevice& device, GpuWorkProgramSpan programs, const gpu_work::List& list, const godot::RID* given,
    std::uint32_t givenCount, GpuKeptBuffers& kept, std::uint32_t result, godot::RID& resultBuffer,
    std::int64_t* open = nullptr, std::int64_t into = -1) -> bool;

// The same in two parts, for several lists in one compute list: first the buffers, their contents and the sets of each, then their dispatches
// into the open one. work and kept stay as they are in between. Without Repeats and read-backs.
auto prepareGpuWork(godot::RenderingDevice& device, GpuWorkProgramSpan programs, const gpu_work::List& work, const godot::RID* given,
    std::uint32_t givenCount, GpuKeptBuffers& kept, bool contents = true) -> bool;
auto dispatchGpuWork(godot::RenderingDevice& device, GpuWorkProgramSpan programs, const gpu_work::List& work, GpuKeptBuffers& kept,
    std::int64_t list, bool barrier = true) -> bool;

} // namespace liberafx::godot_adapter::gpu_detail
