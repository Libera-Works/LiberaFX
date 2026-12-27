#pragma once

// #574: what every engine decides and computes for the strips of a CPU ribbon (docs/design/shared-plugin-code.md): the camera in the
// ribbon's space, whether an update builds a strip, how many groups of views draw it, and its vertices with their frames. The
// engine finds its cameras, packs the vertices into its own format and draws them.

#include "liberafx/engine/Renderer/LbRibbonAdapter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace liberafx::ribbon_adapter {

// The camera that a strip is drawn for, as the engine has it.
struct HostCamera {
    bool present = false;                // false: there is no camera, the rest is not read
    double position[3]{}, forward[3]{};  // host world; the direction the camera looks along
    double projection[4]{};              // the host's (renderProjectionFromHost)
};

// Where the ribbon's space stands in the host's world: its axes with their scale, and its origin. The origin is subtracted from
// the camera's position in double, so both may be far from zero.
struct HostSpace {
    double axes[3][3]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    double origin[3]{};
};

enum class CameraError : std::uint8_t { None, Singular, NotFinite, Projection };

inline auto cameraErrorText(CameraError error) noexcept -> const char*
{
    switch (error)
    {
    case CameraError::Singular: return "Ribbon camera transform is singular.";
    case CameraError::NotFinite: return "Ribbon camera is not finite.";
    case CameraError::Projection: return "Ribbon camera projection is invalid.";
    default: return "";
    }
}

// The camera in the ribbon's space. Without a camera a ribbon has the default one (at zero, back +Z, default projection); in a
// space without volume it keeps that place and direction, and one that faces the camera is refused.
inline auto cameraFromHost(const HostCamera& host, const HostSpace& space, const CoordinateBasis& basis, bool facing, Camera& out) noexcept
    -> CameraError
{
    out = {};
    const auto& a = space.axes;
    // The rows of the inverse are the cross products of the axes, divided by the determinant.
    double inverse[3][3];
    for (auto row = 0; row < 3; ++row)
    {
        const auto *b = a[(row + 1) % 3], *c = a[(row + 2) % 3];
        inverse[row][0] = b[1] * c[2] - b[2] * c[1];
        inverse[row][1] = b[2] * c[0] - b[0] * c[2];
        inverse[row][2] = b[0] * c[1] - b[1] * c[0];
    }
    const auto determinant = a[0][0] * inverse[0][0] + a[0][1] * inverse[0][1] + a[0][2] * inverse[0][2];
    const auto invertible = std::isfinite(determinant) && std::abs(determinant) >= 1e-12;
    if (facing && !invertible) return CameraError::Singular;
    if (!host.present) return CameraError::None;
    const auto finite = [](const double (&values)[3]) { return std::all_of(values, values + 3, [](double value) { return std::isfinite(value); }); };
    if (!finite(host.position) || !finite(host.forward)) return CameraError::NotFinite;
    if (invertible)
    {
        double back[3]{};
        for (auto row = 0; row < 3; ++row)
        {
            auto place = 0.0;
            for (auto lane = 0; lane < 3; ++lane)
            {
                place += inverse[row][lane] * (host.position[lane] - space.origin[lane]);
                back[row] -= inverse[row][lane] * host.forward[lane];
            }
            place /= determinant;
            back[row] /= determinant;
            if (!finiteFloat(place)) return CameraError::NotFinite;
            out.position[row] = static_cast<float>(place);
        }
        const auto length = std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
        if (std::isfinite(length) && length > 1e-12)
            for (auto lane = 0; lane < 3; ++lane) out.back[lane] = static_cast<float>(back[lane] / length);
    }
    return renderProjectionFromHost(basis, host.projection, out.projection) == Result::Ok ? CameraError::None : CameraError::Projection;
}

// What an update does with the strip. The Trail history and the topology go on in every case.
enum class StripBuild : std::uint8_t {
    Build,    // a new strip
    KeepLast, // #487: out of view. The last strip and its box stay, so that a view can find them again
    Nothing,  // nothing is built and nothing is drawn
};

