#include "liberafx/engine/Fields/LbField.h"
#include "../Math/LbDeterministicMath.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::field {
namespace field_detail {

using Vec3 = std::array<double, 3>;

auto finite(double value) noexcept -> bool { return std::isfinite(value); }
auto finite(const Vec3& value) noexcept -> bool { return finite(value[0]) && finite(value[1]) && finite(value[2]); }
auto sub(const Vec3& a, const Vec3& b) noexcept -> Vec3 { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
auto add(const Vec3& a, const Vec3& b) noexcept -> Vec3 { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
auto scale(const Vec3& a, double s) noexcept -> Vec3 { return {a[0] * s, a[1] * s, a[2] * s}; }
auto dot(const Vec3& a, const Vec3& b) noexcept -> double { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
auto length(const Vec3& a) noexcept -> double { return std::sqrt(dot(a, a)); }

auto position3(const double* position, std::size_t width, Vec3& out) noexcept -> bool
{
    if (!position || width < 3) return false;
    out = {position[0], position[1], position[2]};
    return finite(out);
}

// Applies the out-of-bounds policy to a value computed at the clamped position.
void outside(const Descriptor& descriptor, Sample& sample) noexcept
{
    if (descriptor.outOfBounds == OutOfBounds::Zero) sample.value = {};
    else if (descriptor.outOfBounds == OutOfBounds::Default) sample.value = descriptor.defaultValue;
    for (auto lane = components(descriptor.valueType); lane < 4; ++lane) sample.value[lane] = 0;
}

} // namespace field_detail
using namespace field_detail;

auto components(ValueType type) noexcept -> std::size_t
{
    switch (type)
    {
    case ValueType::Scalar: return 1;
    case ValueType::Vector2: return 2;
    case ValueType::Vector3: return 3;
    case ValueType::Vector4: return 4;
    }
    return 0;
}

auto validDescriptor(const Descriptor& d) noexcept -> bool
{
    if (components(d.valueType) == 0 || static_cast<std::uint32_t>(d.unit) > 4 ||
        static_cast<std::uint32_t>(d.sampling) > 1 || static_cast<std::uint32_t>(d.outOfBounds) > 2 ||
        static_cast<std::uint32_t>(d.time) > 1)
        return false;
    for (const auto value : d.defaultValue)
        if (!finite(value)) return false;
    const auto scalar = d.valueType == ValueType::Scalar;
    const auto vector = d.valueType == ValueType::Vector2 || d.valueType == ValueType::Vector3;
    switch (d.semantic)
    {
    case Semantic::Custom: return true;
    case Semantic::Velocity: return vector && d.unit == Unit::MetresPerSecond;
    case Semantic::Density: return scalar && (d.unit == Unit::Normalized || d.unit == Unit::Metres || d.unit == Unit::None);
    case Semantic::Temperature: return scalar && (d.unit == Unit::Kelvin || d.unit == Unit::Normalized);
    case Semantic::Distance: return scalar && d.unit == Unit::Metres;
    case Semantic::Direction:
    case Semantic::Tangent: return d.valueType == ValueType::Vector3 && d.unit == Unit::None;
    case Semantic::Influence: return scalar && d.unit == Unit::Normalized;
    }
    return false;
}

auto sampleGrid2D(const Descriptor& descriptor, const Grid2DView& grid, const double* position,
    std::size_t positionWidth, Sample& out) noexcept -> Result
{
    Vec3 p{};
    const auto stored = components(grid.storedType);
    const auto wanted = components(descriptor.valueType);
    if (!validDescriptor(descriptor) || !position3(position, positionWidth, p) || grid.width == 0 || grid.height == 0 ||
        !grid.values || stored == 0 || grid.valueCount != std::size_t(grid.width) * grid.height * stored ||
        !finite(grid.origin) || !finite(grid.axisU) || !finite(grid.axisV))
        return Result::InvalidArgument;
    // Vector2 storage holds in-plane components; it can be read as Vector2 or mapped to Vector3.
    const auto planeVector = grid.storedType == ValueType::Vector2 && descriptor.valueType == ValueType::Vector3;
    if (stored != wanted && !planeVector) return Result::InvalidValueType;
    const auto uu = dot(grid.axisU, grid.axisU), vv = dot(grid.axisV, grid.axisV);
    if (!(uu > 0) || !(vv > 0)) return Result::InvalidArgument;
    const auto local = sub(p, grid.origin);
    const auto u = dot(local, grid.axisU) / uu, v = dot(local, grid.axisV) / vv;
    if (!finite(u) || !finite(v)) return Result::NonFinite;
    Sample sample;
    sample.inside = u >= 0 && u <= 1 && v >= 0 && v <= 1;
    // Cell-centred coordinates, clamped to the outer cell centres.
    const auto x = std::clamp(u * grid.width - 0.5, 0.0, double(grid.width - 1));
    const auto y = std::clamp(v * grid.height - 0.5, 0.0, double(grid.height - 1));
    auto read = [&](std::uint32_t cx, std::uint32_t cy, std::size_t lane) {
        return double(grid.values[(std::size_t(cy) * grid.width + cx) * stored + lane]);
    };
    std::array<double, 4> value{};
    if (descriptor.sampling == Sampling::Nearest)
    {
        const auto cx = std::uint32_t(std::lround(x)), cy = std::uint32_t(std::lround(y));
        for (std::size_t lane = 0; lane < stored; ++lane) value[lane] = read(cx, cy, lane);
    }
    else
    {
        const auto x0 = std::uint32_t(std::floor(x)), y0 = std::uint32_t(std::floor(y));
        const auto x1 = std::min(x0 + 1, grid.width - 1), y1 = std::min(y0 + 1, grid.height - 1);
        const auto fx = x - x0, fy = y - y0;
        for (std::size_t lane = 0; lane < stored; ++lane)
        {
            const auto top = read(x0, y0, lane) * (1 - fx) + read(x1, y0, lane) * fx;
            const auto bottom = read(x0, y1, lane) * (1 - fx) + read(x1, y1, lane) * fx;
            value[lane] = top * (1 - fy) + bottom * fy;
        }
    }
    if (planeVector)
    {
        const auto mapped = add(scale(grid.axisU, value[0] / std::sqrt(uu)), scale(grid.axisV, value[1] / std::sqrt(vv)));
        value = {mapped[0], mapped[1], mapped[2], 0};
    }
    for (std::size_t lane = 0; lane < 4; ++lane)
    {
        if (!finite(value[lane])) return Result::NonFinite;
        sample.value[lane] = lane < wanted ? value[lane] : 0;
    }
    if (!sample.inside) outside(descriptor, sample);
    out = sample;
    return Result::Ok;
}

auto PolylineIndex::build(const double* points, std::size_t pointCount, const std::uint32_t* strips,
    std::size_t stripCount, double cellSize) noexcept -> Result
{
    if ((pointCount && !points) || (stripCount && !strips) || !(cellSize > 0) || !finite(cellSize))
        return Result::InvalidArgument;
    std::size_t total = 0;
    for (std::size_t strip = 0; strip < stripCount; ++strip)
    {
        if (strips[strip] == 0) return Result::InvalidArgument;
        total += strips[strip];
    }
    if (total != pointCount) return Result::InvalidArgument;
    for (std::size_t i = 0; i < pointCount * 3; ++i)
        if (!finite(points[i])) return Result::NonFinite;
    try
    {
        auto &segments = _nextSegments;
        segments.clear();
        auto lengthSoFar = 0.0;
        std::size_t first = 0;
        for (std::size_t strip = 0; strip < stripCount; ++strip)
        {
            for (std::size_t i = first; i + 1 < first + strips[strip]; ++i)
            {
                Segment segment;
                segment.a = {points[i * 3], points[i * 3 + 1], points[i * 3 + 2]};
                segment.b = {points[i * 3 + 3], points[i * 3 + 4], points[i * 3 + 5]};
                segment.startLength = lengthSoFar;
                lengthSoFar += length(sub(segment.b, segment.a));
                segment.center = scale(add(segment.a, segment.b), 0.5);
                segment.reach = 0.5 * length(sub(segment.b, segment.a));
                segments.push_back(segment);
            }
            first += strips[strip];
        }
        Vec3 minimum{0, 0, 0}, maximum{0, 0, 0};
        if (!segments.empty())
        {
            minimum = maximum = segments[0].a;
            for (const auto& s : segments)
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    minimum[axis] = std::min({minimum[axis], s.a[axis], s.b[axis]});
                    maximum[axis] = std::max({maximum[axis], s.a[axis], s.b[axis]});
                }
        }
        std::array<std::uint32_t, 3> cells{};
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            const auto extent = (maximum[axis] - minimum[axis]) / cellSize;
            if (!finite(extent) || extent > 1024) return Result::InvalidArgument; // bounded index memory
            cells[axis] = std::uint32_t(std::floor(extent)) + 1;
        }
        const auto cellCount = std::size_t(cells[0]) * cells[1] * cells[2];
        auto &counts = _nextStart;
        counts.assign(cellCount + 1, 0);
        auto range = [&](const Segment& s, std::array<std::uint32_t, 3>& lo, std::array<std::uint32_t, 3>& hi) {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                const auto a = (std::min(s.a[axis], s.b[axis]) - minimum[axis]) / cellSize;
                const auto b = (std::max(s.a[axis], s.b[axis]) - minimum[axis]) / cellSize;
                lo[axis] = std::min(std::uint32_t(std::floor(a)), cells[axis] - 1);
                hi[axis] = std::min(std::uint32_t(std::floor(b)), cells[axis] - 1);
            }
        };
        auto cellIndex = [&](std::uint32_t x, std::uint32_t y, std::uint32_t z) {
            return (std::size_t(z) * cells[1] + y) * cells[0] + x;
        };
        std::array<std::uint32_t, 3> lo{}, hi{};
        std::size_t references = 0;
        for (const auto& s : segments)
        {
            range(s, lo, hi);
            for (auto z = lo[2]; z <= hi[2]; ++z)
                for (auto y = lo[1]; y <= hi[1]; ++y)
                    for (auto x = lo[0]; x <= hi[0]; ++x) { ++counts[cellIndex(x, y, z) + 1]; ++references; }
            if (references > (std::size_t(1) << 26)) return Result::InvalidArgument;
        }
        for (std::size_t i = 1; i < counts.size(); ++i) counts[i] += counts[i - 1];
        auto &fill = _fill;
        fill = counts;
        auto &members = _nextMembers;
        members.resize(references);
        for (std::uint32_t index = 0; index < segments.size(); ++index)
        {
            range(segments[index], lo, hi);
            for (auto z = lo[2]; z <= hi[2]; ++z)
                for (auto y = lo[1]; y <= hi[1]; ++y)
                    for (auto x = lo[0]; x <= hi[0]; ++x) members[fill[cellIndex(x, y, z)]++] = index;
        }
        _segments.swap(segments);
        _cellStart.swap(counts);
        _cellSegments.swap(members);
        _minimum = minimum;
        _cells = cells;
        _cellSize = cellSize;
        _totalLength = lengthSoFar;
        _extent = 0;
        for (const auto& s : _segments)
            for (std::size_t axis = 0; axis < 3; ++axis) _extent = std::max({_extent, std::abs(s.a[axis]), std::abs(s.b[axis])});
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InvalidArgument;
    }
}

