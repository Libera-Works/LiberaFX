// LiberaFxViewPlace (#125): the calls of the game, the stages and which places show something. What is drawn where is in
// LiberaFxGodotViewPlaceLayout.cpp.
#include "LiberaFxGodotViewPlace.h"
#include "LiberaFxGodotViewPlaceNames.h"
#include "../Renderer/LiberaFxGodotRenderViews.h"
#include "liberafx/engine/Renderer/LbRenderViews.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/canvas_layer.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/node2d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

namespace liberafx::godot_adapter {
namespace names = view_place_names;

namespace {
using godot::String;

// The stages: spots 200 m apart along Z, in columns far from the game's own ground. A camera sees 90 m of depth on each side
// of its stage, so a stage of any width and height is alone. Every coordinate stays below 8192, where a float resolves less
// than 1 mm. A place that follows the canvas has the level around its spot, so these have a column of their own.
constexpr auto kLbSpotsInColumn = 69;
constexpr auto kLbColumns = 8;
constexpr auto kLbSpotDistance = 200.0;
constexpr auto kLbFirstZ = -6800.0;
constexpr auto kLbColumnDistance = 1500.0;

struct Manager final {
    std::vector<LiberaFxViewPlace*> places; // in a tree, ready to show something
    std::vector<bool> spots, followSpots;
    std::vector<std::uint64_t> playing; // scratch of somethingPlays
    bool connected = false;
};

auto manager() -> Manager&
{
    static auto value = Manager{};
    return value;
}

auto freeSpot(std::vector<bool>& spots) -> int
{
    const auto found = std::find(spots.begin(), spots.end(), false);
    const auto spot = static_cast<int>(found - spots.begin());
    if (found == spots.end()) spots.push_back(true);
    else *found = true;
    return spot;
}

auto valid(double value, bool zeroToo) -> bool { return std::isfinite(value) && (value > 0 || (zeroToo && value == 0)); }

void fail(const String& what)
{
    godot::UtilityFunctions::push_error("LIBERA FX LiberaFxViewPlace: ", what);
}

// Why no place can show this tag; empty when one can.
auto refusal(const String& view) -> String
{
    if (view.is_empty()) return "it needs a tag: the Render View of the effects it shows.";
    if (view == "Game") return "the tag Game is the game's own view. Give the place a tag of its own.";
    const auto utf8 = view.utf8();
    if (!liberafx::render_views::validName(std::string_view(utf8.get_data(), static_cast<std::size_t>(utf8.length()))))
        return String("the tag '") + view + "' is not a valid name.";
    if (render_views::tryLayerBit(view) == 0)
        return String("no room for the tag '") + view + "': Godot has " + String::num_int64(render_views::kLbViewLayerCount) +
            " views besides Game in one game. Use one of the tags that exist; places may share a tag.";
    return {};
}
} // namespace

LiberaFxViewPlace::LiberaFxViewPlace()
{
    set_mouse_filter(MOUSE_FILTER_IGNORE);
}

LiberaFxViewPlace::~LiberaFxViewPlace()
{
    leave();
    if (spot_ >= 0) (spotFollows_ ? manager().followSpots : manager().spots)[static_cast<std::size_t>(spot_)] = false;
}

LiberaFxViewPlace* LiberaFxViewPlace::addViewPlace(godot::Node* parent, const String& view, const godot::Vector2& position,
    const godot::Vector2& size, double pixelsPerMetre)
{
    auto why = refusal(view);
    if (!Object::cast_to<godot::Control>(parent) && !Object::cast_to<godot::CanvasLayer>(parent) && !Object::cast_to<godot::Node2D>(parent))
        why = "it needs a parent: a Control, a CanvasLayer or a Node2D.";
    else if (why.is_empty() && !valid(pixelsPerMetre, false)) why = String(names::kLbPixelsPerMetre) + " must be more than 0.";
    if (!why.is_empty()) {
        fail(String(names::kLbAddViewPlace) + ": " + why);
        return nullptr;
    }
    auto* place = memnew(LiberaFxViewPlace);
    place->view_ = view;
    place->pixelsPerMetre_ = pixelsPerMetre;
    const auto fills = size == godot::Vector2{};
    place->fillScreen_ = fills && Object::cast_to<godot::Node2D>(parent);
    if (!fills) {
        place->set_position(position);
        place->set_size(size);
    }
    else if (!place->fillScreen_) {
        place->set_anchor(godot::SIDE_RIGHT, 1);
        place->set_anchor(godot::SIDE_BOTTOM, 1);
        place->set_offset(godot::SIDE_LEFT, position.x);
        place->set_offset(godot::SIDE_TOP, position.y);
        place->set_offset(godot::SIDE_RIGHT, 0);
        place->set_offset(godot::SIDE_BOTTOM, 0);
    }
    else place->set_position(position);
    parent->add_child(place);
    return place;
}

LiberaFxEffect* LiberaFxViewPlace::addEffect(const godot::Ref<godot::Resource>& package)
{
    if (package.is_null()) {
        fail(String(names::kLbAddEffect) + ": it needs a package.");
        return nullptr;
    }
    if (!prepare()) {
        if (const auto why = refusal(view_); !why.is_empty()) fail(String(names::kLbAddEffect) + ": " + why);
        return nullptr;
    }
    if (is_inside_tree() && !fillScreen()) return nullptr;
    auto* effect = memnew(LiberaFxEffect);
    effect->set_package(package);
    auto layout = Layout{};
    if (is_inside_tree() && layOut(layout)) {
        show(layout); // the first step already sees the place's camera
        if (followCanvas_) { // the centre of the screen, in the level
            const auto centre = get_canvas_transform().affine_inverse().xform(get_viewport()->get_visible_rect().size / 2);
            effect->set_position(placeToWorld(centre) - origin_);
        }
    }
    toldSize_ = sizeInMetres();
    effect->join_place(view_, toldSize_);
    effects_.push_back(static_cast<std::uint64_t>(effect->get_instance_id()));
    stage_->add_child(effect); // in a tree it plays now (its Autoplay), else when the place enters one
    if (is_inside_tree()) update();
    return effect;
}

godot::Vector3 LiberaFxViewPlace::placeToWorld(const godot::Vector2& point)
{
    if (!prepare()) return {};
    const auto metres = (followCanvas_ ? point : point - get_size() / 2) * metresPerPixel();
    return origin_ + godot::Vector3(metres.x, -metres.y, 0);
}

double LiberaFxViewPlace::metresPerPixel() const
{
    return !followCanvas_ && heightInMetres_ > 0 && get_size().y > 0 ? heightInMetres_ / get_size().y : 1 / pixelsPerMetre_;
}

void LiberaFxViewPlace::setView(const String& view)
{
    if (picture_ && view != view_) {
        fail(String(names::kLbView) + " cannot change once effects are in the place. Make another place.");
        return;
    }
    view_ = view;
    refused_ = false;
    update_configuration_warnings();
    if (is_inside_tree()) enter();
}

void LiberaFxViewPlace::setPixelsPerMetre(double value)
{
    if (valid(value, false)) pixelsPerMetre_ = value;
    else fail(String(names::kLbPixelsPerMetre) + " must be more than 0.");
}

void LiberaFxViewPlace::setHeightInMetres(double value)
{
    if (valid(value, true)) heightInMetres_ = value;
    else fail(String(names::kLbHeightInMetres) + " must be 0 (off) or more.");
}

void LiberaFxViewPlace::setMargin(double value)
{
    if (valid(value, true)) margin_ = value;
    else fail(String(names::kLbMargin) + " must be 0 or more.");
}

void LiberaFxViewPlace::setFollowCanvas(bool on)
{
    if (on == followCanvas_) return;
    followCanvas_ = on;
    if (stage_) takeStage(); // a level needs more room than a rectangle
}

godot::PackedStringArray LiberaFxViewPlace::_get_configuration_warnings() const
{
    auto warnings = godot::PackedStringArray{};
    if (const auto why = refusal(view_); !why.is_empty()) warnings.push_back(why);
    return warnings;
}

void LiberaFxViewPlace::_notification(int what)
{
    if (what == NOTIFICATION_ENTER_TREE) enter();
    else if (what == NOTIFICATION_EXIT_TREE) leave();
}

void LiberaFxViewPlace::enter()
{
    if (godot::Engine::get_singleton()->is_editor_hint() || refused_) return;
    if (!prepare()) {
        refused_ = true; // one message
        fail(refusal(view_));
        return;
    }
    auto& all = manager();
    if (std::find(all.places.begin(), all.places.end(), this) != all.places.end()) return;
    all.places.push_back(this);
    render_views::addPlace(*picture_, view_, *camera_);
    if (auto* server = godot::RenderingServer::get_singleton(); server && !all.connected) {
        server->connect("frame_pre_draw", callable_mp_static(&LiberaFxViewPlace::updateAll));
        all.connected = true;
    }
}

void LiberaFxViewPlace::leave()
{
    auto& all = manager();
    const auto found = std::find(all.places.begin(), all.places.end(), this);
    if (found == all.places.end()) return;
    all.places.erase(found);
    render_views::removePlace(static_cast<std::uint64_t>(picture_->get_instance_id()));
    if (auto* server = godot::RenderingServer::get_singleton()) {
        if (item_.is_valid()) server->free_rid(item_);
        if (all.places.empty() && all.connected) {
            server->disconnect("frame_pre_draw", callable_mp_static(&LiberaFxViewPlace::updateAll));
            all.connected = false;
        }
    }
    item_ = godot::RID{};
    awake_ = false;
    picture_->set_update_mode(godot::SubViewport::UPDATE_DISABLED);
}

void LiberaFxViewPlace::takeStage()
{
    auto& all = manager();
    if (spot_ >= 0) (spotFollows_ ? all.followSpots : all.spots)[static_cast<std::size_t>(spot_)] = false;
    spotFollows_ = followCanvas_;
    spot_ = freeSpot(spotFollows_ ? all.followSpots : all.spots);
    const auto row = spot_ % kLbSpotsInColumn, column = spot_ / kLbSpotsInColumn % kLbColumns;
    const auto z = kLbFirstZ + kLbSpotDistance * row;
    origin_ = spotFollows_ ? godot::Vector3(0, -6000, static_cast<godot::real_t>(z))
        : godot::Vector3(static_cast<godot::real_t>(-5250 + kLbColumnDistance * column), 6000, static_cast<godot::real_t>(z));
    stage_->set_position(origin_);
}

bool LiberaFxViewPlace::holds(const godot::Vector3& position) const
{
    const auto off = position - origin_;
    const auto side = spotFollows_ ? 6000.0 : kLbColumnDistance / 2;
    return std::abs(off.x) < side && std::abs(off.y) < side && std::abs(off.z) < kLbSpotDistance / 2;
}

bool LiberaFxViewPlace::somethingPlays()
{
    auto own = false;
    effects_.erase(std::remove_if(effects_.begin(), effects_.end(), [&](std::uint64_t id) {
        const auto* effect = Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(id));
        own = own || (effect && effect->is_playing() && effect->is_visible_in_tree());
        return !effect;
    }), effects_.end());
    if (own) return true;
    auto& all = manager();
    all.playing.clear();
    render_views::playingOn(layer_, all.playing);
    for (const auto id : all.playing) {
        const auto* effect = Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(id));
        if (!effect || !effect->is_visible_in_tree() || render_views::isPlace(effect->get_viewport())) continue;
        // On another place's stage it shows there alone. Anywhere else its groups may still come here (a Camera Anchor card).
        const auto position = effect->get_global_position();
        if (holds(position) || std::none_of(all.places.begin(), all.places.end(), [&](const auto* place) { return place->holds(position); }))
            return true;
    }
    return false;
}

