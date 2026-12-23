// LiberaFxViewPlace (#125): the picture. How large it is, what its camera sees, and how the canvas shows it so that light
// and smoke look as they do in the 3D scene (docs/design/ui-effects.md §5.2, §5.5).
#include "LiberaFxGodotViewPlace.h"
#include "../Fields/LiberaFxGodotFluid3DVolume.h"
#include "../Renderer/LiberaFxGodotLodViews.h"
#include "../Renderer/LiberaFxGodotRenderViews.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/camera_attributes_practical.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace liberafx::godot_adapter {

namespace {
using godot::Rect2;
using godot::Rect2i;
using godot::RenderingServer;
using godot::Transform2D;
using godot::Vector2;
using godot::Vector2i;
using godot::Vector3;

constexpr auto kLbLargestPicture = 8192;
constexpr auto kLbDepth = 90.0; // metres on each side of the stage that the camera sees

// A place looks like the same effect in the 3D scene of the renderer it runs in. The picture holds light x opacity
// (premultiplied) and opacity; additive light has no opacity.
// Where the canvas adds colours as the 3D scene does, blending is enough: with HDR 2D both add linear light, in Compatibility
// both add sRGB values. An ordinary canvas in Forward+ and Mobile adds sRGB values, and the 3D scene light: with
// LIBERA_READS_SCREEN the shader adds the light itself to what lies behind it. PICTURE: the picture's colours in linear light.
constexpr auto kLbCanvasShader = R"(
#ifdef LIBERA_READS_SCREEN
render_mode blend_disabled, unshaded;
uniform sampler2D behind : hint_screen_texture, repeat_disable, filter_nearest;
#else
render_mode blend_premul_alpha, unshaded;
#endif
varying flat vec4 tint;
vec3 to_linear(vec3 c) { return mix(pow((c + 0.055) / 1.055, vec3(2.4)), c / 12.92, lessThan(c, vec3(0.04045))); }
vec3 to_srgb(vec3 c) { return mix(1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, c * 12.92, lessThan(c, vec3(0.0031308))); }
void vertex() { tint = COLOR; }
void fragment() {
    vec4 effect = texture(TEXTURE, UV);
#ifdef LIBERA_READS_SCREEN
    if (effect == vec4(0.0) || tint.a <= 0.0) discard;
    vec3 light = PICTURE(effect.rgb) * to_linear(tint.rgb) * tint.a;
    vec3 back = to_linear(textureLod(behind, SCREEN_UV, 0.0).rgb);
    COLOR = vec4(to_srgb(clamp(light + back * (1.0 - effect.a * tint.a), 0.0, 1.0)), 1.0);
#else
    COLOR = vec4(effect.rgb * tint.rgb * tint.a, effect.a * tint.a);
#endif
}
)";

// How the picture is stored and shown. Mobile keeps 2 bits of opacity in an ordinary picture, so its picture has HDR 2D.
enum class Way { Blends, BlendsLinearPicture, ReadsScreen, ReadsScreenLinearPicture, Count };
auto readsScreen(Way way) -> bool { return way == Way::ReadsScreen || way == Way::ReadsScreenLinearPicture; }
auto linearPicture(Way way) -> bool { return way == Way::BlendsLinearPicture || way == Way::ReadsScreenLinearPicture; }
using Materials = std::array<godot::Ref<godot::ShaderMaterial>, static_cast<std::size_t>(Way::Count)>;
auto materials() -> Materials&
{
    static auto value = Materials{};
    return value;
}
auto material(Way way) -> godot::RID
{
    auto& found = materials()[static_cast<std::size_t>(way)];
    if (found.is_null()) {
        auto shader = godot::Ref<godot::Shader>{};
        shader.instantiate();
        shader->set_code(godot::String("shader_type canvas_item;\n") + (readsScreen(way) ? "#define LIBERA_READS_SCREEN\n" : "") +
            "#define PICTURE(c) " + (linearPicture(way) ? "(c)\n" : "to_linear(c)\n") + kLbCanvasShader);
        found.instantiate();
        found->set_shader(shader);
    }
    return found->get_rid();
}

// Sizes grow in steps of about an eighth, so that a window that is dragged, or a button that pops up, does not get a new
// picture every frame.
auto stepped(double texels) -> int
{
    auto step = 16;
    while (step * 16 < texels) step *= 2;
    return std::min(static_cast<int>(std::ceil(texels / step - 1e-3)) * step, kLbLargestPicture);
}

auto wayFor(const godot::Viewport& screen) -> Way
{
    const auto method = RenderingServer::get_singleton()->get_current_rendering_method();
    if (method == "gl_compatibility") return Way::Blends;
    if (screen.is_using_hdr_2d()) return Way::BlendsLinearPicture;
    return method == "mobile" ? Way::ReadsScreenLinearPicture : Way::ReadsScreen;
}
} // namespace

