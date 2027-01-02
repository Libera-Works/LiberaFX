// #151 fix 2b (docs/design/cpu-particle-speed.md, "Fix 2b"): a CPU Sprite Renderer drawn through Godot's GPU sprite
// chain. The CPU particles are packed by Core (liberafx/engine/Renderer/LbCpuSpriteGpu.h) and uploaded; the GPU Render Graph, the
// per-particle sort and the sprite-instances kernel (CPU flag: part-major instances, the CPU instance random) then
// write the renderer's own MultiMesh buffer and channels 4-19 into an RGBA32F texture, as the GPU Sprite Renderer
// does. The instances equal the CPU path's within float precision. Resources live on the render thread; the main
// thread only packs frames and reads the newest bounds.
// #285 stage 2: a CPU Model Renderer takes the same chain with the model-instances kernel in place of the sprite
// kernels (config.model): Render Graph, sort, then each particle's Transform3D and colour into the MultiMesh buffer,
// as the GPU Model Renderer writes them. Godot reverses culling per instance, not per MultiMesh member, so a pass then
// moves members with a mirrored placement (negative determinant) to the mirrored MultiMesh, as the CPU path does.
#pragma once

#include "liberafx/engine/Host/LbEffectPrograms.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace godot { class RenderingDevice; }
namespace liberafx::godot_adapter::material_parameters {
class Range;
struct Layout;
} // namespace liberafx::godot_adapter::material_parameters

