#pragma once

#include "liberafx/engine/Host/LbKeptLists.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Field Core (docs/design/field-core.md). A Field is spatial data with a meaning,
// value type, unit, domain, sampling and out-of-bounds policy. Positions and
// spatial values are in effect space (metres, X right, Y up, Z forward); hosts
// convert at their boundary. Storage (grid, polyline query, GPU texture) is chosen
// by the provider and never changes the meaning of a sample.
namespace liberafx::field {

enum class Semantic : std::uint32_t {
    Custom = 0, Velocity = 1, Density = 2, Temperature = 3,
    Distance = 4, Direction = 5, Tangent = 6, Influence = 7
};
enum class ValueType : std::uint32_t { Scalar = 1, Vector2 = 2, Vector3 = 3, Vector4 = 4 };
enum class Unit : std::uint32_t { None = 0, Normalized = 1, Metres = 2, MetresPerSecond = 3, Kelvin = 4 };
enum class Sampling : std::uint32_t { Linear = 0, Nearest = 1 };
enum class OutOfBounds : std::uint32_t { Clamp = 0, Zero = 1, Default = 2 };
enum class Time : std::uint32_t { CurrentFrame = 0, PreviousFrame = 1 };

struct Descriptor final {
    std::array<std::uint8_t, 16> id{};
    Semantic semantic = Semantic::Custom;
    ValueType valueType = ValueType::Scalar;
    Unit unit = Unit::None;
    Sampling sampling = Sampling::Linear;
    OutOfBounds outOfBounds = OutOfBounds::Clamp;
    std::array<double, 4> defaultValue{};
    Time time = Time::CurrentFrame;
};

// Width of a value type in components.
LIBERA_RUNTIME_CORE_API auto components(ValueType type) noexcept -> std::size_t;
// Semantic, value type and unit must agree (e.g. Velocity is a vector in m/s,
// Distance a scalar in metres, Direction/Tangent unitless 3D vectors).
LIBERA_RUNTIME_CORE_API auto validDescriptor(const Descriptor& descriptor) noexcept -> bool;

// A sampled value. Unused components are zero. Inside is false when the
// position was outside the domain; the value then follows the policy.
struct Sample final {
    std::array<double, 4> value{};
    bool inside = false;
};

// A 2D grid on a plane in effect space. Cell centres sit at (i + 0.5) / width
// along axisU from origin (likewise for V); axisU / axisV are the full extents.
// Values are row-major, row 0 at origin, `components(valueType)` per cell.
// Vector2 grid values are in-plane (U, V) components; Vector3 sampling of a
// Vector2 grid maps them onto axisU / axisV directions.
struct Grid2DView final {
    std::array<double, 3> origin{};
    std::array<double, 3> axisU{1, 0, 0};
    std::array<double, 3> axisV{0, 0, 1};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    ValueType storedType = ValueType::Scalar;
    const float* values = nullptr;
    std::size_t valueCount = 0;
};
LIBERA_RUNTIME_CORE_API auto sampleGrid2D(const Descriptor& descriptor, const Grid2DView& grid,
    const double* position, std::size_t positionWidth, Sample& out) noexcept -> Result;

// Proximity to a polyline (a Ribbon centre line) in effect space. Distance is in
// metres, Direction points from the sample towards the nearest point, Tangent
// follows the polyline, Influence = pow(saturate(1 - distance / radius), falloff).
// Positions beyond radius are outside the domain.
struct ProximitySettings final {
    double radius = 1;
    double falloff = 1;
};
struct ProximityResult final {
    double distance = 0;
    std::array<double, 3> direction{};
    std::array<double, 3> tangent{};
    double influence = 0;
    double parameter = 0; // 0..1 along the whole polyline length
    bool inside = false;
    // Where on the line: the segment (strip after strip, in point order) and 0..1 between its two points.
    std::uint32_t segment = 0;
    double segmentT = 0;
};

// Uniform-grid acceleration over polyline segments so queries never scan every
// segment. Rebuild when the polyline moves; queries are const and thread-safe.
class LIBERA_RUNTIME_CORE_API PolylineIndex final {
public:
    // Points are xyz triples; strips split the points into separate polylines
    // (each strip is a point count). Fails on non-finite input or empty strips.
    auto build(const double* points, std::size_t pointCount, const std::uint32_t* strips,
        std::size_t stripCount, double cellSize) noexcept -> Result;
    // Nearest point within settings.radius. Visits at most `segmentBudget`
    // segments; exceeding it returns Result::InstructionBudgetExceeded without a result.
    auto query(const double* position, const ProximitySettings& settings,
        std::size_t segmentBudget, ProximityResult& out) const noexcept -> Result;
    // #559: the most members that a query with the cell size as its radius meets anywhere, or 0 when that is not above the budget.
    [[nodiscard]] auto mostInReach(std::size_t segmentBudget) const noexcept -> std::size_t;
    [[nodiscard]] auto segmentCount() const noexcept -> std::size_t { return _segments.size(); }
    // The index as words at the end of `words` (for upload to the GPU, world-layers.md W6-1), in this order from the
    // given offsets on: 8 floats per segment (a.xyz, startLength, b.xyz, 0), the grid's cell ranges, its members. And
    // its minimum, cell counts, cell size and total length.
    void exportGrid(std::vector<std::uint32_t>& words, std::array<std::uint32_t, 3>& offsets, std::array<double, 3>& minimum,
        std::array<std::uint32_t, 3>& cells, double& cellSize, double& totalLength) const;
    // #388: an empty index again, which keeps its memory for the next build (KeptLists).
    void reuse() noexcept;

private:
    struct Segment final {
        std::array<double, 3> a{}, b{};
        double startLength = 0;
        // #270: midpoint and half length, a sphere holding the segment; query() skips a segment whose sphere is
        // provably farther than the current best, which never changes the result.
        std::array<double, 3> center{};
        double reach = 0;
    };
    std::vector<Segment> _segments;
    std::vector<std::uint32_t> _cellStart;
    std::vector<std::uint32_t> _cellSegments;
    // A build writes here and swaps, so one that fails leaves the index as it was.
    std::vector<Segment> _nextSegments;
    std::vector<std::uint32_t> _nextStart, _nextMembers, _fill;
    KeptLists _kept;
    std::array<double, 3> _minimum{};
    std::array<std::uint32_t, 3> _cells{};
    double _cellSize = 1;
    double _totalLength = 0;
    double _extent = 0; // #270: the largest coordinate magnitude of any segment end
};

// Samples a proximity field: picks the descriptor's semantic from the result.
LIBERA_RUNTIME_CORE_API auto sampleProximity(const Descriptor& descriptor, const PolylineIndex& index,
    const ProximitySettings& settings, std::size_t segmentBudget, const double* position,
    std::size_t positionWidth, Sample& out) noexcept -> Result;

}
