#include "LiberaFxGodotScreenEffect.h"
#include "LiberaFxGodotColourTarget.h"
#include "LiberaFxGodotPostProcessController.h"
#include "LiberaFxGodotScreenDraw.h"
#include "LiberaFxGodotScreenValues.h"

#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/render_scene_buffers_rd.hpp>
#include <godot_cpp/classes/render_scene_data.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <map>

namespace liberafx::godot_adapter {
using namespace godot;

namespace {

// The buffer Distortion of each view (ObjectID of its render buffers) as of its last frame. Render thread.
auto distortions() -> std::map<std::uint64_t, RID>&
{
    static auto value = std::map<std::uint64_t, RID>{};
    return value;
}

} // namespace

void LiberaScreenEffect::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("set_module", "module"), &LiberaScreenEffect::set_module);
    ClassDB::bind_method(D_METHOD("get_module"), &LiberaScreenEffect::get_module);
    ADD_PROPERTY(PropertyInfo(Variant::INT, "module", PROPERTY_HINT_ENUM, LiberaPostProcessController::moduleHint), "set_module", "get_module");
}

LiberaScreenEffect::LiberaScreenEffect()
{
    set_effect_callback_type(EFFECT_CALLBACK_TYPE_POST_TRANSPARENT);
}

void LiberaScreenEffect::set_module(int module)
{
    if (module < 1 || module > int(post_process::kLbModules))
    {
        UtilityFunctions::push_error("LiberaScreenEffect: there is no module ", module, ". Use LiberaPostProcessController.MODULE_...");
        return;
    }
    module_ = module;
}

void LiberaScreenEffect::setDistortion(const RenderSceneBuffersRD& buffers, const RID& texture)
{
    auto& all = distortions();
    for (auto item = all.begin(); item != all.end();)
        if (ObjectDB::get_instance(ObjectID(item->first))) ++item;
        else item = all.erase(item);
    all[buffers.get_instance_id()] = texture;
}

void LiberaScreenEffect::_render_callback(int32_t, RenderData* data)
{
    auto* rd = RenderingServer::get_singleton()->get_rendering_device();
    if (!rd || !data) return;
    auto* buffers = Object::cast_to<RenderSceneBuffersRD>(data->get_render_scene_buffers().ptr());
    auto* scene = data->get_render_scene_data();
    if (!buffers || !scene) return;
    const auto module = static_cast<post_process::Module>(module_.load());
    const auto camera = camera_.load();
    auto view = screen_values::View{};
    if (!screen_values::find(camera, scene->get_cam_transform(), view)) return;
    const auto* entry = view.on(module);
    // In a Compositor that this plugin made, a LiberaScreenRect of the game takes the module over.
    if (!entry || (camera != 0 && (view.rects & (1u << (module_ - 1))) != 0)) return;
    auto buffer = RID{};
    if (module == post_process::Module::Distortion)
    {
        const auto found = distortions().find(buffers->get_instance_id());
        if (found == distortions().end() || !found->second.is_valid() || !rd->texture_is_valid(found->second)) return;
        buffer = found->second;
    }
    const auto size = buffers->get_internal_size();
    const auto colour = buffers->get_color_texture(false);
    const auto format = colour.is_valid() ? rd->texture_get_format(colour) : Ref<RDTextureFormat>{};
    if (size.x <= 0 || size.y <= 0 || format.is_null()) return;
    const auto usage = format->get_usage_bits();
    if (!usage.has_flag(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT) || !usage.has_flag(RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT))
    {
        if (!warned_) UtilityFunctions::push_warning("LiberaScreenEffect cannot draw to this scene colour; skipped. Format ", std::int64_t(format->get_format()));
        warned_ = true;
        return;
    }
    // One copy for all modules of the view, in the format of its picture.
    const auto context = StringName("LiberaFXScreen"), name = StringName("Copy");
    if (buffers->has_texture(context, name) && buffers->get_texture_format(context, name)->get_format() != format->get_format()) buffers->clear_context(context);
    const auto own = buffers->has_texture(context, name) ? buffers->get_texture(context, name)
        : buffers->create_texture(context, name, format->get_format(),
            std::uint32_t(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT),
            RenderingDevice::TEXTURE_SAMPLES_1, size, 1, 1, true, false);
    if (!own.is_valid()) return;
    const auto light = 1.0f / colourTargetLight(*rd, colour);
    for (auto eye = 0u; eye < buffers->get_view_count(); ++eye)
    {
        const auto target = buffers->get_color_layer(eye, false);
        if (target.is_valid() && screen_draw::module(*rd, *entry, target, own, buffer, light)) screen_draw::copy(*rd, own, target);
    }
}

} // namespace liberafx::godot_adapter