void LiberaFxViewPlace::shutdown()
{
    materials() = {};
}

bool LiberaFxViewPlace::prepare()
{
    if (picture_) return true;
    if (!_get_configuration_warnings().is_empty()) return false;
    layer_ = render_views::tryLayerBit(view_);

    picture_ = memnew(godot::SubViewport);
    picture_->set_size(Vector2i(2, 2));
    picture_->set_transparent_background(true);
    picture_->set_disable_input(true);
    picture_->set_positional_shadow_atlas_size(0);
    picture_->set_update_mode(godot::SubViewport::UPDATE_DISABLED);
    camera_ = memnew(godot::Camera3D);
    camera_->set_projection(godot::Camera3D::PROJECTION_ORTHOGONAL);
    camera_->set_cull_mask(layer_);
    // Its own surroundings keep the game's sky, fog, tone mapping, exposure and post processing out.
    auto environment = godot::Ref<godot::Environment>{};
    environment.instantiate();
    environment->set_background(godot::Environment::BG_COLOR);
    environment->set_bg_color(godot::Color(0, 0, 0, 0));
    environment->set_ambient_source(godot::Environment::AMBIENT_SOURCE_DISABLED);
    environment->set_reflection_source(godot::Environment::REFLECTION_SOURCE_DISABLED);
    camera_->set_environment(environment);
    auto attributes = godot::Ref<godot::CameraAttributesPractical>{};
    attributes.instantiate();
    camera_->set_attributes(attributes);
    auto compositor = godot::Ref<godot::Compositor>{};
    compositor.instantiate();
    camera_->set_compositor(compositor);
    camera_->add_to_group(render_views::groupName(view_));
    stage_ = memnew(godot::Node3D);
    picture_->add_child(camera_);
    picture_->add_child(stage_);
    takeStage();
    camera_->set_position(origin_ + Vector3(0, 0, 10));
    add_child(picture_, false, INTERNAL_MODE_BACK);
    return true;
}

Vector2 LiberaFxViewPlace::sizeInMetres() const
{
    if (!followCanvas_) return get_size() * metresPerPixel();
    if (!is_inside_tree()) return {};
    return get_viewport()->get_visible_rect().size * get_canvas_transform().affine_inverse().get_scale().abs() * metresPerPixel();
}

// A place in a Node2D has the size of the screen. The game hears `resized` at once: false when its handler freed the place.
bool LiberaFxViewPlace::fillScreen()
{
    if (!fillScreen_) return true;
    const auto visible = get_viewport()->get_visible_rect().size;
    if (get_size() == visible) return true;
    const auto self = static_cast<std::uint64_t>(get_instance_id());
    set_size(visible);
    return godot::ObjectDB::get_instance(self) != nullptr;
}

bool LiberaFxViewPlace::layOut(Layout& out)
{
    const auto* screen = get_viewport();
    const auto visible = screen->get_visible_rect().size;
    const auto canvas = get_canvas_transform();
    const auto toPixels = get_viewport_transform(); // canvas, then the viewport's own stretch
    if (canvas.determinant() == 0 || toPixels.determinant() == 0) return false;
    const auto screenToPixels = toPixels * canvas.affine_inverse();
    auto itemToPixels = screenToPixels;
    if (followCanvas_) { // the whole screen, in its own units
        const auto place = canvas * get_global_transform();
        if (place.determinant() == 0) return false;
        out.item = place.affine_inverse();
        out.area = Rect2({}, visible);
    }
    else {
        itemToPixels = toPixels * get_global_transform();
        const auto margin = Vector2(static_cast<godot::real_t>(margin_), static_cast<godot::real_t>(margin_));
        out.area = Rect2(-margin, get_size() + margin * 2);
    }
    const auto scale = itemToPixels.get_scale().abs();
    if (!(out.area.size.x > 0 && out.area.size.y > 0 && scale.x > 1e-4 && scale.y > 1e-4)) return false;

    const auto pixels = itemToPixels.xform(out.area).intersection(screenToPixels.xform(Rect2({}, visible)));
    if (!pixels.has_area()) return false;
    const auto first = pixels.position.floor(), last = (pixels.position + pixels.size).ceil();
    out.copy = Rect2i(Vector2i(first), Vector2i(last - first));

    // One texel for one pixel of the screen. The picture is a little larger than the area, and the camera sees all of it.
    out.texels = std::min<double>(std::max(scale.x, scale.y), kLbLargestPicture / std::max(out.area.size.x, out.area.size.y));
    out.picture = Vector2i(stepped(out.area.size.x * out.texels), stepped(out.area.size.y * out.texels));
    const auto centre = out.area.position + Vector2(out.picture) / static_cast<godot::real_t>(2 * out.texels);
    const auto metres = metresPerPixel();
    auto point = centre - get_size() / 2;
    out.height = out.picture.y / out.texels * metres;
    if (followCanvas_) {
        const auto toLevel = canvas.affine_inverse();
        point = toLevel.xform(centre);
        out.height *= std::abs(toLevel.get_scale().y);
        out.turn = -toLevel.get_rotation();
    }
    // As far away as a camera of the game that sees about this height, for the level of detail and the budget.
    const auto distance = std::clamp(out.height, 10.0, kLbDepth);
    out.camera = Vector3(static_cast<godot::real_t>(point.x * metres), static_cast<godot::real_t>(-point.y * metres),
        static_cast<godot::real_t>(distance));
    return true;
}

