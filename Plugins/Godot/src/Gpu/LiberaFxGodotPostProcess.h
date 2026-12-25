// Post Process Screens and render targets in Godot (docs/design/post-process.md #112, #131). Every LiberaFxEffect publishes its root
// Screens as seen by each camera that draws it (main thread, after each advance); LiberaPostProcessEffect (a
// CompositorEffect, after transparent and before tone mapping) merges every player's entries for its camera and
// applies the whole block with the shared composite shader (Shader SDK post-process, Options.x = 1: Godot has no
// native equivalent for most of the colour part): computed in Forward+, drawn in Mobile (#387). The views live in a mutex-guarded registry because the
// compositor runs on the render thread.
#pragma once
#include "LiberaFxGodotPostProcessDraw.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"
#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <atomic>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace godot { class Camera3D; class Compositor; class RenderingDevice; class PackedByteArray; }

namespace liberafx::godot_adapter {
namespace render_targets { class RenderTargetPass; }

// The Screens of one effect as one camera sees them.
struct SeenEntries final {
    std::uint64_t camera = 0; // ObjectID
    std::array<post_process::Entry, 16> entries{};
    std::size_t count = 0;
    std::array<post_process::ModuleEntry, post_process::kLbModules> modules{}; // #526, in a world with a Controller; then no entries
    std::size_t moduleCount = 0;
};
// Replaces everything `player` published before with what the cameras see (none withdraws). Main thread.
void publishPostProcessEntries(std::uint64_t player, const std::vector<SeenEntries>& seen);
// Removes the player's entries from every view (stop, finish, exit tree).
void withdrawPostProcessEntries(std::uint64_t player);
// The merged block for a drawing camera: by instance id when the effect knows it, else the published view whose
// camera is nearest to the render transform, unless a camera without entries is nearer (#387: split screen under one
// WorldEnvironment). False when nothing takes part (skip the pass). Any thread.
bool mergedPostProcessBlock(std::uint64_t camera, const godot::Transform3D& renderTransform, post_process::Block& block);
// Adds what the effects ask of the modules in the view of `camera` (#526). Main thread.
void moduleEntries(std::uint64_t camera, std::vector<post_process::ModuleEntry>& entries);
// The compositor that draws `camera`, a camera in the tree: its own, else the World3D's (WorldEnvironment; shared: it draws
// every camera of the world), else a new one put on the camera. Main thread.
auto drawingCompositor(godot::Camera3D* camera, bool& shared) -> godot::Ref<godot::Compositor>;
// Puts a LiberaPostProcessEffect on the compositor that draws `camera`: the camera's own, else the World3D's
// (WorldEnvironment), else a new Compositor on the camera. Main thread; no-op when one is already there. The effect
// also draws render target slots (#131): players with renderers under a Render Texture target call it too.
void ensurePostProcessEffect(godot::Camera3D* camera);
// #526: the camera draws with something that the modules change. A camera that no Compositor of the game draws gets one with every
// module in the shipped order; one of the game stays as it is, and a warning says once what to do when no module is in it.
void ensureScreenEffects(godot::Camera3D* camera, bool rects);
// Adds what is missing of LiberaPostProcessEffect (first) and one LiberaScreenEffect for each module. True: something was added.
auto addScreenEffects(godot::Compositor& compositor, std::int64_t camera) -> bool;
void registerPostProcessClasses();
// Extension shutdown.
void shutdownPostProcess();

class LiberaPostProcessEffect final : public godot::CompositorEffect {
    GDCLASS(LiberaPostProcessEffect, godot::CompositorEffect)
    godot::RID shader_, pipeline_, sampler_, distortion_, source_;
    PostProcessDraw draw_;
    int sourceWidth_ = 0, sourceHeight_ = 0;
    std::int64_t sourceFormat_ = 0;
    std::int64_t camera_ = 0; // Camera3D instance id; 0 = match the published view by camera transform
    // The World3D scenario its camera draws (render target draws of other worlds are skipped); 0 = any.
    std::atomic<std::uint64_t> scenario_{0};
    std::unique_ptr<render_targets::RenderTargetPass> renderTargets_;
    bool failed_ = false, warnedFormat_ = false;
    bool ensureShared();
    bool ensurePipeline();
    bool ensureSource(int width, int height, std::int64_t format, bool drawn);
    void dispatch(godot::RenderingDevice& rd, const godot::RID& from, const godot::RID& to,
        const godot::PackedByteArray& constants, int width, int height, const godot::RID& distortion);
protected:
    static void _bind_methods();
public:
    LiberaPostProcessEffect();
    ~LiberaPostProcessEffect() override;
    void set_camera_id(std::int64_t id) { camera_ = id; }
    void setScenario(std::uint64_t scenario) { scenario_ = scenario; }
    std::int64_t get_camera_id() const { return camera_; }
    void _render_callback(int32_t type, godot::RenderData* data) override;
};

}