namespace liberafx::godot_adapter::gpu_detail {

// Whether CPU sprites with a GPU program draw through this chain: on unless the environment variable
// LIBERAFX_CPU_SPRITES_GPU is 0 (measurements and comparisons); test hooks may switch it.
auto cpuSpritesOnGpu() -> bool;
void setCpuSpritesOnGpu(bool enabled);

// #304: the programs that CPU sprites and models draw with, also those that only Godot has. Render thread.
auto prepareCpuDrawPrograms(godot::RenderingDevice& device, const host::EffectPrograms& uses, godot::String& error) -> Result;

// What a CPU sprite draw needs on the GPU, fixed for its lifetime.
struct CpuSpriteGpuConfig final {
    std::shared_ptr<const draw::CpuSpriteGpuProgram> program;
    std::uint32_t parts = 1; // composition parts (instances per particle)
    std::vector<float> timeline; // the sprite timeline records (empty without one)
    bool frameBlend = false;
    std::uint32_t sortMode = 0, sortMethod = 0, sortResolution = 0;
    // #226 Cells / Buckets sort over the renderer's Fixed box (effect space).
    bool sortBox = false;
    std::array<double, 3> sortCenter{}, sortExtent{};
    // #285 stage 2: a model draw (model-instances kernel, no sprite channels), and its mesh box (centre and half size
    // in mesh space) for the bounds measured from the written instances; a sprite's quad is (0, 0, 0) +- (0.5, 0.5, 0).
    bool model = false;
    std::array<double, 3> meshCentre{}, meshExtent{0.5, 0.5, 0.0};
    // #300: what the chain writes for the material's parameters; null: the material reads none.
    std::shared_ptr<const material_parameters::Layout> parameters;
    bool channelImage = true; // a sprite's material reads channelTexture (a shared one reads the parameters' texture)
};

// One frame: the packed particles and the values of the CPU evaluator.
struct CpuSpriteGpuFrame final {
    godot::PackedByteArray particles; // count x gpu::gpuParticleBytes(program->particleLayout) bytes
    std::uint32_t count = 0;
    // gpu-render-graph Rows: the view (camera in effect world), then the draw context, row-major.
    std::array<float, 32> renderRows{};
    std::array<float, 4> projection{};
    float sizeScale = 1;
    std::uint32_t qualityTier = 0; // tier + 1, 0 when the game has not provided one
    std::array<float, 2> finish{}; // #290 FinishTime (seconds + 1 while finishing, else 0) and FinishProgress
    float time = 0; // #368: the seconds its scope has run, set only for a graph that reads a clock
    std::array<float, ScopeClock::kLbShared> clock{}; // #562: ScopeClock::shared
    // Effect world to the MultiMesh instance's space, affine rows.
    std::array<float, 12> instanceRows{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    std::array<float, 9> worldAxes{}; // #375: gpu_detail::worldAxes of the effect's basis
    // #285 stage 2, models: the host mesh axes in effect space (gpu-model-instances Rows 3-5, one row per effect axis:
    // row k holds the k-th effect component of host axes X, Y and Z), so the mesh's own axes follow the effect axes.
    std::array<float, 12> modelRows{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    // Auto bounds from the CPU positions (cpu-particle-speed.md, "Bounds"): this frame's position box in the instance's
    // space; when valid, the written instances are downloaded to measure how far the sprites reach past it.
    liberafx::CpuSpriteGpuBox positions;
    // #265 draw batching (docs/design/draw-batching.md): a batch frame names its members' frames instead of packing
    // their particles (particles and custom stay empty; the render thread copies each member's arrays once into the
    // batch buffers) and holds kLbSegmentVectors float4 per member (kLbSegment* below); count is the members' total. The
    // view, projection and instance rows above are the batch's (its first member's view for the sort camera).
    std::vector<std::shared_ptr<const CpuSpriteGpuFrame>> members;
    std::vector<float> segments;
    // #265 Procedural Material: a member frame's particle values (LiberaParticleMaterialValues, part-major, count x
    // parts; shared with its renderer's array, not copied). A batch frame with valueParts uploads every member's at its
    // offset on the render thread (valuesTexture) instead of the main thread packing them into one array.
    godot::PackedByteArray values;
    std::uint32_t valueParts = 0;
    // #300: where config.parameters' values go; null: nowhere (the texture is full).
    std::shared_ptr<const material_parameters::Range> parameterRange;
};

// #265: a member's segment in a batch frame (GpuRenderGraphBatch Segments): 0-3 view rows, 4-7 draw rows, 8 (origin
// offset in effect space, Draw scale), 9 (quality tier + 1
// as float bits, Finish State, time), 10 and 11 (the other clocks). Kept as one binding so per-view batch constants (#285) can replace the view rows later.
constexpr std::uint32_t kLbSegmentVectors = 12;
// Appends frame's segment to segments, with offset (the member's origin minus the batch origin, effect space).
void appendSegment(const CpuSpriteGpuFrame& frame, const std::array<double, 3>& offset, std::vector<float>& segments);

class CpuSpriteGpu final {
public:
    explicit CpuSpriteGpu(CpuSpriteGpuConfig config);
    ~CpuSpriteGpu();
    CpuSpriteGpu(const CpuSpriteGpu&) = delete;
    auto operator=(const CpuSpriteGpu&) -> CpuSpriteGpu& = delete;

    // Main thread: room for count particles (grown by powers of two on the render thread, which this waits for).
    auto reserve(std::uint32_t count, godot::String& error) -> Result;
    // #617: Godot had no room for the chain's uniform sets in an earlier frame: the draw belongs on the CPU path.
    auto refused() const -> bool;
    // Main thread: queues the frame's chain on the render thread into multiMesh (allocated for count x parts
    // instances); never waits. A model draw also gets its mirrored MultiMesh (allocated for as many instances).
    void submit(const godot::RID& multiMesh, std::shared_ptr<const CpuSpriteGpuFrame> frame,
        const godot::RID& mirrorMultiMesh = godot::RID{});
    // #285 stage 2, models: whether the last frame read back moved a member to the mirrored MultiMesh (a frame or two
    // late; the renderer shows the mirrored instance while it does). True until the first read arrives.
    auto mirrored() const -> bool;
    auto parts() const -> std::uint32_t;
    auto sorted() const -> bool;
    // #265: what makes this chain's draws differ (program packet and layout, parts, timeline, frame blending, sort):
    // equal for two draws of one card of one package, so their draws can share a batch chain.
    auto chainHash() const -> std::uint64_t;
    auto config() const -> const CpuSpriteGpuConfig&;
    // The channel texture (libera_sprite_data) and the drawn-slot texture (libera_slots) the material reads.
    auto channelTexture() const -> godot::Ref<godot::Texture2DRD>;
    auto slotTexture() const -> godot::Ref<godot::Texture2DRD>;
    // #285: the per-instance channel buffer the sprite kernel writes (channels 4-19, as a GPU Sprite Renderer's
    // spriteCustom), for the Render Texture slot pass. Valid after reserve; replaced when the buffers grow.
    auto instanceChannels() const -> godot::RID;
    // #265 batches: room for count particle values (x parts) in valuesTexture (the batch's particle_material_values,
    // written from the member frames' values on the render thread). Main thread; waits only when it grows.
    auto reserveValues(std::uint32_t count, godot::String& error) -> Result;
    auto valuesTexture() const -> godot::Ref<godot::Texture2DRD>;
    // #265: the recycled frames the render thread is done with let go of their values arrays, so their renderer writes
    // its array again without copying it first (copy on write). Main thread.
    void releaseFrameValues();
    // How far the drawn sprites reach past the CPU position box (CpuSpriteGpuReachTracker::margin, instance space):
    // measured from the downloads, else estimate (cpuSpriteGpuSizeReach; negative when there is none); false without
    // either.
    auto reachMargin(double estimate, double& out) const -> bool;
    // #257: a frame to fill, reset like a new one: one the render thread has let go of when there is one (its arrays
    // keep their storage), else a new one. Main thread.
    auto takeFrame() -> std::shared_ptr<CpuSpriteGpuFrame>;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    // Waits for the queued frames and reads count x parts instances (16 floats) and their channels (16 floats).
    auto readInstances(const godot::RID& multiMesh, std::uint32_t count, std::vector<float>& instances,
        std::vector<float>& channels) -> bool;
    // #310: waits for the queued frames and their downloads; the reach the GPU measured last (negative: no instance drawn)
    // and Core's (cpuSpriteGpuReach) of instances against the same position box. False when nothing was measured.
    auto readReach(const std::vector<float>& instances, double& measured, double& reference) -> bool;
#endif

    struct State;
    // #257: what the material was last given (setting a shader parameter every frame costs a name lookup); the
    // renderer sets the parameters again only when these change.
    struct Bound final { godot::RID material, channel, slots, values; bool sorted = false, valid = false; } bound;

private:
    std::shared_ptr<State> state_;
    mutable std::uint64_t chainHash_ = 0; // the configuration never changes: hashed once
    std::array<std::shared_ptr<CpuSpriteGpuFrame>, 4> frames_; // takeFrame's recycled frames (#265: a batch holds one more)
};

} // namespace liberafx::godot_adapter::gpu_detail
