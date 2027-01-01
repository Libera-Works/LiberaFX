#include "../Host/LiberaFxGodotEditor.h"
#include "LiberaFxGodotPostProcessController.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotScreenValues.h"

#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

namespace liberafx::godot_adapter {
using namespace godot;

static_assert(post_process::kLbModules == 6, "a new module needs its place in the enum, moduleHint and the properties");

namespace {

auto unit(double value) -> double { return std::isnan(value) ? 0 : std::clamp(value, 0.0, 1.0); }

auto known(int module) -> bool
{
    if (module >= 1 && module <= int(post_process::kLbModules)) return true;
    UtilityFunctions::push_error("LiberaPostProcessController: there is no module ", module, ". Use the constants MODULE_...");
    return false;
}

} // namespace

void LiberaPostProcessController::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &LiberaPostProcessController::set_enabled);
    ClassDB::bind_method(D_METHOD("is_enabled"), &LiberaPostProcessController::is_enabled);
    ClassDB::bind_method(D_METHOD("set_weight", "weight"), &LiberaPostProcessController::set_weight);
    ClassDB::bind_method(D_METHOD("get_weight"), &LiberaPostProcessController::get_weight);
    ClassDB::bind_method(D_METHOD("set_module_weight", "module", "weight"), &LiberaPostProcessController::set_module_weight);
    ClassDB::bind_method(D_METHOD("get_module_weight", "module"), &LiberaPostProcessController::get_module_weight);
    ClassDB::bind_method(D_METHOD("set_radial_blur_taps", "taps"), &LiberaPostProcessController::set_radial_blur_taps);
    ClassDB::bind_method(D_METHOD("get_radial_blur_taps"), &LiberaPostProcessController::get_radial_blur_taps);
    ClassDB::bind_method(D_METHOD("get_module_values", "camera", "module"), &LiberaPostProcessController::get_module_values);
    ClassDB::bind_static_method(get_class_static(), D_METHOD("add_passes", "compositor"), &LiberaPostProcessController::add_passes);
    ClassDB::bind_method(D_METHOD("_get_add_button"), &LiberaPostProcessController::addButton);
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
    ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "weight", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_weight", "get_weight");
    ADD_GROUP("Modules", "");
    const auto module = [](const char* name, Module number) {
        ADD_PROPERTYI(PropertyInfo(Variant::FLOAT, name, PROPERTY_HINT_RANGE, "0,1,0.01"), "set_module_weight", "get_module_weight", number);
    };
    module("distortion_weight", MODULE_DISTORTION);
    module("radial_blur_weight", MODULE_RADIAL_BLUR);
    module("chromatic_aberration_weight", MODULE_CHROMATIC_ABERRATION);
    module("negative_weight", MODULE_NEGATIVE);
    module("vignette_weight", MODULE_VIGNETTE);
    module("flash_weight", MODULE_FLASH);
    ADD_GROUP("", "");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "radial_blur_taps", PROPERTY_HINT_RANGE, "8,48,1"), "set_radial_blur_taps", "get_radial_blur_taps");
    ADD_PROPERTY(PropertyInfo(Variant::CALLABLE, "add_libera_passes", PROPERTY_HINT_TOOL_BUTTON, "Add LIBERA passes", PROPERTY_USAGE_EDITOR), "", "_get_add_button");
    BIND_ENUM_CONSTANT(MODULE_DISTORTION);
    BIND_ENUM_CONSTANT(MODULE_RADIAL_BLUR);
    BIND_ENUM_CONSTANT(MODULE_CHROMATIC_ABERRATION);
    BIND_ENUM_CONSTANT(MODULE_NEGATIVE);
    BIND_ENUM_CONSTANT(MODULE_VIGNETTE);
    BIND_ENUM_CONSTANT(MODULE_FLASH);
}

void LiberaPostProcessController::set_weight(double weight)
{
    weight_ = unit(weight);
}

void LiberaPostProcessController::set_module_weight(int module, double weight)
{
    if (known(module)) modules_[std::size_t(module) - 1] = unit(weight);
}

double LiberaPostProcessController::get_module_weight(int module) const
{
    return known(module) ? modules_[std::size_t(module) - 1] : 0;
}

double LiberaPostProcessController::weightOf(post_process::Module module) const
{
    return weight_ * modules_[static_cast<std::size_t>(module) - 1];
}

