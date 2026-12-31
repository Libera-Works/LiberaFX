// LiberaScreenRect (#526, docs/design/post-process.md §5.3): one module after tone mapping. A Control over its viewport, in a CanvasLayer; its
// material reads the picture below it and the values of the viewport's camera. Main thread.
#pragma once
#include "LiberaFxGodotScreenValues.h"

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2drd.hpp>

#include <array>

namespace liberafx::godot_adapter {

class LiberaScreenRect final : public godot::Control
{
    GDCLASS(LiberaScreenRect, godot::Control)

public:
    LiberaScreenRect();
    ~LiberaScreenRect() override;
    void set_module(int module);
    int get_module() const { return module_; }
    // Right before the frame is drawn: takes the view's values and adds what the rect needs of it.
    void update(screen_values::View& view);

protected:
    static void _bind_methods();
    void _notification(int what);

private:
    void prepareMaterial();
    void giveBlur(const screen_values::View& view);
    auto copyFor(const godot::Vector2i& size) -> godot::RID;
    void releaseCopy();

    int module_ = 1;
    bool shown_ = false;
    godot::Ref<godot::ShaderMaterial> used_; // this rect's own copy of the material: each view has other values
    godot::Ref<godot::Texture2DRD> texture_;
    godot::RID copy_;
    godot::Vector2i copySize_;
    std::array<godot::StringName, post_process::kLbModuleProperties> names_;
};

} // namespace liberafx::godot_adapter
