#include "../Host/LiberaFxGodotEditor.h"
#include "LiberaFxGodotRaster.h"
#include "LiberaFxGodotScreenRect.h"
#include "LiberaFxGodotPostProcessController.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <godot_cpp/variant/packed_vector4_array.hpp>

#include <algorithm>
#include <iterator>

namespace liberafx::godot_adapter {
using namespace godot;

namespace {

constexpr const char* kLbShaders[] = {"distortion", "radial_blur", "chromatic_aberration", "negative", "vignette", "flash"};
static_assert(std::size(kLbShaders) == post_process::kLbModules, "a new module needs its shader");

using raster::device;
constexpr auto kLbPlacesWithoutBuffer = std::size_t{8}; // radial_blur.gdshader

} // namespace

void LiberaScreenRect::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("set_module", "module"), &LiberaScreenRect::set_module);
    ClassDB::bind_method(D_METHOD("get_module"), &LiberaScreenRect::get_module);
    ADD_PROPERTY(PropertyInfo(Variant::INT, "module", PROPERTY_HINT_ENUM, LiberaPostProcessController::moduleHint), "set_module", "get_module");
}

LiberaScreenRect::LiberaScreenRect()
{
    set_anchors_preset(PRESET_FULL_RECT);
    set_mouse_filter(MOUSE_FILTER_IGNORE);
    for (auto index = std::size_t{}; index < names_.size(); ++index) names_[index] = screen_values::parameterName(post_process::kLbModulePropertyTable[index]);
}

LiberaScreenRect::~LiberaScreenRect()
{
    releaseCopy();
}

void LiberaScreenRect::set_module(int module)
{
    if (module < 1 || module > int(post_process::kLbModules))
    {
        UtilityFunctions::push_error("LiberaScreenRect: there is no module ", module, ". Use LiberaPostProcessController.MODULE_...");
        return;
    }
    if (module != module_ && used_.is_valid() && get_material() == used_)
    {
        set_material(Ref<Material>{}); // the shipped one of the old module
        used_.unref();
    }
    module_ = module;
}

void LiberaScreenRect::_notification(int what)
{
    if (inEditor()) return; // the 2D editor has no picture for it
    if (what == NOTIFICATION_ENTER_TREE)
    {
        screen_values::add(*this);
        RenderingServer::get_singleton()->canvas_item_set_visible(get_canvas_item(), false);
        shown_ = false;
    }
    else if (what == NOTIFICATION_EXIT_TREE)
    {
        screen_values::remove(*this);
        releaseCopy();
    }
    else if (what == NOTIFICATION_DRAW)
    {
        draw_rect(Rect2(Point2(), get_size()), Color(1, 1, 1, 1));
    }
}

void LiberaScreenRect::prepareMaterial()
{
    const auto material = get_material();
    if (used_.is_valid() && material == used_) return;
    if (auto own = Ref<ShaderMaterial>(material); own.is_valid())
    {
        used_ = own->duplicate();
    }
    else
    {
        const auto path = String("res://addons/liberafx/shaders/post_process/") + kLbShaders[module_ - 1] + ".gdshader";
        const auto shader = Ref<Shader>(ResourceLoader::get_singleton()->load(path));
        if (shader.is_null()) UtilityFunctions::push_error("LiberaScreenRect: ", path, " is not in the project.");
        used_.instantiate();
        used_->set_shader(shader);
    }
    set_material(used_);
}

void LiberaScreenRect::update(screen_values::View& view)
{
    view.rects |= 1u << (module_ - 1);
    const auto* entry = view.on(static_cast<post_process::Module>(module_));
    const auto show = entry && is_visible_in_tree();
    // Not the node's own visibility: that is the game's. Set each frame, because a change of the node's sets it too.
    if (show || shown_) RenderingServer::get_singleton()->canvas_item_set_visible(get_canvas_item(), show);
    shown_ = show;
    if (!show) return;
    prepareMaterial();
    for (auto index = std::size_t{}; index < names_.size(); ++index)
    {
        const auto& property = post_process::kLbModulePropertyTable[index];
        const auto* from = view.on(property.module);
        const auto lane = [&](std::size_t place) { return from ? from->values[property.first + place] : 0.0f; };
        if (property.count == 1) used_->set_shader_parameter(names_[index], lane(0));
        else if (property.count == 2) used_->set_shader_parameter(names_[index], Vector2(lane(0), lane(1)));
        else used_->set_shader_parameter(names_[index], Vector3(lane(0), lane(1), lane(2)));
    }
    const auto* distortion = view.on(post_process::Module::Distortion);
    used_->set_shader_parameter("libera_distortion_strength", distortion ? distortion->values[0] : 0.0f);
    const auto blurs = module_ == int(post_process::Module::RadialBlur);
    if (blurs) giveBlur(view);
    if (blurs ? !device() : !distortion) return;
    const auto* viewport = get_viewport();
    const auto picture = viewport ? viewport->get_texture() : Ref<ViewportTexture>{};
    const auto copy = picture.is_valid() ? copyFor(Vector2i(picture->get_size())) : RID{};
    if (!copy.is_valid()) return;
    used_->set_shader_parameter(blurs ? "libera_radial_blur" : "libera_distortion", texture_);
    (blurs ? view.blurCopies : view.copies).push_back(copy);
}

// #556. The Compatibility renderer has no buffer that a compositor draws: there the material adds up the strongest places itself, without
// the scene's depth.
void LiberaScreenRect::giveBlur(const screen_values::View& view)
{
    used_->set_shader_parameter("libera_radial_blur_opacity", view.blurOpacity);
    used_->set_shader_parameter("libera_radial_blur_taps", view.blurTaps);
    if (device()) return;
    auto places = view.blur;
    std::stable_sort(places.begin(), places.end(), [](const auto& a, const auto& b) { return a.strength > b.strength; });
    if (places.size() > kLbPlacesWithoutBuffer) places.resize(kLbPlacesWithoutBuffer);
    auto rows = PackedVector4Array{};
    for (const auto& place : places)
    {
        const auto row = post_process::radialBlurRow(place);
        rows.push_back(Vector4(row[0], row[1], row[2], row[3]));
        rows.push_back(Vector4(row[4], row[5], row[6], row[7]));
        rows.push_back(Vector4(0, row[9], row[10], 0));
    }
    rows.resize(kLbPlacesWithoutBuffer * 3);
    used_->set_shader_parameter("libera_radial_blur_places", rows);
    used_->set_shader_parameter("libera_radial_blur_count", int(places.size()));
}

// The view's own buffer is freed when its size changes (that of the radial blur also when nothing blurs), and a material that still held it would draw nothing: the rect reads a copy.
auto LiberaScreenRect::copyFor(const Vector2i& size) -> RID
{
    if (copy_.is_valid() && copySize_ == size) return copy_;
    auto* rd = device();
    if (!rd || size.x <= 0 || size.y <= 0) return {};
    releaseCopy();
    copy_ = raster::texture(*rd, RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT, RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT |
        RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT, {size.x, size.y});
    if (!copy_.is_valid()) return {};
    rd->texture_clear(copy_, Color(0, 0, 0, 0), 0, 1, 0, 1);
    copySize_ = size;
    if (texture_.is_null()) texture_.instantiate();
    texture_->set_texture_rd_rid(copy_);
    return copy_;
}

void LiberaScreenRect::releaseCopy()
{
    if (texture_.is_valid()) texture_->set_texture_rd_rid(RID{});
    if (auto* rd = device(); rd && copy_.is_valid()) rd->free_rid(copy_);
    copy_ = RID{};
}

} // namespace liberafx::godot_adapter
