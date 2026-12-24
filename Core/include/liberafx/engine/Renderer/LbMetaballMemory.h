#pragma once
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

#include <cstddef>
#include <cstring>
#include <vector>

namespace liberafx::metaball {

/// What a surface was last built from (#492). A host asks before BuildMesh: balls at rest keep the mesh they have.
/// One for each surface, so also one for each camera a surface is built for: what the camera changes is in the balls.
class SurfaceMemory {
public:
    /// True when the surface must be built: something is not as it was, or the last one was not finished (`built`).
    /// `place` is what else the host works into the vertices, such as its basis; it may be empty.
    /// The bits are compared, so a NaN equals itself.
    auto mustBuild(const Sphere* spheres, std::size_t count, const Settings& settings, const double* place,
        std::size_t placeCount) -> bool
    {
        static_assert(sizeof(Sphere) == 9 * sizeof(float) && sizeof(Settings) == 3 * sizeof(float),
            "the records have no padding, so their bytes can be compared");
        const auto same = [](const auto& kept, const auto* given, std::size_t length) {
            return kept.size() == length && (length == 0 || std::memcmp(kept.data(), given, length * sizeof(*given)) == 0);
        };
        if (built_ && std::memcmp(&settings_, &settings, sizeof(Settings)) == 0 && same(place_, place, placeCount) &&
            same(spheres_, spheres, count))
            return false;
        built_ = false;
        settings_ = settings;
        if (placeCount) place_.assign(place, place + placeCount);
        else place_.clear();
        if (count) spheres_.assign(spheres, spheres + count);
        else spheres_.clear();
        return true;
    }

    /// The host has the surface of the last mustBuild. Without this call the next mustBuild says true.
    void built() noexcept { built_ = true; }

private:
    std::vector<Sphere> spheres_;
    std::vector<double> place_;
    Settings settings_{};
    bool built_ = false;
};

} // namespace liberafx::metaball