PackedFloat32Array LiberaPostProcessController::get_module_values(const Camera3D* camera, int module) const
{
    auto values = PackedFloat32Array{};
    auto view = screen_values::View{};
    if (!known(module) || !camera || !screen_values::find(camera->get_instance_id(), Transform3D{}, view)) return values;
    const auto* entry = view.on(static_cast<post_process::Module>(module));
    if (!entry) return values;
    auto count = std::size_t{module == MODULE_DISTORTION ? 1u : 0u};
    for (const auto& property : post_process::kLbModulePropertyTable)
        if (property.module == entry->module) count = std::max<std::size_t>(count, property.first + property.count);
    for (auto index = std::size_t{}; index < count; ++index) values.push_back(entry->values[index]);
    return values;
}

bool LiberaPostProcessController::add_passes(const Ref<Compositor>& compositor)
{
    if (compositor.is_null())
    {
        UtilityFunctions::push_error("LiberaPostProcessController.add_passes needs a Compositor.");
        return false;
    }
    return addScreenEffects(**compositor, 0);
}

Callable LiberaPostProcessController::addButton() const
{
    return callable_mp(const_cast<LiberaPostProcessController*>(this), &LiberaPostProcessController::addToScene);
}

// The Compositor that draws the scene: of the WorldEnvironment, else of a camera; made where there is none.
void LiberaPostProcessController::addToScene()
{
    if (!is_inside_tree()) return;
    auto* root = inEditor() ? get_tree()->get_edited_scene_root() : static_cast<Node*>(get_tree()->get_root());
    if (!root) return;
    auto owners = TypedArray<Node>{};
    for (const auto* type : {"WorldEnvironment", "Camera3D"})
    {
        if (root->is_class(type)) owners.append(root);
        owners.append_array(root->find_children("*", type, true, false));
    }
    if (owners.is_empty())
    {
        UtilityFunctions::push_warning("Add LIBERA passes: the scene has neither a WorldEnvironment nor a Camera3D whose Compositor could hold them.");
        return;
    }
    auto* owner = Object::cast_to<Node>(owners[0].operator Object*());
    for (auto index = int64_t{}; index < owners.size(); ++index)
    {
        auto* item = Object::cast_to<Node>(owners[index].operator Object*());
        if (Ref<Compositor>(item->get("compositor")).is_null()) continue;
        owner = item;
        break;
    }
    auto compositor = Ref<Compositor>(owner->get("compositor"));
    if (compositor.is_null())
    {
        compositor.instantiate();
        owner->set("compositor", compositor);
    }
    const auto added = add_passes(compositor);
    UtilityFunctions::print("LIBERA FX: the Compositor of '", owner->get_name(), "' ", added ? "has LIBERA's passes now. Move an entry in its list to change the order."
                                                                                           : "had every pass of LIBERA already.");
    if (added) sceneChangedInEditor();
}

PackedStringArray LiberaPostProcessController::_get_configuration_warnings() const
{
    auto warnings = PackedStringArray{};
    if (screen_values::isSecond(*this)) warnings.push_back("This world already has a LiberaPostProcessController. Only the first one that is enabled does something.");
    return warnings;
}

// The effects of the scene that is open in the editor say there whether they have a Controller.
void LiberaPostProcessController::tellEffects() const
{
    if (!inEditor() || !is_inside_tree()) return;
    auto* root = get_tree()->get_edited_scene_root();
    if (!root) return;
    auto effects = root->find_children("*", "LiberaFxEffect", true, false);
    if (root->is_class("LiberaFxEffect")) effects.append(root);
    for (auto index = std::int64_t{}; index < effects.size(); ++index)
        if (auto* effect = Object::cast_to<Node>(effects[index])) effect->update_configuration_warnings();
}

void LiberaPostProcessController::set_enabled(bool on)
{
    enabled_ = on;
    update_configuration_warnings();
    tellEffects();
}

void LiberaPostProcessController::_notification(int what)
{
    if (what == NOTIFICATION_ENTER_TREE)
    {
        screen_values::add(*this);
        tellEffects();
        if (!screen_values::isSecond(*this)) return;
        update_configuration_warnings();
        if (!inEditor())
            UtilityFunctions::push_warning("LIBERA FX: '", get_name(), "' does nothing, because the world already has a LiberaPostProcessController. Remove one of them.");
    }
    else if (what == NOTIFICATION_EXIT_TREE)
    {
        screen_values::remove(*this);
        tellEffects();
    }
}

} // namespace liberafx::godot_adapter