auto PolylineIndex::mostInReach(std::size_t segmentBudget) const noexcept -> std::size_t
{
    if (_cellSegments.size() <= segmentBudget) return 0;
    // Such a query meets at most three cells an axis: every place is as good as the middle one of them.
    std::size_t most = 0;
    for (auto z = 0u; z < _cells[2]; ++z)
        for (auto y = 0u; y < _cells[1]; ++y)
        {
            const auto between = [&](std::uint32_t from, std::uint32_t to) {
                std::size_t members = 0;
                for (auto k = z > 0 ? z - 1 : 0; k <= std::min(z + 1, _cells[2] - 1); ++k)
                    for (auto j = y > 0 ? y - 1 : 0; j <= std::min(y + 1, _cells[1] - 1); ++j)
                    {
                        const auto row = (std::size_t(k) * _cells[1] + j) * _cells[0];
                        members += _cellStart[row + to + 1] - _cellStart[row + from];
                    }
                return members;
            };
            if (between(0, _cells[0] - 1) <= segmentBudget) continue;
            for (auto x = 0u; x < _cells[0]; ++x) most = std::max(most, between(x > 0 ? x - 1 : 0, std::min(x + 1, _cells[0] - 1)));
        }
    return most > segmentBudget ? most : 0;
}

void PolylineIndex::reuse() noexcept
{
    if (_kept.reuse(_segments, _cellStart, _cellSegments, _fill))
    {
        _nextSegments = {};
        _nextStart = {};
        _nextMembers = {};
    }
    _minimum = {};
    _cells = {};
    _cellSize = 1;
    _totalLength = _extent = 0;
}

