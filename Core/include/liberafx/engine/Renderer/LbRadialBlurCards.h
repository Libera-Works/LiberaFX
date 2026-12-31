#pragma once

// #556 (docs/design/post-process.md §10.2) the Radial Blur Renderers of one scope: every living particle is a place that the radial blur
// goes out from. The host asks for each camera, so an adapter needs no code for the card.

#include "liberafx/engine/Renderer/LbRadialBlur.h"
#include "liberafx/engine/Renderer/LbRendererFrame.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx::draw {

class LIBERA_RUNTIME_CORE_API RadialBlurCards final {
public:
    RadialBlurCards() = default;
    RadialBlurCards(const RadialBlurCards&) = delete;
    auto operator=(const RadialBlurCards&) -> RadialBlurCards& = delete;

    // Null: the description has no such draw.
    static std::unique_ptr<RadialBlurCards> read(const RenderDescription& description);

    // Adds the places of one scope instance. seen: the camera in the host's axes, in metres; view: the same camera as the host gave it.
    Result add(SpawnableHost& host, const SpawnableScope& scope, const RendererFrameView& view, const post_process::RadialBlurCamera& seen,
        double weight, std::int32_t priority, post_process::Mode mode, std::vector<post_process::RadialBlurPoint>& out);

private:
    struct Card final {
        std::unique_ptr<RendererFrame> frame;
        std::array<std::ptrdiff_t, post_process::kLbPointValues> columns{}; // by PointValue; -1: the default
        std::ptrdiff_t position = -1, strength = -1;
        std::int32_t levels = levels::kLbNoLevels;
        bool depthTest = true;
    };
    std::vector<Card> cards_;
    levels::DrawLevels levels_;
};

} // namespace liberafx::draw