struct StripRequest {
    bool off = false;     // hidden by the budget, or no view draws it at its level (#254)
    bool camera = true;   // there is a camera
    bool unseen = false;  // no view saw the last strip (the engine's gate, LbDrawVisibility.h)
};

inline auto stripBuild(const Definition& definition, const StripRequest& request) noexcept -> StripBuild
{
    if (request.off || (definition.options.facing == 1 && !request.camera)) return StripBuild::Nothing; // #422
    return request.unseen ? StripBuild::KeepLast : StripBuild::Build;
}

// The groups of views that draw a strip, each with an instance of its own (#285, #249): one per view when the ribbon depends on
// the view and several draw it, else one per value of LOD Fade that the views see when its material reads it.
struct StripGroups {
    std::uint32_t count = 1;
    bool perView = false; // each group has a strip of its own (Geometry::buildView)
};

inline auto stripGroups(StripBuild build, std::uint32_t views, bool readsFade, std::uint32_t fadeGroups) noexcept -> StripGroups
{
    if (build != StripBuild::Build) return {};
    if (views > 1) return {views, true};
    return {readsFade ? std::max(fadeGroups, 1u) : 1u, false};
}

// A finished vertex. normal and tangent: one frame for the left and the right vertex of a place, tangent = normal x (left to
// right), both of length 1 (0, 0, 1 is the normal where the strip has none). color may be brighter than 1; clamped is not.
// segment: the row in the table of value rows and the place along the segment (#341), 0 without values.
struct StripVertex {
    float position[3], normal[3], tangent[3], uv[2], color[4], clamped[4], segment[2];
};

struct StripBox {
    float minimum[3]{}, maximum[3]{};
};

// The strip of an update, or of a further view.
struct Strip {
    const LiberaSpriteVertex* vertices = nullptr;
    const std::uint32_t* indices = nullptr;
    LiberaRibbonCounts counts{};
    const std::vector<float>* normals = nullptr; // none: the engine wants no frames, and every normal is 0, 0, 1, every tangent 1, 0, 0
    const MaterialRows* material = nullptr;
};
inline auto stripOf(const Geometry& geometry) -> Strip
{
    return {geometry.vertices().data(), geometry.indices().data(), geometry.counts(), &geometry.surfaceNormals(), &geometry.materialRows()};
}
inline auto stripOf(const Geometry::Mesh& mesh) -> Strip
{
    return {mesh.vertices.data(), mesh.indices.data(), mesh.counts, &mesh.normals, &mesh.material};
}

namespace ribbon_strip_detail {

inline void cross(const float (&a)[3], const float (&b)[3], float (&out)[3]) noexcept
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

inline auto normalize(float (&value)[3]) noexcept -> bool
{
    const auto square = value[0] * value[0] + value[1] * value[1] + value[2] * value[2];
    if (!(square > 1e-8f)) return false;
    const auto scale = 1.0f / std::sqrt(square);
    for (auto& lane : value) lane *= scale;
    return true;
}

inline void frame(const float* given, const LiberaSpriteVertex& left, const LiberaSpriteVertex& right, StripVertex& out) noexcept
{
    const auto none = std::all_of(given, given + 3, [](float lane) { return std::abs(lane) <= 1e-4f; });
    for (auto lane = 0; lane < 3; ++lane) out.normal[lane] = none ? (lane == 2 ? 1.0f : 0.0f) : given[lane];
    const float across[3] = {right.x - left.x, right.y - left.y, right.z - left.z};
    cross(out.normal, across, out.tangent);
    if (normalize(out.tangent)) return;
    // A place of no width: any direction in the surface, from the axis that is farthest from the normal's.
    const auto alongZ = std::abs(out.normal[2]) > std::abs(out.normal[0]) && std::abs(out.normal[2]) > std::abs(out.normal[1]);
    const float axis[3] = {alongZ ? 1.0f : 0.0f, 0.0f, alongZ ? 0.0f : 1.0f};
    const auto along = axis[0] * out.normal[0] + axis[1] * out.normal[1] + axis[2] * out.normal[2];
    for (auto lane = 0; lane < 3; ++lane) out.tangent[lane] = axis[lane] - out.normal[lane] * along;
    normalize(out.tangent);
}

} // namespace ribbon_strip_detail