void PolylineIndex::exportGrid(std::vector<std::uint32_t>& words, std::array<std::uint32_t, 3>& offsets, std::array<double, 3>& minimum,
    std::array<std::uint32_t, 3>& cells, double& cellSize, double& totalLength) const
{
    const auto word = [](double value) noexcept {
        const auto narrow = static_cast<float>(value);
        auto bits = std::uint32_t{};
        std::memcpy(&bits, &narrow, sizeof(bits));
        return bits;
    };
    offsets[0] = static_cast<std::uint32_t>(words.size());
    for (const auto& s : _segments)
        words.insert(words.end(), {word(s.a[0]), word(s.a[1]), word(s.a[2]), word(s.startLength), word(s.b[0]), word(s.b[1]), word(s.b[2]), 0u});
    offsets[1] = static_cast<std::uint32_t>(words.size());
    words.insert(words.end(), _cellStart.begin(), _cellStart.end());
    offsets[2] = static_cast<std::uint32_t>(words.size());
    words.insert(words.end(), _cellSegments.begin(), _cellSegments.end());
    minimum = _minimum;
    cells = _cells;
    cellSize = _cellSize;
    totalLength = _totalLength;
}

auto PolylineIndex::query(const double* position, const ProximitySettings& settings,
    std::size_t segmentBudget, ProximityResult& out) const noexcept -> Result
{
    Vec3 p{};
    if (!position3(position, 3, p) || !(settings.radius > 0) || !finite(settings.radius) ||
        !(settings.falloff > 0) || !finite(settings.falloff))
        return Result::InvalidArgument;
    ProximityResult result;
    if (_segments.empty()) { out = result; return Result::Ok; }
    auto best = std::numeric_limits<double>::infinity();
    std::array<std::uint32_t, 3> lo{}, hi{}, home{};
    for (std::size_t axis = 0; axis < 3; ++axis)
    {
        const auto a = (p[axis] - settings.radius - _minimum[axis]) / _cellSize;
        const auto b = (p[axis] + settings.radius - _minimum[axis]) / _cellSize;
        if (b < 0 || a > double(_cells[axis])) { out = result; return Result::Ok; }
        const auto last = double(_cells[axis] - 1);
        lo[axis] = std::uint32_t(std::clamp(std::floor(a), 0.0, last));
        hi[axis] = std::uint32_t(std::clamp(std::floor(b), 0.0, last));
        home[axis] = std::uint32_t(std::clamp(std::floor((p[axis] - _minimum[axis]) / _cellSize), 0.0, last));
    }
    // The budget counts the members of every cell in reach, whether or not a bound below skips them.
    std::size_t members = 0;
    for (auto z = lo[2]; z <= hi[2]; ++z)
        for (auto y = lo[1]; y <= hi[1]; ++y)
        {
            const auto row = (std::size_t(z) * _cells[1] + y) * _cells[0];
            members += _cellStart[row + hi[0] + 1] - _cellStart[row + lo[0]];
        }
    if (members > segmentBudget) return Result::InstructionBudgetExceeded;

    // The answer is the segment with the least distance, and of several at exactly that distance (two that meet in the
    // nearest point) the first in cell order (z, y, x, then member order). Cells are searched in another order, the one
    // holding the position first, so that `best` is small early; ties are settled by `first` below.
    // #270, #292: a segment whose bounding sphere, or a cell whose box, lies farther than min(best, radius) by more
    // than `slack` is skipped. The nearest point of the winning segment lies in one of its cells, and that cell is never
    // skipped, so neither bound changes the result. `slack` (1e-9 of the coordinates' magnitude) covers every rounding
    // error of the bounds and of `distance`, which are near 1e-15 of that magnitude.
    const auto slack = 1e-9 * (std::max({std::abs(p[0]), std::abs(p[1]), std::abs(p[2])}) + _extent + settings.radius);
    std::uint32_t nearest = 0;
    double nearestT = 0;
    // The first cell in reach that holds the segment, as build() placed it.
    const auto first = [&](std::uint32_t index) {
        const auto& s = _segments[index];
        std::array<std::uint32_t, 3> cell{};
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            const auto low = (std::min(s.a[axis], s.b[axis]) - _minimum[axis]) / _cellSize;
            cell[axis] = std::max(lo[axis], std::min(std::uint32_t(std::floor(low)), _cells[axis] - 1));
        }
        return std::array<std::uint32_t, 4>{cell[2], cell[1], cell[0], index};
    };
    const auto search = [&](std::size_t cell) {
        for (auto member = _cellStart[cell]; member < _cellStart[cell + 1]; ++member)
        {
            const auto index = _cellSegments[member];
            const auto& s = _segments[index];
            const auto reach = std::min(best, settings.radius) + s.reach + slack;
            const auto toCenter = sub(p, s.center);
            if (dot(toCenter, toCenter) > reach * reach) continue;
            const auto ab = sub(s.b, s.a);
            const auto denominator = dot(ab, ab);
            const auto t = denominator > 0 ? std::clamp(dot(sub(p, s.a), ab) / denominator, 0.0, 1.0) : 0.0;
            const auto distance = length(sub(add(s.a, scale(ab, t)), p));
            if (distance < best || (distance == best && index != nearest && first(index) < first(nearest)))
            {
                best = distance;
                nearest = index;
                nearestT = t;
            }
        }
    };
    const auto homeCell = (std::size_t(home[2]) * _cells[1] + home[1]) * _cells[0] + home[0];
    search(homeCell);
    // The distance from the position to a cell's layer along one axis. The outermost layers reach outward without end.
    const auto gap = [&](std::size_t axis, std::uint32_t cell) {
        const auto low = _minimum[axis] + double(cell) * _cellSize;
        if (cell > home[axis]) return std::max(0.0, low - p[axis]);
        if (cell < home[axis]) return std::max(0.0, p[axis] - (low + _cellSize));
        return 0.0;
    };
    const auto beyond = [&](double squared) {
        const auto reach = std::min(best, settings.radius) + slack;
        return squared > reach * reach;
    };
    for (auto z = lo[2]; z <= hi[2]; ++z)
    {
        const auto gapZ = gap(2, z), squaredZ = gapZ * gapZ;
        if (beyond(squaredZ)) continue;
        for (auto y = lo[1]; y <= hi[1]; ++y)
        {
            const auto gapY = gap(1, y), squaredY = squaredZ + gapY * gapY;
            if (beyond(squaredY)) continue;
            const auto row = (std::size_t(z) * _cells[1] + y) * _cells[0];
            for (auto x = lo[0]; x <= hi[0]; ++x)
            {
                if (_cellStart[row + x] == _cellStart[row + x + 1] || row + x == homeCell) continue;
                const auto gapX = gap(0, x);
                if (!beyond(squaredY + gapX * gapX)) search(row + x);
            }
        }
    }
    if (best <= settings.radius)
    {
        const auto& s = _segments[nearest];
        const auto ab = sub(s.b, s.a);
        const auto point = add(s.a, scale(ab, nearestT));
        const auto toward = sub(point, p);
        const auto segmentLength = length(ab);
        result.distance = best;
        result.direction = best > 0 ? scale(toward, 1 / best) : Vec3{};
        result.tangent = segmentLength > 0 ? scale(ab, 1 / segmentLength) : Vec3{};
        result.influence = liberafx::math::deterministic::pow(std::clamp(1 - best / settings.radius, 0.0, 1.0), settings.falloff);
        result.parameter = _totalLength > 0 ? (s.startLength + segmentLength * nearestT) / _totalLength : 0;
        result.inside = true;
        result.segment = nearest;
        result.segmentT = nearestT;
    }
    out = result;
    return Result::Ok;
}

auto sampleProximity(const Descriptor& descriptor, const PolylineIndex& index, const ProximitySettings& settings,
    std::size_t segmentBudget, const double* position, std::size_t positionWidth, Sample& out) noexcept -> Result
{
    if (!validDescriptor(descriptor) || positionWidth < 3) return Result::InvalidArgument;
    ProximityResult proximity;
    const auto status = index.query(position, settings, segmentBudget, proximity);
    if (status != Result::Ok) return status;
    Sample sample;
    sample.inside = proximity.inside;
    switch (descriptor.semantic)
    {
    case Semantic::Distance: sample.value[0] = proximity.inside ? proximity.distance : settings.radius; break;
    case Semantic::Influence: sample.value[0] = proximity.influence; break;
    case Semantic::Direction: std::copy(proximity.direction.begin(), proximity.direction.end(), sample.value.begin()); break;
    case Semantic::Tangent: std::copy(proximity.tangent.begin(), proximity.tangent.end(), sample.value.begin()); break;
    default: return Result::InvalidValueType;
    }
    if (!sample.inside) outside(descriptor, sample);
    out = sample;
    return Result::Ok;
}

}
