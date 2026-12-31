// What the effects ask for on the screen, as each camera sees it, and how the passes of Godot get onto a camera (docs/design/post-process.md
// #526, #131). LiberaPostProcessEffect (a CompositorEffect, after transparent and before tone mapping) draws the render target slots of a
// view; the LiberaScreenEffect entries after it, one for each module, change the picture.
#pragma once
#include "liberafx/engine/Renderer/LbRadialBlur.h"
#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <atomic>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace godot { class Camera3D; class Compositor; }

namespace liberafx::godot_adapter {
namespace render_targets { class RenderTargetPass; }

// What one effect asks of the modules as one camera sees it.
struct SeenEntries final {
    std::uint64_t camera = 0; // ObjectID
    std::array<post_process::ModuleEntry, post_process::kLbModules> modules{};
    std::size_t count = 0;
    std::vector<post_process::RadialBlurPoint> blur; // #556: the places of its radial blur
};
// Replaces everything `player` published before with what the cameras see (none withdraws). Main thread.
void publishPostProcessEntries(std::uint64_t player, const std::vector<SeenEntries>& seen);
// Removes the player's entries from every view (stop, finish, exit tree).
void withdrawPostProcessEntries(std::uint64_t player);
// Adds what the effects ask of the modules in the view of `camera` (#526). Main thread.
void moduleEntries(std::uint64_t camera, std::vector<post_process::ModuleEntry>& entries, std::vector<post_process::RadialBlurPoint>& blur);
// The compositor that draws `camera`, a camera in the tree: its own, else the World3D's (WorldEnvironment; shared: it draws
// every camera of the world), else a new one put on the camera. Main thread.
auto drawingCompositor(godot::Camera3D* camera, bool& shared) -> godot::Ref<godot::Compositor>;
// Puts a LiberaPostProcessEffect on the compositor that draws `camera`: the camera's own, else the World3D's
// (WorldEnvironment), else a new Compositor on the camera. Main thread; no-op when one is already there. The effect
// draws the render target slots (#131): players with renderers under a Render Texture target call it too.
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
    std::int64_t camera_ = 0; // Camera3D instance id; 0 = match the published view by camera transform
    // The World3D scenario its camera draws (render target draws of other worlds are skipped); 0 = any.
    std::atomic<std::uint64_t> scenario_{0};
    std::unique_ptr<render_targets::RenderTargetPass> renderTargets_;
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
