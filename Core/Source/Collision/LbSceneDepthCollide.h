#pragma once

#include <array>
#include <cstdint>
#include <vector>

// #175 CPU scene-depth collision (docs/design/collide-shapes.md): the engine hands Core a small linear view depth
// of the camera (one frame late) and CPU particles collide with it in the same steps as the GPU's Scene Depth
// (GpuParticle.lsl LiberaGpuSceneDepthHit / LiberaGpuSceneCollide).
namespace liberafx::scene_depth
{
using Matrix = std::array<double, 16>;

// One depth image in Field space (world, metres, relative to the frame's origin). viewToWorld: row-major, column
// vectors (Right, Up, Forward, Position) of the camera; worldToView its inverse. depth: width x height linear view
// depth in metres, row 0 at the top; 0 = nothing drawn there.
struct Image final
{
    Matrix viewToWorld{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    Matrix worldToView{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    // projection[0][0] and [1][1]: 1 / tan(half angle), or for a view without perspective -1 / (half its width and height). The minus is
    // the mark of such a view here, in the C ABI and in the GPU's mapping rows (#627).
    double p00 = 0;
    double p11 = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<float> depth;
    bool orthographic() const noexcept { return p00 < 0; }
    bool valid() const noexcept
    {
        return p00 * p11 > 0 && width > 0 && height > 0 && depth.size() == std::size_t{width} * height;
    }
};

struct Hit final
{
    double surface[3]{};
    double normal[3]{};
    double distance = 1e6;
    bool valid = false;
};

// The surface on the particle's view ray, in the particle's space (localToWorld maps it to the image's world).
// distance: along the view direction in that space's units, positive in front of the surface.
auto sample(const Image& image, const Matrix& localToWorld, const Matrix& worldToLocal, const double position[3]) noexcept -> Hit;

struct Response final
{
    double position[3]{};
    double velocity[3]{};
    double hit = 0;
};

// The GPU Collide response: touching when -thickness < distance < radius, or when the particle was in front of the
// surface one step (stepTime seconds) ago (#496); position on the surface pushed out by the
// radius; velocity bounced and slowed while moving into it. All in the particle's space; no image = no contact.
auto collide(const Image* image, const Matrix& localToWorld, const Matrix& worldToLocal, const double position[3],
    const double velocity[3], double radius, double bounce, double friction, double thickness, double stepTime) noexcept -> Response;
} // namespace liberafx::scene_depth
