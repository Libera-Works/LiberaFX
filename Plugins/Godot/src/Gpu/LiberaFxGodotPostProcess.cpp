// LiberaPostProcessEffect (#131, #526): the buffers of one camera, before the entries that read them.
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotRadialBlur.h"
#include "LiberaFxGodotRaster.h"
#include "LiberaFxGodotRenderTargetPass.h"
#include "LiberaFxGodotScreenDraw.h"
#include "LiberaFxGodotScreenEffect.h"
#include "LiberaFxGodotScreenValues.h"
#include <godot_cpp/classes/render_scene_buffers_rd.hpp>
#include <godot_cpp/classes/render_scene_data.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/core/class_db.hpp>

namespace liberafx::godot_adapter {
using namespace godot;

namespace {
using raster::device;
}

void LiberaPostProcessEffect::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("set_camera_id", "id"), &LiberaPostProcessEffect::set_camera_id);
    ClassDB::bind_method(D_METHOD("get_camera_id"), &LiberaPostProcessEffect::get_camera_id);
    ADD_PROPERTY(PropertyInfo(Variant::INT, "camera_id"), "set_camera_id", "get_camera_id");
}

LiberaPostProcessEffect::LiberaPostProcessEffect()
    : renderTargets_(std::make_unique<render_targets::RenderTargetPass>())
{
    set_effect_callback_type(EFFECT_CALLBACK_TYPE_POST_TRANSPARENT);
}

LiberaPostProcessEffect::~LiberaPostProcessEffect()
{
    renderTargets_.reset();
}

void LiberaPostProcessEffect::_render_callback(int32_t type, RenderData* data)
{
    auto* rd = device();
    if (type != EFFECT_CALLBACK_TYPE_POST_TRANSPARENT || !rd || !data) {
        return;
    }
    auto* buffers = Object::cast_to<RenderSceneBuffersRD>(data->get_render_scene_buffers().ptr());
    auto* scene = data->get_render_scene_data();
    if (!buffers || !scene) {
        return;
    }
    // Every bound slot of this view is drawn (#131); the module Distortion reads one of them.
    const auto slotDistortion = renderTargets_ ? renderTargets_->render(*rd, *buffers, *scene, scenario_.load(), static_cast<std::uint64_t>(camera_)) : RID{};
    auto view = screen_values::View{};
    if (!screen_values::find(static_cast<std::uint64_t>(camera_), scene->get_cam_transform(), view) || !view.controlled) {
        return;
    }
    const auto blur = radial_blur::draw(*rd, *buffers, *scene, view.blur);
    LiberaScreenEffect::setBuffers(*buffers, slotDistortion, blur);
    if (blur.resolves != get_access_resolved_depth()) call_deferred("set_access_resolved_depth", blur.resolves);
    for (const auto& copy : view.blurCopies) {
        if (copy.is_valid() && rd->texture_is_valid(copy)) screen_draw::gather(*rd, copy, {blur.texture, blur.depth, blur.depthRead});
    }
    for (const auto& copy : view.copies) {
        if (!copy.is_valid() || !rd->texture_is_valid(copy)) continue;
        if (slotDistortion.is_valid()) screen_draw::copy(*rd, slotDistortion, copy);
        else rd->texture_clear(copy, Color(0, 0, 0, 0), 0, 1, 0, 1);
    }
}

}
