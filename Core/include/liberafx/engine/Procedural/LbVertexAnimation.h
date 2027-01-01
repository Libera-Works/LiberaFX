#pragma once

#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/renderer/Procedural.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

struct LiberaVertexAnimation; // liberafx/renderer/VertexAnimation.h

// A model that moves from a texture (#351, docs/design/vertex-animation.md): the mesh and its movement, in effect axes and metres.
// The file is LFBK, kind 5 (docs/design/bake.md). Core/Shared/Shaders/VertexAnimation reads the texture.
namespace liberafx::vertex_animation
{
enum class Movement : std::uint32_t
{
    Vertices = 0, // every vertex has a place and a normal in every frame
    Pieces = 1 // rigid pieces with a place, a size and a rotation
};

inline constexpr std::uint32_t kLbTextureWidth = 1024;
inline constexpr std::uint32_t kLbMaxTextureRows = 8192;
inline constexpr std::uint32_t kLbMaxVertices = 1u << 18;
inline constexpr std::uint32_t kLbMaxPieces = 1u << 16;
inline constexpr std::uint32_t kLbMaxIndices = 3u << 20;

// The resting mesh.
struct Vertex final
{
    std::array<float, 3> position{};
    std::array<float, 3> normal{0, 1, 0};
    std::array<float, 4> color{1, 1, 1, 1};
    std::array<float, 2> uv{};
};

struct Animation final
{
    Movement movement = Movement::Vertices;
    std::uint32_t frames = 0;
    float frameRate = 0;
    bool loop = false;
    // Around every vertex in every frame, the resting mesh and the pivots. The places of the texels are fractions of it.
    std::array<double, 3> boxMin{};
    std::array<double, 3> boxSize{};
    std::array<std::uint8_t, 32> sourceHash{};
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices; // three a triangle
    std::vector<std::uint32_t> pieceOf; // Pieces: the piece of each vertex
    std::vector<std::array<float, 3>> pivots; // Pieces: the resting pivot of each piece
    std::vector<std::uint16_t> texels; // frames x columns() x 4

    // The texels of one frame: one a vertex, or two a piece (place and size, rotation).
    [[nodiscard]] auto columns() const noexcept -> std::uint32_t
    {
        return static_cast<std::uint32_t>(movement == Movement::Pieces ? pivots.size() * 2 : vertices.size());
    }
};

// A piece in one frame: the place of its pivot, its size (0 to 1, 0 is gone) and its rotation (x, y, z, w).
struct Pose final
{
    std::array<float, 3> place{};
    float size = 1;
    std::array<float, 4> rotation{0, 0, 0, 1};
};

// Set the movement of an animation whose mesh, frames, rate, pieces and pivots are filled in: they work out the box and write the
// texels. positions and normals have frames x vertices x 3 numbers, poses has frames x pieces. Unchanged on an error.
LIBERA_RUNTIME_CORE_API auto setVertices(Animation& animation, const std::vector<float>& positions, const std::vector<float>& normals) -> Result;
LIBERA_RUNTIME_CORE_API auto setPieces(Animation& animation, const std::vector<Pose>& poses) -> Result;

// All of it, number for number.
LIBERA_RUNTIME_CORE_API auto same(const Animation& a, const Animation& b) noexcept -> bool;

// A damaged file, or one beyond the limits, is InvalidBinary and leaves out unchanged.
LIBERA_RUNTIME_CORE_API auto read(const std::uint8_t* bytes, std::size_t count, Animation& out) -> Result;
LIBERA_RUNTIME_CORE_API auto write(const Animation& animation, std::vector<std::uint8_t>& out) -> Result;

// What an engine makes of it: a texture of four 16 bit fractions a texel, in the engine's axes, and the box in its units. An
// engine without such textures divides by 65535 and takes floats. The rows of a frame follow one another; for Pieces the resting
// pivots are the frame after the last.
struct Texture final
{
    std::uint32_t width = 0, height = 0, rowsPerFrame = 0;
    std::array<float, 3> boxMin{}, boxSize{};
    std::vector<std::uint16_t> texels;
};
LIBERA_RUNTIME_CORE_API auto makeTexture(const Animation& animation, const CoordinateBasis& basis, Texture& out) -> Result;

// The second UV of a vertex of the mesh: its texel's column and its row inside a frame. Both are below 1,024, exact in half floats.
LIBERA_RUNTIME_CORE_API auto columnOf(const Animation& animation, std::uint32_t vertex) noexcept -> std::array<float, 2>;

// The resting mesh as an engine's procedural mesh takes it, columnOf in the second UV. The indices are the animation's.
LIBERA_RUNTIME_CORE_API auto restingMesh(const Animation& animation) -> std::vector<LiberaProceduralModelVertex>;

// An animation of a loaded package for a host without C++: libera_vertex_animation_release frees it, and the frames are shared.
LIBERA_RUNTIME_CORE_API auto handleOf(std::shared_ptr<const Animation> animation) -> LiberaVertexAnimation*;
} // namespace liberafx::vertex_animation
