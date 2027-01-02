#include "LiberaFxGodotRenderers.h"
#include "../Sprite/LiberaFxGodotSprites.h"
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <unordered_map>
#include <utility>

namespace liberafx::godot_adapter {

namespace project_renderers {
namespace {
struct List final {
    std::unordered_map<std::string, std::shared_ptr<Entry>> entries;
    std::uint64_t version = 1;
};
auto list() -> List&
{
    static auto value = List{};
    return value;
}
auto matrix(const std::array<double, 16>& rows) -> godot::Transform3D
{
    const auto column = [&](int index) { return godot::Vector3(rows[index], rows[4 + index], rows[8 + index]); };
    return godot::Transform3D(godot::Basis(column(0), column(1), column(2)), column(3));
}
auto floats(const float* values, std::size_t count) -> godot::PackedFloat32Array
{
    auto out = godot::PackedFloat32Array{};
    out.resize(static_cast<std::int64_t>(count));
    if (values) std::copy_n(values, count, out.ptrw());
    return out;
}
template <class Array, class Make>
auto rows(const float* values, std::size_t count, std::size_t width, const Make& make) -> Array
{
    auto out = Array{};
    out.resize(static_cast<std::int64_t>(count));
    auto* to = out.ptrw();
    for (auto index = std::size_t{}; values && index < count; ++index, values += width) to[index] = make(values);
    return out;
}
} // namespace

auto version() noexcept -> std::uint64_t { return list().version; }

auto find(const draw::ProjectRenderer& renderer) -> std::shared_ptr<Entry>
{
    const auto at = list().entries.find(renderer.name);
    return at != list().entries.end() && at->second->typeId == sprites::idText(renderer.typeId) ? at->second : nullptr;
}

auto missing(const draw::ProjectRenderer& renderer) -> godot::String
{
    const auto name = godot::String::utf8(renderer.name.c_str());
    const auto at = list().entries.find(renderer.name);
    if (at == list().entries.end()) return "no renderer '" + name + "' is registered, so its draw is left out.";
    return "the renderer '" + name + "' is registered with the type id " + godot::String(at->second->typeId.c_str()) + ", and the effect's card has " +
        godot::String(sprites::idText(renderer.typeId).c_str()) + ", so its draw is left out.";
}

void registerClasses()
{
    godot::ClassDB::register_class<LiberaRendererSetup>();
    godot::ClassDB::register_class<LiberaRendererFrame>();
    godot::ClassDB::register_class<LiberaRenderer>();
    godot::ClassDB::register_class<LiberaRenderers>();
}

void release() { list().entries.clear(); }
} // namespace project_renderers

void LiberaRendererSetup::assign(std::uint64_t effect, std::uint64_t parent, const godot::Ref<godot::Material>& material, int globalOrder,
    std::shared_ptr<const draw::Draw> draw)
{
    effect_ = effect;
    parent_ = parent;
    material_ = material;
    globalOrder_ = globalOrder;
    draw_ = std::move(draw);
}

godot::Object* LiberaRendererSetup::get_effect() const { return godot::ObjectDB::get_instance(effect_); }
godot::Node3D* LiberaRendererSetup::get_parent() const { return godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(parent_)); }

godot::Variant LiberaRendererSetup::get_value(const godot::String& id, const godot::Variant& fallback) const
{
    if (!draw_ || !draw_->project) return fallback;
    const auto wanted = id.utf8();
    for (const auto& item : draw_->project->values)
    {
        if (item.id != wanted.get_data()) continue;
        const auto& number = item.value;
        if (item.type == draw::RendererValueType::String) return godot::String::utf8(item.text.c_str());
        if (item.width == 2) return godot::Vector2(number[0], number[1]);
        if (item.width == 3) return godot::Vector3(number[0], number[1], number[2]);
        if (item.width == 4) return godot::Color(number[0], number[1], number[2], number[3]);
        if (item.type == draw::RendererValueType::Bool) return number[0] != 0;
        if (item.type == draw::RendererValueType::Int) return static_cast<std::int64_t>(number[0]);
        return number[0];
    }
    return fallback;
}

