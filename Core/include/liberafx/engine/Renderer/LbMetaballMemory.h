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
    /// `shapes` is as in BuildMesh. The bits are compared, so a NaN equals itself.
    auto mustBuild(const Sphere* spheres, std::size_t count, const Settings& settings, const double* place,
        std::size_t placeCount, const Shape* shapes = nullptr) -> bool
    {
        static_assert(sizeof(Sphere) == 9 * sizeof(float) && sizeof(Settings) == 3 * sizeof(float),
            "the records have no padding, so their bytes can be compared");
        const auto shapeCount = shapes ? count : 0;
        if (builtFrom(spheres, count, settings, place, placeCount, shapes, shapeCount)) return false;
        built_ = false;
        settings_ = settings;
        if (placeCount) place_.assign(place, place + placeCount);
        else place_.clear();
        if (count) spheres_.assign(spheres, spheres + count);
        else spheres_.clear();
        if (shapeCount) shapes_.assign(shapes, shapes + shapeCount);
        else shapes_.clear();
        return true;
    }

    /// The host has the surface of the last mustBuild. Without this call the next mustBuild says true.
    void built() noexcept { built_ = true; }

    /// True when the other surface has its mesh and is built from the very same: this one can be drawn with it (#499).
    auto sameAs(const SurfaceMemory& other) const -> bool
    {
        return other.builtFrom(spheres_.data(), spheres_.size(), settings_, place_.data(), place_.size(), shapes_.data(), shapes_.size());
    }

    /// What the last mustBuild was asked about.
    const std::vector<Sphere>& spheres() const noexcept { return spheres_; }
    const Shape* shapes() const noexcept { return shapes_.empty() ? nullptr : shapes_.data(); }
    const Settings& settings() const noexcept { return settings_; }

private:
    auto builtFrom(const Sphere* spheres, std::size_t count, const Settings& settings, const double* place,
        std::size_t placeCount, const Shape* shapes, std::size_t shapeCount) const -> bool
    {
        const auto same = [](const auto& kept, const auto* given, std::size_t length) {
            return kept.size() == length && (length == 0 || std::memcmp(kept.data(), given, length * sizeof(*given)) == 0);
        };
        return built_ && std::memcmp(&settings_, &settings, sizeof(Settings)) == 0 && same(place_, place, placeCount) &&
            same(spheres_, spheres, count) && same(shapes_, shapes, shapeCount);
    }

    std::vector<Sphere> spheres_;
    std::vector<Shape> shapes_;
    std::vector<double> place_;
    Settings settings_{};
    bool built_ = false;
};

} // namespace liberafx::metaball
