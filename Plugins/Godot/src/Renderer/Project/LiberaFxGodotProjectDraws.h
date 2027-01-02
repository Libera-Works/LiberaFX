// #302 one draw of a project's own renderer in one scope instance. Core fills the frame while the effects are drawn; the project's
// code is called after all of them (callWaiting), so it may stop or free any effect, also this one.
#pragma once
#include "LiberaFxGodotRenderers.h"
#include <utility>

namespace liberafx::godot_adapter::project_renderers {

class Card final : public std::enable_shared_from_this<Card> {
public:
    Card(std::shared_ptr<const draw::Draw> draw, const godot::Ref<godot::Material>& material, int globalOrder)
        : draw_(std::move(draw)), material_(material), globalOrder_(globalOrder) {}

    // Before the frame is read: the frame to fill, or null when nobody draws this card or its code is running just now.
    auto frame(Result& result) -> draw::RendererFrame*;
    // The frame is filled, or cleared: its code is called after the effects.
    void wait(const godot::Node3D& scope);
    // The instance is over. Its code hears of it before this frame of the game ends.
    void leave();
    static void callWaiting();
    static void release();

private:
    void call();
    void begin();
    void end();
    void place();

    std::shared_ptr<const draw::Draw> draw_;
    godot::Ref<godot::Material> material_;
    int globalOrder_ = 0;
    std::unique_ptr<draw::RendererFrame> frame_;
    std::shared_ptr<Entry> entry_; // whose code draws; null: nobody's
    godot::Ref<LiberaRenderer> code_;
    godot::Ref<LiberaRendererFrame> seen_;
    std::uint64_t version_ = 0, scope_ = 0, parent_ = 0; // parent_: what the code puts its nodes under
    bool queued_ = false, calling_ = false, over_ = false;
};

// Of a render instance: the draw goes with it.
struct CardOwner final {
    std::shared_ptr<Card> card;
    CardOwner() = default;
    CardOwner(CardOwner&& other) noexcept = default;
    auto operator=(CardOwner&& other) noexcept -> CardOwner&
    {
        std::swap(card, other.card);
        return *this;
    }
    ~CardOwner() { if (card) card->leave(); }
};

} // namespace liberafx::godot_adapter::project_renderers