void LiberaRendererSetup::_bind_methods()
{
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("get_effect"), &LiberaRendererSetup::get_effect);
    ClassDB::bind_method(D_METHOD("get_parent"), &LiberaRendererSetup::get_parent);
    ClassDB::bind_method(D_METHOD("get_material"), &LiberaRendererSetup::get_material);
    ClassDB::bind_method(D_METHOD("get_global_order"), &LiberaRendererSetup::get_global_order);
    ClassDB::bind_method(D_METHOD("get_value", "id", "fallback"), &LiberaRendererSetup::get_value, godot::Variant());
}

auto LiberaRendererFrame::reading() const -> const draw::RendererFrame*
{
    if (!frame_) godot::UtilityFunctions::push_error("LIBERA FX: a LiberaRendererFrame answers inside _draw only. Keep the arrays, not the frame.");
    return frame_;
}

std::int64_t LiberaRendererFrame::get_count() const
{
    const auto* frame = reading();
    return frame ? static_cast<std::int64_t>(frame->count()) : 0;
}

godot::Vector3 LiberaRendererFrame::get_origin() const
{
    const auto* frame = reading();
    return frame ? godot::Vector3(frame->origin()[0], frame->origin()[1], frame->origin()[2]) : godot::Vector3{};
}

godot::Transform3D LiberaRendererFrame::get_draw_matrix() const
{
    const auto* frame = reading();
    return frame ? project_renderers::matrix(frame->drawMatrix()) : godot::Transform3D{};
}

bool LiberaRendererFrame::has_camera() const
{
    const auto* frame = reading();
    return frame && frame->hasCamera();
}

// Core's third column looks forward; Godot's camera looks along -Z.
godot::Transform3D LiberaRendererFrame::get_camera_transform() const
{
    const auto* frame = reading();
    if (!frame || !frame->hasCamera()) return {};
    auto camera = project_renderers::matrix(frame->camera());
    camera.basis.set_column(2, -camera.basis.get_column(2));
    return camera;
}

bool LiberaRendererFrame::has_bounds() const
{
    const auto* frame = reading();
    return frame && frame->hasBounds();
}

godot::AABB LiberaRendererFrame::get_bounds() const
{
    const auto* frame = reading();
    if (!frame || !frame->hasBounds()) return {};
    const auto low = godot::Vector3(frame->boundsMin()[0], frame->boundsMin()[1], frame->boundsMin()[2]);
    return godot::AABB(low, godot::Vector3(frame->boundsMax()[0], frame->boundsMax()[1], frame->boundsMax()[2]) - low);
}

godot::PackedStringArray LiberaRendererFrame::get_column_names() const
{
    auto names = godot::PackedStringArray{};
    if (const auto* frame = reading())
        for (auto index = std::size_t{}; index < frame->columnCount(); ++index) names.append(godot::String::utf8(frame->columnInfo(index)->id));
    return names;
}

godot::Variant LiberaRendererFrame::get_column(const godot::String& name) const
{
    const auto* frame = reading();
    if (!frame) return {};
    const auto index = frame->findColumn(name.utf8().get_data());
    if (index < 0)
    {
        godot::UtilityFunctions::push_error("LIBERA FX: the renderer's card has no output '", name, "'. It has: ", godot::String(", ").join(get_column_names()));
        return {};
    }
    const auto at = static_cast<std::size_t>(index);
    const auto* values = frame->columnValues(at);
    const auto count = frame->count();
    switch (frame->columnInfo(at)->width)
    {
        case 1: return project_renderers::floats(values, count);
        case 2: return project_renderers::rows<godot::PackedVector2Array>(values, count, 2, [](const float* row) { return godot::Vector2(row[0], row[1]); });
        case 3: return project_renderers::rows<godot::PackedVector3Array>(values, count, 3, [](const float* row) { return godot::Vector3(row[0], row[1], row[2]); });
        default: return project_renderers::rows<godot::PackedColorArray>(values, count, 4, [](const float* row) { return godot::Color(row[0], row[1], row[2], row[3]); });
    }
}

