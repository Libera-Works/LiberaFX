#pragma once

// #349 the lights of the Light Renderers of one world, for what LIBERA FX lights itself: the smoke of a Fluid 3D takes the few that reach
// its box best (docs/design/fluid-3d-light.md section 9). Each LightCard puts its lights here, fake ones and engine lights alike, and only
// while something in its world reads them: without a reader a card does not even copy its list.
// A world is a number of the engine's own for what shares lights, such as a scene or a level; 0 is none.

#include "liberafx/engine/Renderer/LbBoxLights.h"
#include "liberafx/engine/Renderer/LbLights.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx::draw {

// Chooses the lights for one box. Keep it with the box: a light keeps its place until another is clearly stronger, and a change fades
// (LightSelection). Any thread, one at a time.
class LIBERA_RUNTIME_CORE_API BoxLightSelection final {
public:
    BoxLightSelection();
    ~BoxLightSelection();
    BoxLightSelection(const BoxLightSelection&) = delete;
    auto operator=(const BoxLightSelection&) -> BoxLightSelection& = delete;

    // boxToWorld: 4 x 4, row-major, column vectors, host units. size: of the box in its metres. time: seconds, as for LightSelection.
    // without: the play whose lights are left out (gpu::fluid3DLeavesOut); 0: none.
    // The first call for a world asks its cards for their lights, so they come a frame later. A flat box has no lights.
    auto update(std::uint64_t world, std::uint64_t without, const double* boxToWorld, const std::array<float, 3>& size, double time) -> const BoxLights&;
    // Reads no world any more.
    void clear() noexcept;
    auto lights() const noexcept -> const BoxLights& { return lights_; }

private:
    struct State;
    std::unique_ptr<State> state_;
    BoxLights lights_;
};

} // namespace liberafx::draw