enum class StripError : std::uint8_t { None, Normals, Colors };

inline auto stripErrorText(StripError error) noexcept -> const char*
{
    return error == StripError::Normals ? "Ribbon normals do not match the strip."
        : error == StripError::Colors ? "Ribbon vertex colors must be finite." : "";
}

// The value rows of a strip (#341) as the shaders read them: float4 texels, the LiberaParticleMaterialValues and then the further Custom
// floats, filled up with 0. The rows of all views' strips stand one after the other in one table; the stride is the same for all.
inline auto valueRowTexels(const MaterialRows& rows) noexcept -> std::uint32_t
{
    return static_cast<std::uint32_t>(sizeof(LiberaParticleMaterialValues) / (4 * sizeof(float))) + (rows.extraCount + 3) / 4;
}

// out has room for rows.values.size() * valueRowTexels(rows) texels.
inline void packValueRows(const MaterialRows& rows, float* out) noexcept
{
    constexpr auto fixedFloats = sizeof(LiberaParticleMaterialValues) / sizeof(float);
    const auto stride = std::size_t{valueRowTexels(rows)} * 4;
    for (auto row = std::size_t{}; row < rows.values.size(); ++row, out += stride)
    {
        std::memcpy(out, &rows.values[row], sizeof(LiberaParticleMaterialValues));
        std::copy_n(rows.extra.data() + row * rows.extraCount, rows.extraCount, out + fixedFloats);
        std::fill(out + fixedFloats + rows.extraCount, out + stride, 0.0f);
    }
}

// Gives write(index, StripVertex) every vertex in order, and the box of them all (zero for an empty strip). firstRow: where the
// strip's value rows start in the engine's table. For frames the geometry needs its surface normals (Geometry::setSurfaceNormals).
// Allocates nothing.
template <class Write>
auto readStrip(const Strip& strip, std::uint32_t firstRow, StripBox& box, Write&& write) -> StripError
{
    box = {};
    const auto count = strip.counts.vertices;
    if (count % 2 != 0 || (count && strip.normals && strip.normals->size() < std::size_t{count} * 3)) return StripError::Normals;
    const auto* segments = strip.material && !strip.material->rows.empty() && strip.material->rows.size() >= std::size_t{count} * 2
        ? strip.material->rows.data() : nullptr;
    auto out = StripVertex{};
    out.normal[2] = out.tangent[0] = 1;
    for (auto index = 0u; index < count; ++index)
    {
        const auto& vertex = strip.vertices[index];
        if (strip.normals && index % 2 == 0)
            ribbon_strip_detail::frame(strip.normals->data() + std::size_t{index} * 3, vertex, strip.vertices[index + 1], out);
        const float position[3] = {vertex.x, vertex.y, vertex.z}, color[4] = {vertex.r, vertex.g, vertex.b, vertex.a};
        for (auto lane = 0; lane < 3; ++lane)
        {
            out.position[lane] = position[lane];
            box.minimum[lane] = index == 0 ? position[lane] : std::min(box.minimum[lane], position[lane]);
            box.maximum[lane] = index == 0 ? position[lane] : std::max(box.maximum[lane], position[lane]);
        }
        for (auto lane = 0; lane < 4; ++lane)
        {
            if (!std::isfinite(color[lane])) return StripError::Colors;
            out.color[lane] = color[lane];
            out.clamped[lane] = std::clamp(color[lane], 0.0f, 1.0f);
        }
        out.uv[0] = vertex.u;
        out.uv[1] = vertex.v;
        out.segment[0] = segments ? segments[std::size_t{index} * 2] + static_cast<float>(firstRow) : 0.0f;
        out.segment[1] = segments ? segments[std::size_t{index} * 2 + 1] : 0.0f;
        write(index, static_cast<const StripVertex&>(out));
    }
    return StripError::None;
}

}