void LiberaFxViewPlace::tellSize()
{
    const auto size = sizeInMetres();
    if (size.is_equal_approx(toldSize_)) return;
    toldSize_ = size;
    for (const auto id : effects_)
        if (auto* effect = Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(id))) effect->set_place_size(size);
}

void LiberaFxViewPlace::updateAll()
{
    // By id: a place takes the screen's size in update, and a handler of `resized` may add, free or take away places.
    auto ids = std::vector<std::uint64_t>{};
    for (const auto* place : manager().places) ids.push_back(static_cast<std::uint64_t>(place->get_instance_id()));
    for (const auto id : ids) {
        auto* place = Object::cast_to<LiberaFxViewPlace>(godot::ObjectDB::get_instance(id));
        if (place && std::find(manager().places.begin(), manager().places.end(), place) != manager().places.end()) place->update();
    }
}

std::uint64_t LiberaFxViewPlace::cameraWith(const godot::Node3D& effect)
{
    const auto& places = manager().places;
    if (places.empty() || !effect.is_inside_tree()) return 0;
    const auto* viewport = effect.get_viewport();
    const auto inside = render_views::isPlace(viewport);
    const auto position = effect.get_global_position();
    for (const auto* place : places)
        if (inside ? place->picture_ == viewport : place->holds(position)) return place->camera_->get_instance_id();
    return 0;
}