void LiberaFxViewPlace::show(const Layout& layout)
{
    auto& server = *RenderingServer::get_singleton();
    const auto way = wayFor(*get_viewport());
    const auto linear = linearPicture(way);
    if (picture_->get_size() != layout.picture) picture_->set_size(layout.picture);
    if (picture_->is_using_hdr_2d() != linear) picture_->set_use_hdr_2d(linear);
    if (camera_->get_size() != layout.height) camera_->set_size(static_cast<float>(layout.height));
    camera_->set_near(0.05f);
    camera_->set_far(static_cast<float>(layout.camera.z + kLbDepth));
    camera_->set_transform(godot::Transform3D(godot::Basis(Vector3(0, 0, 1), static_cast<godot::real_t>(layout.turn)),
        origin_ + layout.camera));
    // Between two process steps nodes tell the renderer of a move with the next one: too late for the frame that is drawn now.
    if (camera_->is_inside_tree()) camera_->force_update_transform();

    if (!item_.is_valid()) {
        item_ = server.canvas_item_create();
        server.canvas_item_set_parent(item_, get_canvas_item());
        server.canvas_item_set_draw_index(item_, -1); // below the place's own children
        server.canvas_item_set_default_texture_filter(item_, RenderingServer::CANVAS_ITEM_TEXTURE_FILTER_LINEAR);
        server.canvas_item_set_visible(item_, awake_);
        shownArea_ = {};
        shownCopy_ = {};
    }
    server.canvas_item_set_transform(item_, layout.item);
    if (shownArea_ != layout.area || shownTexels_ != layout.texels || shownWay_ != static_cast<int>(way)) {
        server.canvas_item_clear(item_);
        server.canvas_item_set_material(item_, material(way));
        server.canvas_item_add_texture_rect_region(item_, layout.area, picture_->get_texture()->get_rid(),
            Rect2({}, layout.area.size * static_cast<godot::real_t>(layout.texels)));
        shownArea_ = layout.area;
        shownTexels_ = layout.texels;
        shownWay_ = static_cast<int>(way);
    }
    // A volume draws in every camera that has its effect: also one of the game's effects that stands on this stage.
    if (fluid3d::drawsVolumes()) fluid3d::ensureVolumeDrawing(picture_);
    // Each place copies its own rectangle: Godot makes one copy by itself for all items that read the screen, at the first of
    // them, so a later place would show an old picture of what was drawn since (the button it lies on, for example).
    const auto copy = readsScreen(way) ? layout.copy : Rect2i{};
    if (shownCopy_ != copy) {
        server.canvas_item_set_copy_to_backbuffer(item_, copy.has_area(), Rect2(copy));
        shownCopy_ = copy;
    }
}

void LiberaFxViewPlace::update()
{
    auto layout = Layout{};
    const auto shows = is_visible_in_tree() && somethingPlays();
    if (shows && (!fillScreen() || !is_inside_tree())) return; // the handler freed it or took it away
    if (!shows || !layOut(layout)) {
        sleep();
        return;
    }
    show(layout);
    onScreen_ = layout.copy;
    tellSize();
    if (awake_) return;
    awake_ = true;
    picture_->set_update_mode(godot::SubViewport::UPDATE_ALWAYS);
    lod_views::camerasChanged();
    RenderingServer::get_singleton()->canvas_item_set_visible(item_, true);
}

void LiberaFxViewPlace::sleep()
{
    if (!awake_) return;
    awake_ = false;
    picture_->set_update_mode(godot::SubViewport::UPDATE_DISABLED);
    if (item_.is_valid()) RenderingServer::get_singleton()->canvas_item_set_visible(item_, false); // hidden, it copies nothing
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
godot::Dictionary LiberaFxViewPlace::_test_state() const
{
    auto state = godot::Dictionary{};
    state["awake"] = awake_;
    state["picture"] = picture_ ? picture_->get_size() : Vector2i{};
    state["copy"] = awake_ ? shownCopy_ : Rect2i{};
    state["on_screen"] = awake_ ? onScreen_ : Rect2i{};
    state["camera"] = camera_ ? camera_->get_transform() : godot::Transform3D{};
    state["camera_height"] = camera_ ? camera_->get_size() : 0.0f;
    state["stage"] = origin_;
    return state;
}
#endif

} // namespace liberafx::godot_adapter
