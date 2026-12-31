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

// The buffers of each view (ObjectID of its render buffers) as of its last frame. Render thread.
struct Buffers final { RID distortion; radial_blur::Buffer blur; };
auto drawn() -> std::map<std::uint64_t, Buffers>&
{
    static auto value = std::map<std::uint64_t, Buffers>{};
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

void LiberaScreenEffect::setBuffers(const RenderSceneBuffersRD& buffers, const RID& distortion, const radial_blur::Buffer& blur)
{
    auto& all = drawn();
    for (auto item = all.begin(); item != all.end();)
        if (ObjectDB::get_instance(ObjectID(item->first))) ++item;
        else item = all.erase(item);
    all[buffers.get_instance_id()] = {distortion, blur};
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
    auto reads = screen_draw::Reads{};
    auto asked = *entry;
    const auto blurs = module == post_process::Module::RadialBlur;
    if (module == post_process::Module::Distortion || blurs)
    {
        const auto found = drawn().find(buffers->get_instance_id());
        if (found == drawn().end()) return;
        const auto& of = found->second;
        reads = blurs ? screen_draw::Reads{of.blur.texture, of.blur.depth, of.blur.depthRead} : screen_draw::Reads{of.distortion, {}, {}};
        if (!reads.buffer.is_valid() || !rd->texture_is_valid(reads.buffer)) return;
        if (blurs) asked.values = {view.blurOpacity, view.blurTaps};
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
        if (target.is_valid() && screen_draw::module(*rd, asked, target, own, reads, light)) screen_draw::copy(*rd, own, target);
    }
}

} // namespace liberafx::godot_adapter
