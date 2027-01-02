// #302 (docs/design/project-renderers.md) a project's own renderer: the classes that a game sees. A script or a C++ class derives
// from LiberaRenderer and is registered by the name in its card's file. Main thread.
#pragma once
#include "liberafx/engine/Renderer/LbRendererFrame.h"
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/gdvirtual.gen.inc>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <cstdint>
#include <memory>
#include <string>

namespace liberafx::godot_adapter {

// What stays the same for one draw.
class LiberaRendererSetup final : public godot::RefCounted {
    GDCLASS(LiberaRendererSetup, godot::RefCounted)
public:
    void assign(std::uint64_t effect, std::uint64_t parent, const godot::Ref<godot::Material>& material, int globalOrder,
        std::shared_ptr<const draw::Draw> draw);
    godot::Object* get_effect() const;
    godot::Node3D* get_parent() const;
    godot::Ref<godot::Material> get_material() const { return material_; }
    int get_global_order() const { return globalOrder_; }
    // The card's parameter of that id, or fallback: a bool, an int, a float, a String, a Vector2, a Vector3 or, with four numbers, a Color.
    godot::Variant get_value(const godot::String& id, const godot::Variant& fallback) const;

protected:
    static void _bind_methods();

private:
    std::uint64_t effect_ = 0, parent_ = 0;
    godot::Ref<godot::Material> material_;
    int globalOrder_ = 0;
    std::shared_ptr<const draw::Draw> draw_;
};

// The living particles of one draw in one frame. It answers inside _draw only; the arrays it gives are copies.
class LiberaRendererFrame final : public godot::RefCounted {
    GDCLASS(LiberaRendererFrame, godot::RefCounted)
public:
    void open(const draw::RendererFrame* frame) { frame_ = frame; }
    std::int64_t get_count() const;
    godot::Vector3 get_origin() const;
    godot::Transform3D get_draw_matrix() const;
    bool has_camera() const;
    godot::Transform3D get_camera_transform() const;
    bool has_bounds() const;
    godot::AABB get_bounds() const;
    godot::PackedStringArray get_column_names() const;
    // By the output's size: PackedFloat32Array, PackedVector2Array, PackedVector3Array, and PackedColorArray for four numbers.
    godot::Variant get_column(const godot::String& name) const;
    godot::PackedInt64Array get_ids() const;
    godot::PackedFloat32Array get_ages() const;
    godot::PackedFloat32Array get_lives() const;

protected:
    static void _bind_methods();

private:
    auto reading() const -> const draw::RendererFrame*; // null outside _draw, with an error
    const draw::RendererFrame* frame_ = nullptr;
};

class LiberaRenderer : public godot::RefCounted {
    GDCLASS(LiberaRenderer, godot::RefCounted)
public:
    void begin(const godot::Ref<LiberaRendererSetup>& setup);
    void draw(const godot::Ref<LiberaRendererFrame>& frame);
    void end();
    GDVIRTUAL1(_begin, godot::Ref<LiberaRendererSetup>)
    GDVIRTUAL1(_draw, godot::Ref<LiberaRendererFrame>)
    GDVIRTUAL0(_end)

protected:
    static void _bind_methods();
};

class LiberaRenderers final : public godot::Object {
    GDCLASS(LiberaRenderers, godot::Object)
public:
    // name and type_id: the fields "renderer" and "typeId" of the card's file. factory gives a new LiberaRenderer for each draw.
    static bool add(const godot::String& name, const godot::String& typeId, const godot::Callable& factory);
    static bool remove(const godot::String& name);

protected:
    static void _bind_methods();
};

namespace project_renderers {
struct Entry final {
    std::string typeId; // idText
    godot::Callable factory;
    bool failed = false; // its factory gives no LiberaRenderer, and the log says so
};
auto version() noexcept -> std::uint64_t; // another one after every change of the list
auto find(const draw::ProjectRenderer& renderer) -> std::shared_ptr<Entry>; // null: nobody draws it
auto missing(const draw::ProjectRenderer& renderer) -> godot::String; // why its draw is left out
void registerClasses();
void release(); // the callables, before the library goes
} // namespace project_renderers

} // namespace liberafx::godot_adapter
