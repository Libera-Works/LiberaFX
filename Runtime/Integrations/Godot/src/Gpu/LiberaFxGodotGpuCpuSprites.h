// #151 fix 2b (docs/design/cpu-particle-speed.md, "Fix 2b"): a CPU Sprite Renderer drawn through Godot's GPU sprite
// chain. The CPU particles are packed by Core (liberafx/LbCpuSpriteGpu.h) and uploaded; the GPU Render Graph, the
// per-particle sort and the sprite-instances kernel (CPU flag: part-major instances, the CPU instance random) then
// write the renderer's own MultiMesh buffer and channels 4-19 into an RGBA32F texture, as the GPU Sprite Renderer
// does. The instances equal the CPU path's within float precision. Resources live on the render thread; the main
// thread only packs frames and reads the newest bounds.
#pragma once

#include "liberafx/LbCpuSpriteGpu.h"
#include "liberafx/LbDrawDescription.h"
#include "liberafx/LbRuntimeResult.h"

#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

// Whether CPU sprites with a GPU program draw through this chain: on unless the environment variable
// LIBERAFX_CPU_SPRITES_GPU is 0 (measurements and comparisons); test hooks may switch it.
auto cpuSpritesOnGpu() -> bool;
void setCpuSpritesOnGpu(bool enabled);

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
};

// One frame: the packed particles and CustomData words, and the values of the CPU evaluator.
struct CpuSpriteGpuFrame final {
    godot::PackedByteArray particles; // count x kLbCpuSpriteGpuParticleWords words
    godot::PackedByteArray custom;    // count x program.customStride floats (empty when 0)
    std::uint32_t count = 0;
    // gpu-render-graph Rows: the view (camera in effect world), then the draw context, row-major.
    std::array<float, 32> renderRows{};
    std::array<float, 4> projection{};
    std::array<float, 4> lodFade{1.0f, 1.0f, 0.0f, 0.0f}; // #249 fade, progress, direction, 0
    float sizeScale = 1;
    std::uint32_t qualityTier = 0; // tier + 1, 0 when the game has not provided one
    // Effect world to the MultiMesh instance's space, affine rows.
    std::array<float, 12> instanceRows{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    // Auto bounds from the CPU positions (cpu-particle-speed.md, "Bounds"): this frame's position box in the instance's
    // space; when valid, the written instances are downloaded to measure how far the sprites reach past it.
    liberafx::CpuSpriteGpuBox positions;
};

class CpuSpriteGpu final {
public:
    explicit CpuSpriteGpu(CpuSpriteGpuConfig config);
    ~CpuSpriteGpu();
    CpuSpriteGpu(const CpuSpriteGpu&) = delete;
    auto operator=(const CpuSpriteGpu&) -> CpuSpriteGpu& = delete;

    // Main thread: room for count particles (grown by powers of two on the render thread, which this waits for).
    auto reserve(std::uint32_t count, godot::String& error) -> Result;
    // Main thread: queues the frame's chain on the render thread into multiMesh (allocated for count x parts
    // instances); never waits.
    void submit(const godot::RID& multiMesh, std::shared_ptr<const CpuSpriteGpuFrame> frame);
    auto parts() const -> std::uint32_t;
    auto sorted() const -> bool;
    // The channel texture (libera_sprite_data) and the drawn-slot texture (libera_slots) the material reads.
    auto channelTexture() const -> godot::Ref<godot::Texture2DRD>;
    auto slotTexture() const -> godot::Ref<godot::Texture2DRD>;
    // #285: the per-instance channel buffer the sprite kernel writes (channels 4-19, as a GPU Sprite Renderer's
    // spriteCustom), for the Render Texture slot pass. Valid after reserve; replaced when the buffers grow.
    auto instanceChannels() const -> godot::RID;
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
#endif

    struct State;
    // #257: what the material was last given (setting a shader parameter every frame costs a name lookup); the
    // renderer sets the parameters again only when these change.
    struct Bound final { godot::RID material, channel, slots; bool sorted = false, valid = false; } bound;

private:
    std::shared_ptr<State> state_;
    std::array<std::shared_ptr<CpuSpriteGpuFrame>, 3> frames_; // takeFrame's recycled frames
};

} // namespace liberafx::godot_adapter::gpu_detail