godot::PackedInt64Array LiberaRendererFrame::get_ids() const
{
    auto out = godot::PackedInt64Array{};
    const auto* frame = reading();
    if (!frame || frame->count() == 0) return out;
    out.resize(static_cast<std::int64_t>(frame->count()));
    auto* to = out.ptrw();
    for (auto index = std::size_t{}; index < frame->count(); ++index) to[index] = static_cast<std::int64_t>(frame->ids()[index]);
    return out;
}

godot::PackedFloat32Array LiberaRendererFrame::get_ages() const
{
    const auto* frame = reading();
    return frame ? project_renderers::floats(frame->ages(), frame->count()) : godot::PackedFloat32Array{};
}

godot::PackedFloat32Array LiberaRendererFrame::get_lives() const
{
    const auto* frame = reading();
    return frame ? project_renderers::floats(frame->lives(), frame->count()) : godot::PackedFloat32Array{};
}

void LiberaRendererFrame::_bind_methods()
{
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("get_count"), &LiberaRendererFrame::get_count);
    ClassDB::bind_method(D_METHOD("get_origin"), &LiberaRendererFrame::get_origin);
    ClassDB::bind_method(D_METHOD("get_draw_matrix"), &LiberaRendererFrame::get_draw_matrix);
    ClassDB::bind_method(D_METHOD("has_camera"), &LiberaRendererFrame::has_camera);
    ClassDB::bind_method(D_METHOD("get_camera_transform"), &LiberaRendererFrame::get_camera_transform);
    ClassDB::bind_method(D_METHOD("has_bounds"), &LiberaRendererFrame::has_bounds);
    ClassDB::bind_method(D_METHOD("get_bounds"), &LiberaRendererFrame::get_bounds);
    ClassDB::bind_method(D_METHOD("get_column_names"), &LiberaRendererFrame::get_column_names);
    ClassDB::bind_method(D_METHOD("get_column", "name"), &LiberaRendererFrame::get_column);
    ClassDB::bind_method(D_METHOD("get_ids"), &LiberaRendererFrame::get_ids);
    ClassDB::bind_method(D_METHOD("get_ages"), &LiberaRendererFrame::get_ages);
    ClassDB::bind_method(D_METHOD("get_lives"), &LiberaRendererFrame::get_lives);
}

void LiberaRenderer::begin(const godot::Ref<LiberaRendererSetup>& setup) { GDVIRTUAL_CALL(_begin, setup); }
void LiberaRenderer::draw(const godot::Ref<LiberaRendererFrame>& frame) { GDVIRTUAL_CALL(_draw, frame); }
void LiberaRenderer::end() { GDVIRTUAL_CALL(_end); }

void LiberaRenderer::_bind_methods()
{
    GDVIRTUAL_BIND(_begin, "setup");
    GDVIRTUAL_BIND(_draw, "frame");
    GDVIRTUAL_BIND(_end);
}

bool LiberaRenderers::add(const godot::String& name, const godot::String& typeId, const godot::Callable& factory)
{
    const auto id = typeId.to_lower();
    if (name.is_empty() || id.length() != 36 || !factory.is_valid())
    {
        godot::UtilityFunctions::push_error("LIBERA FX: the renderer '", name, "' is not registered: it needs the name and the typeId in its card's file, "
            "and a Callable that gives a new LiberaRenderer.");
        return false;
    }
    auto entry = std::make_shared<project_renderers::Entry>();
    entry->typeId = id.utf8().get_data();
    entry->factory = factory;
    auto& list = project_renderers::list();
    list.entries[name.utf8().get_data()] = std::move(entry);
    ++list.version;
    return true;
}

bool LiberaRenderers::remove(const godot::String& name)
{
    auto& list = project_renderers::list();
    if (list.entries.erase(name.utf8().get_data()) == 0) return false;
    ++list.version;
    return true;
}

void LiberaRenderers::_bind_methods()
{
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_static_method("LiberaRenderers", D_METHOD("register", "name", "type_id", "factory"), &LiberaRenderers::add);
    ClassDB::bind_static_method("LiberaRenderers", D_METHOD("unregister", "name"), &LiberaRenderers::remove);
}

} // namespace liberafx::godot_adapter
