// LiberaFxViewPlace (#125, docs/design/ui-effects.md §2): a rectangle of the screen that shows one tag. It owns a stage (a
// spot of the game's 3D world far from the game), an orthographic camera that looks at it, a transparent picture and the
// canvas item that shows the picture. Without a playing effect it draws no picture and copies no screen.
#pragma once
#include "LiberaFxGodotPlayer.h"

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/rect2i.hpp>
#include <godot_cpp/variant/transform2d.hpp>

#include <cstdint>
#include <vector>

namespace liberafx::godot_adapter {

class LiberaFxViewPlace final : public godot::Control {
    GDCLASS(LiberaFxViewPlace, godot::Control)

public:
    LiberaFxViewPlace();
    ~LiberaFxViewPlace() override;

    static LiberaFxViewPlace* addViewPlace(godot::Node* parent, const godot::String& view, const godot::Vector2& position,
        const godot::Vector2& size, double pixelsPerMetre);
    LiberaFxEffect* addEffect(const godot::Ref<godot::Resource>& package);
    godot::Vector3 placeToWorld(const godot::Vector2& point);

    // Only while the place has no picture yet: the effects in it draw on the tag's layer.
    void setView(const godot::String& view);
    godot::String getView() const { return view_; }
    void setPixelsPerMetre(double value);
    double getPixelsPerMetre() const { return pixelsPerMetre_; }
    void setHeightInMetres(double value);
    double getHeightInMetres() const { return heightInMetres_; }
    void setMargin(double value);
    double getMargin() const { return margin_; }
    void setFollowCanvas(bool on);
    bool getFollowCanvas() const { return followCanvas_; }

    godot::PackedStringArray _get_configuration_warnings() const override;

    // Every place once a frame: before the effects are drawn (a place that wakes counts as a camera then), and again
    // right before the picture is drawn, when everything has moved (frame_pre_draw).
    static void updateAll();
    // The camera of the place that effect stands in: its own viewport's, or that of the stage a game's effect stands on. 0: none.
    static std::uint64_t cameraWith(const godot::Node3D& effect);
    // The camera of a view for an effect that maps none (set_camera_view): its own place's, else the first place's.
    static godot::Camera3D* cameraOf(const godot::String& view, const godot::Node& effect);
    // The viewport of the game around viewport: itself, or the one that shows the View Place it belongs to.
    static godot::Viewport* gameViewport(godot::Viewport* viewport);
    static void shutdown();

#ifdef LIBERAFX_GODOT_TEST_HOOKS
    // awake, picture (Vector2i), copy (Rect2i, pixels of the screen; empty: no copy), camera (its global transform),
    // camera_height (metres), stage (Vector3).
    godot::Dictionary _test_state() const;
#endif

protected:
    static void _bind_methods();
    void _notification(int what);

private:
    // What the canvas and the camera need for one frame, in the units of update().
    struct Layout final {
        godot::Transform2D item;      // of the drawing item in the place
        godot::Rect2 area;            // drawn, in the item's units
        godot::Rect2i copy;           // the pixels of the screen it covers
        double texels = 1;            // of the picture for one unit of the item
        godot::Vector2i picture;      // the picture's size
        godot::Vector3 camera;        // on the stage, metres
        double turn = 0, height = 0;  // the camera's roll, and the height it sees in metres
    };

    bool prepare();
    void takeStage();
    void update();
    void sleep();
    bool fillScreen();
    bool layOut(Layout& out);
    void show(const Layout& layout);
    bool somethingPlays();
    // An effect of the game at this position belongs to this place's stage.
    bool holds(const godot::Vector3& position) const;
    double metresPerPixel() const;
    godot::Vector2 sizeInMetres() const;
    void tellSize();
    void enter();
    void leave();

    godot::String view_;
    double pixelsPerMetre_ = 100, heightInMetres_ = 0, margin_ = 0;
    bool followCanvas_ = false;
    bool fillScreen_ = false; // size (0, 0) in a parent that has no rectangle of its own to fill
    bool refused_ = false;
    std::uint32_t layer_ = 0;
    int spot_ = -1;
    bool spotFollows_ = false;
    godot::Vector3 origin_; // the stage's position in the world

    godot::SubViewport* picture_ = nullptr; // these three are internal children, freed with the place
    godot::Camera3D* camera_ = nullptr;
    godot::Node3D* stage_ = nullptr;
    godot::RID item_;
    std::vector<std::uint64_t> effects_; // of addEffect
    godot::Vector2 toldSize_;

    bool awake_ = false;
    godot::Rect2i shownCopy_;
    godot::Rect2 shownArea_;
    double shownTexels_ = 0;
    godot::Rect2i onScreen_; // the pixels of the screen it covers
    int shownWay_ = -1; // of the layout file's Way
};

} // namespace liberafx::godot_adapter