godot::Viewport* LiberaFxViewPlace::gameViewport(godot::Viewport* viewport)
{
    while (render_views::isPlace(viewport)) {
        auto* parent = viewport->get_parent();
        viewport = parent ? parent->get_viewport() : nullptr;
    }
    return viewport;
}

godot::Camera3D* LiberaFxViewPlace::cameraOf(const String& view, const godot::Node& effect)
{
    if (auto* own = render_views::placeCamera(view, &effect)) return own;
    for (const auto* place : manager().places)
        if (place->view_ == view) return place->camera_;
    return nullptr;
}

void LiberaFxViewPlace::_bind_methods()
{
    using godot::ClassDB;
    using godot::D_METHOD;
    using godot::PropertyInfo;
    using godot::Variant;
    ClassDB::bind_static_method("LiberaFxViewPlace", D_METHOD(names::kLbAddViewPlace, "parent", names::kLbView, "position", "size",
        names::kLbPixelsPerMetre), &LiberaFxViewPlace::addViewPlace, DEFVAL(100.0));
    ClassDB::bind_method(D_METHOD(names::kLbAddEffect, "package"), &LiberaFxViewPlace::addEffect);
    ClassDB::bind_method(D_METHOD(names::kLbPlaceToWorld, "point"), &LiberaFxViewPlace::placeToWorld);
    const auto property = [](Variant::Type type, const char* name, auto set, auto get) {
        const auto setter = String("set_") + name, getter = String("get_") + name;
        ClassDB::bind_method(D_METHOD(setter, "value"), set);
        ClassDB::bind_method(D_METHOD(getter), get);
        ClassDB::add_property("LiberaFxViewPlace", PropertyInfo(type, name), setter, getter);
    };
    property(Variant::STRING, names::kLbView, &LiberaFxViewPlace::setView, &LiberaFxViewPlace::getView);
    property(Variant::FLOAT, names::kLbPixelsPerMetre, &LiberaFxViewPlace::setPixelsPerMetre, &LiberaFxViewPlace::getPixelsPerMetre);
    property(Variant::FLOAT, names::kLbHeightInMetres, &LiberaFxViewPlace::setHeightInMetres, &LiberaFxViewPlace::getHeightInMetres);
    property(Variant::FLOAT, names::kLbMargin, &LiberaFxViewPlace::setMargin, &LiberaFxViewPlace::getMargin);
    property(Variant::BOOL, names::kLbFollowCanvas, &LiberaFxViewPlace::setFollowCanvas, &LiberaFxViewPlace::getFollowCanvas);
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    ClassDB::bind_method(D_METHOD("_test_state"), &LiberaFxViewPlace::_test_state);
#endif
}

} // namespace liberafx::godot_adapter
