#include "LbSceneDepthCollide.h"
#include <algorithm>
#include <cmath>

namespace liberafx::scene_depth
{
// The same steps, in the same order, as GpuParticle.lsl (LiberaGpuScenePoint, LiberaGpuSceneDepthHit,
// LiberaGpuSceneCollide), so CPU and GPU particles meet the scene alike.
struct SceneVector final
{
    double x = 0;
    double y = 0;
    double z = 0;
};

auto sceneSub(SceneVector a, SceneVector b) noexcept -> SceneVector { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
auto sceneDot(SceneVector a, SceneVector b) noexcept -> double { return a.x * b.x + a.y * b.y + a.z * b.z; }
auto sceneCross(SceneVector a, SceneVector b) noexcept -> SceneVector
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

auto sceneTransform(const Matrix& m, SceneVector v, bool direction) noexcept -> SceneVector
{
    const auto w = direction ? 0.0 : 1.0;
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z + m[3] * w, m[4] * v.x + m[5] * v.y + m[6] * v.z + m[7] * w,
        m[8] * v.x + m[9] * v.y + m[10] * v.z + m[11] * w};
}

// How far the view reaches to the side at this depth, for one unit of the picture: a view without perspective is as wide everywhere.
auto sceneSpread(const Image& image, double depth) noexcept -> double { return image.orthographic() ? 1.0 : depth; }

// The view-space point of the texel under uv (snapped to its centre), from the linear depth there.
auto scenePoint(const Image& image, double u, double v) noexcept -> SceneVector
{
    const auto width = static_cast<double>(image.width);
    const auto height = static_cast<double>(image.height);
    const auto column = std::min(std::floor(std::clamp(u, 0.0, 1.0) * width), width - 1.0);
    const auto row = std::min(std::floor(std::clamp(v, 0.0, 1.0) * height), height - 1.0);
    const auto depth = static_cast<double>(image.depth[static_cast<std::size_t>(row) * image.width + static_cast<std::size_t>(column)]);
    const auto su = (column + 0.5) / width;
    const auto sv = (row + 0.5) / height;
    const auto nx = su * 2.0 - 1.0;
    const auto ny = 1.0 - sv * 2.0;
    const auto spread = sceneSpread(image, depth);
    return {nx * spread / std::fabs(image.p00), ny * spread / std::fabs(image.p11), depth};
}

auto sceneMultiply(const Matrix& a, const Matrix& b) noexcept -> Matrix
{
    auto out = Matrix{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column)
            for (auto k = 0; k < 4; ++k) out[row * 4 + column] += a[row * 4 + k] * b[k * 4 + column];
    return out;
}

auto sample(const Image& image, const Matrix& localToWorld, const Matrix& worldToLocal, const double position[3]) noexcept -> Hit
{
    auto hit = Hit{};
    for (auto k = 0; k < 3; ++k) hit.surface[k] = position[k];
    if (!image.valid()) return hit;
    // The GPU's effect-to-view rows: the particle's space straight to view, and back.
    const auto toView = sceneMultiply(image.worldToView, localToWorld);
    const auto fromView = sceneMultiply(worldToLocal, image.viewToWorld);
    const auto view = sceneTransform(toView, {position[0], position[1], position[2]}, false);
    if (!(view.z > 1e-4)) return hit;
    const auto spread = sceneSpread(image, view.z);
    const auto nx = view.x * std::fabs(image.p00) / spread;
    const auto ny = view.y * std::fabs(image.p11) / spread;
    if (std::fabs(nx) > 1.0 || std::fabs(ny) > 1.0) return hit;
    const auto u = nx * 0.5 + 0.5;
    const auto v = 0.5 - ny * 0.5;
    const auto tu = 1.0 / static_cast<double>(image.width);
    const auto tv = 1.0 / static_cast<double>(image.height);
    const auto center = scenePoint(image, u, v);
    if (!(center.z > 1e-4)) return hit;
    // Normal from the neighbours on the side with the smaller depth step (keeps silhouettes sharp).
    const auto left = scenePoint(image, u - tu, v);
    const auto right = scenePoint(image, u + tu, v);
    const auto up = scenePoint(image, u, v - tv);
    const auto down = scenePoint(image, u, v + tv);
    const auto du = std::fabs(right.z - center.z) < std::fabs(center.z - left.z) ? sceneSub(right, center) : sceneSub(center, left);
    const auto dv = std::fabs(down.z - center.z) < std::fabs(center.z - up.z) ? sceneSub(down, center) : sceneSub(center, up);
    auto normal = sceneCross(du, dv);
    const auto lengthSquared = sceneDot(normal, normal);
    normal = lengthSquared > 1e-20 ? SceneVector{normal.x / std::sqrt(lengthSquared), normal.y / std::sqrt(lengthSquared),
                                         normal.z / std::sqrt(lengthSquared)}
                                   : SceneVector{0, 0, -1};
    // Toward the viewer: against the ray from the eye, or against the view where there is no perspective.
    if (sceneDot(normal, image.orthographic() ? SceneVector{0, 0, 1} : center) > 0.0) normal = {-normal.x, -normal.y, -normal.z};
    // The surface point on the particle's view ray; the distance is along the view direction.
    const auto side = sceneSpread(image, center.z) / spread;
    const auto surface = sceneTransform(fromView, {view.x * side, view.y * side, view.z * (center.z / view.z)}, false);
    auto worldNormal = sceneTransform(fromView, normal, true);
    const auto normalLength = std::sqrt(std::max(sceneDot(worldNormal, worldNormal), 1e-20));
    worldNormal = {worldNormal.x / normalLength, worldNormal.y / normalLength, worldNormal.z / normalLength};
    const auto row0 = SceneVector{toView[0], toView[1], toView[2]};
    hit.surface[0] = surface.x;
    hit.surface[1] = surface.y;
    hit.surface[2] = surface.z;
    hit.normal[0] = worldNormal.x;
    hit.normal[1] = worldNormal.y;
    hit.normal[2] = worldNormal.z;
    hit.distance = (center.z - view.z) / std::sqrt(std::max(sceneDot(row0, row0), 1e-20));
    hit.valid = true;
    return hit;
}

auto collide(const Image* image, const Matrix& localToWorld, const Matrix& worldToLocal, const double position[3],
    const double velocity[3], double radius, double bounce, double friction, double thickness, double stepTime) noexcept -> Response
{
    auto response = Response{};
    for (auto k = 0; k < 3; ++k)
    {
        response.position[k] = position[k];
        response.velocity[k] = velocity[k];
    }
    if (!image) return response;
    const auto hit = sample(*image, localToWorld, worldToLocal, position);
    const auto reach = std::max(radius, 0.0);
    if (!hit.valid) return response;
    // #175: contact and push-out along the surface normal (the plane through the surface point), so a resting
    // particle keeps its place along the surface; the view-ray point alone moved it sideways off the view axis
    // every step it touched.
    const auto height = (position[0] - hit.surface[0]) * hit.normal[0] + (position[1] - hit.surface[1]) * hit.normal[1] +
                        (position[2] - hit.surface[2]) * hit.normal[2];
    const auto normalSpeed = velocity[0] * hit.normal[0] + velocity[1] * hit.normal[1] + velocity[2] * hit.normal[2];
    // #496: a particle that was in front of the surface one step ago has hit it, however far behind it is now.
    if (!(height < reach && height > -std::max(thickness, -normalSpeed * stepTime))) return response;
    response.hit = 1;
    for (auto k = 0; k < 3; ++k) response.position[k] = position[k] + hit.normal[k] * (reach - height);
    if (normalSpeed < 0.0)
    {
        const auto keep = 1.0 - std::clamp(friction, 0.0, 1.0);
        const auto rebound = normalSpeed * std::max(bounce, 0.0);
        for (auto k = 0; k < 3; ++k)
            response.velocity[k] = (velocity[k] - hit.normal[k] * normalSpeed) * keep - hit.normal[k] * rebound;
    }
    return response;
}
} // namespace liberafx::scene_depth
