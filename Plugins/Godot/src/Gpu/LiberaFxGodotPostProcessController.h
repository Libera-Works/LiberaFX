// LiberaPostProcessController (#526, docs/design/post-process.md §4): place one in the world, and what the playing effects ask for on the
// screen reaches the materials of Godot's own post process. Without one no effect changes the screen.
#pragma once
#include "liberafx/Numbers.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <algorithm>
#include <array>

namespace liberafx::godot_adapter {

class LiberaPostProcessController final : public godot::Node
{
    GDCLASS(LiberaPostProcessController, godot::Node)

public:
    enum Module { // the numbers of Core/Shared/PostProcess/Modules.json
        MODULE_DISTORTION = 1,
        MODULE_RADIAL_BLUR = 2,
        MODULE_CHROMATIC_ABERRATION = 3,
        MODULE_NEGATIVE = 4,
        MODULE_VIGNETTE = 5,
        MODULE_FLASH = 6,
    };
    static constexpr auto moduleHint = "Distortion:1,Radial Blur:2,Chromatic Aberration:3,Negative:4,Vignette:5,Flash:6";

    void set_enabled(bool on);
    bool is_enabled() const { return enabled_; }
    void set_weight(double weight);
    double get_weight() const { return weight_; }
    void set_module_weight(int module, double weight);
    double get_module_weight(int module) const;
    // #556: how often the radial blur reads the picture for each pixel, 8 to 48. A cost, so the game sets it and not the effect.
    void set_radial_blur_taps(int taps) { taps_ = std::clamp<int>(taps, LIBERA_RADIAL_BLUR_FEWEST_TAPS, LIBERA_RADIAL_BLUR_MOST_TAPS); }
    int get_radial_blur_taps() const { return taps_; }
    // What the camera got in its last frame, with the weights; empty when the module changed nothing.
    godot::PackedFloat32Array get_module_values(const godot::Camera3D* camera, int module) const;
    // Adds what is missing of LIBERA's passes, in the shipped order. False when nothing was missing.
    static bool add_passes(const godot::Ref<godot::Compositor>& compositor);
    godot::PackedStringArray _get_configuration_warnings() const override;

    bool isEnabled() const { return enabled_; }
    // Everything together, 0 to 1.
    double weightOf(post_process::Module module) const;

protected:
    static void _bind_methods();
    void _notification(int what);

private:
    godot::Callable addButton() const;
    void addToScene();
    void tellEffects() const;

    bool enabled_ = true;
    double weight_ = 1;
    int taps_ = LIBERA_RADIAL_BLUR_DEFAULT_TAPS;
    std::array<double, post_process::kLbModules> modules_ = {1, 1, 1, 1, 1, 1};
};

} // namespace liberafx::godot_adapter
VARIANT_ENUM_CAST(liberafx::godot_adapter::LiberaPostProcessController::Module);
