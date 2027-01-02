// #651 Fill: the lines of one or more curve sets as the flat mesh of a PointSet step. The triangles come from SurfaceFill.
#include "GeometryPlanInternal.h"
#include "SurfaceFill.h"
#include <mutex>
#include <new>

namespace liberafx::geometry_plan {

using point_set::Domain;
using point_set::PointSet;

struct Spot {
    double x = 0, y = 0, z = 0;
};

static auto operator+(const Spot& a, const Spot& b) -> Spot { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static auto operator-(const Spot& a, const Spot& b) -> Spot { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static auto operator*(const Spot& a, double b) -> Spot { return {a.x * b, a.y * b, a.z * b}; }
static auto dot(const Spot& a, const Spot& b) -> double { return a.x * b.x + a.y * b.y + a.z * b.z; }
static auto cross(const Spot& a, const Spot& b) -> Spot
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
static auto length(const Spot& a) -> double { return std::sqrt(dot(a, a)); }
static auto finite(const Spot& a) -> bool { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

// The lines as points: line i has points[first[i]] to points[first[i + 1]], and its last one joins its first one.
struct Lines {
    std::vector<Spot> points;
    std::vector<std::uint32_t> first{0};
    Spot normals; // the sum of the Normals at the knots
    // What is filled by itself: the lines from `line` to that of the next part. set null: lines that belong to no part.
    struct Part {
        std::uint32_t line = 0;
        const PointSet* set = nullptr;
        std::uint32_t number = 0;
    };
    std::vector<Part> parts;
};

struct Plane {
    Spot origin, right, up, front;
};

struct Filled {
    std::vector<PointSet> lines; // also keep the address of their geometry from being used again
    MeshRule rule;
    PointSet mesh;
    FillNotes notes;
};

static auto addStraight(const Spot& from, const Spot& to, double distance, std::vector<Spot>& out) -> bool
{
    const auto parts = distance > 0 ? std::ceil(length(to - from) / distance) : 1.0;
    if (!(parts <= surface_fill::kLbMaxPoints))
    {
        return false;
    }
    for (auto i = 1.0; i < parts; i += 1)
    {
        out.push_back(from + (to - from) * (i / parts));
    }
    return true;
}

static auto besideSegment(const Spot& point, const Spot& from, const Spot& to) -> double
{
    const auto along = to - from;
    const auto size = dot(along, along);
    const auto t = size > 0 ? std::min(1.0, std::max(0.0, dot(point - from, along) / size)) : 0.0;
    return length(point - (from + along * t));
}

// The points of one cubic part without its last one. It stays between its four controls, so it is a straight edge when both
// inner ones lie on that edge, also where knots have no handles. Else, cut into n parts, it lies within 6/8 of its largest
// second difference / n^2 of them.
static auto addCubic(const double (&controls)[12], const MeshRule& rule, std::vector<Spot>& out) -> bool
{
    Spot c[4];
    for (auto i = 0; i < 4; ++i)
    {
        c[i] = {controls[i * 3], controls[i * 3 + 1], controls[i * 3 + 2]};
    }
    const auto bend = std::max(length(c[0] - c[1] * 2 + c[2]), length(c[1] - c[2] * 2 + c[3]));
    if (std::max(besideSegment(c[1], c[0], c[3]), besideSegment(c[2], c[0], c[3])) <= double{rule.precision})
    {
        out.push_back(c[0]);
        return addStraight(c[0], c[3], rule.distance, out);
    }
    auto parts = std::ceil(std::sqrt(.75 * bend / double{rule.precision}));
    if (rule.distance > 0)
    {
        // The longest of the three sides times 3 is the highest speed, so no part is longer than the distance.
        const auto speed = 3 * std::max(length(c[1] - c[0]), std::max(length(c[2] - c[1]), length(c[3] - c[2])));
        parts = std::max(parts, std::ceil(speed / double{rule.distance}));
    }
    if (!(parts <= surface_fill::kLbMaxPoints))
    {
        return false;
    }
    out.push_back(c[0]);
    for (auto i = 1.0; i < parts; i += 1)
    {
        const auto t = i / parts, s = 1 - t;
        out.push_back(c[0] * (s * s * s) + c[1] * (3 * s * s * t) + c[2] * (3 * s * t * t) + c[3] * (t * t * t));
    }
    return true;
}

static auto normalAt(const PointSet& set, std::uint32_t knot) -> Spot
{
    auto location = point_set::Location{};
    location.index = knot;
    auto frame = point_set::CurveFrame{};
    set.curveFrame(location, frame);
    return {frame.normal[0], frame.normal[1], frame.normal[2]};
}

static auto readLines(const PointSet& set, const MeshRule& rule, Lines& lines, FillNotes& notes) -> FillProblem
{
    const auto* parts = set.curveParts();
    auto knot = 0u, part = 0u;
    for (auto strip = 0u; strip < set.stripCount(); ++strip)
    {
        if (parts != nullptr && strip == parts->first[part])
        {
            lines.parts.push_back({static_cast<std::uint32_t>(lines.first.size()) - 1, &set, part++});
        }
        const auto knots = set.curveKnots(strip);
        for (auto i = 0u; i < knots; ++i)
        {
            lines.normals = lines.normals + normalAt(set, knot++);
        }
        double controls[12];
        for (auto segment = 0u; set.curveControls(strip, segment, controls); ++segment)
        {
            if (!std::all_of(std::begin(controls), std::end(controls), [](double value) { return std::isfinite(value); }))
            {
                return FillProblem::NotFinite;
            }
            if (!addCubic(controls, rule, lines.points) || lines.points.size() > surface_fill::kLbMaxPoints)
            {
                return FillProblem::TooMany;
            }
        }
        const auto first = lines.first.back();
        if (lines.points.size() == first)
        {
            continue;
        }
        if (!set.curveClosed(strip))
        {
            const auto end = Spot{controls[9], controls[10], controls[11]};
            const auto start = lines.points[first];
            if (length(end - start) > double{rule.precision})
            {
                ++notes.openLines;
            }
            lines.points.push_back(end);
            if (!addStraight(end, start, rule.distance, lines.points))
            {
                return FillProblem::TooMany;
            }
        }
        lines.first.push_back(static_cast<std::uint32_t>(lines.points.size()));
    }
    return lines.points.size() > surface_fill::kLbMaxPoints ? FillProblem::TooMany : FillProblem::None;
}

// At right angles to the plane that the lines lie in; 0 when they all lie on one line. The side is not chosen yet.
static auto acrossOf(const Lines& lines) -> Spot
{
    const auto farthest = [&](auto measure)
    {
        auto best = Spot{};
        auto most = 0.0;
        for (const auto& point : lines.points)
        {
            const auto value = measure(point);
            if (value > most)
            {
                most = value;
                best = point;
            }
        }
        return std::pair{best, most};
    };
    const auto& start = lines.points.front();
    const auto [end, far] = farthest([&](const Spot& point) { return length(point - start); });
    const auto along = end - start;
    const auto [side, area] = farthest([&, axis = along](const Spot& point) { return length(cross(axis, point - start)); });
    if (!(area > 1.e-9 * far * far))
    {
        return {};
    }
    const auto rough = cross(along, side - start) * (1 / area);
    // The areas of all lines make it even: one point beside the plane then hardly turns it.
    auto sum = Spot{};
    for (auto line = std::size_t{1}; line < lines.first.size(); ++line)
    {
        auto own = Spot{};
        for (auto i = lines.first[line - 1]; i < lines.first[line]; ++i)
        {
            const auto next = i + 1 < lines.first[line] ? i + 1 : lines.first[line - 1];
            own = own + cross(lines.points[i] - start, lines.points[next] - start);
        }
        sum = sum + own * (dot(own, rough) < 0 ? -1.0 : 1.0);
    }
    const auto size = length(sum);
    return size > 1.e-6 * far * far ? sum * (1 / size) : rough;
}

// Where the front points: with the Normals of the lines; when those lie in the plane, up, and -Z for an upright surface.
static auto frontOf(const Spot& across, const Lines& lines, bool flip) -> Spot
{
    constexpr auto kLbSteep = .70710678118654752;
    const auto along = dot(across, lines.normals);
    const auto clear = std::abs(along) > .1 * length(lines.normals) && std::abs(along) > 1.e-3;
    const auto toward = clear ? along : std::abs(across.y) >= kLbSteep ? across.y : across.z != 0 ? -across.z : -across.x;
    return across * ((toward < 0) != flip ? -1.0 : 1.0);
}

// Seen from the front with Y up, or Z up for a surface that lies flat.
static auto planeOf(const Spot& front, const Spot& origin) -> Plane
{
    const auto flat = std::abs(front.y) > .999;
    const auto lead = flat ? Spot{0, 0, 1} : Spot{0, 1, 0};
    const auto up = lead - front * dot(front, lead);
    auto out = Plane{};
    out.origin = origin;
    out.front = front;
    out.up = up * (1 / length(up));
    out.right = cross(front, out.up); // X for a front of -Z with Y up, as the whole library sees its world
    return out;
}

struct Box {
    surface_fill::Point low, high;
    void add(const surface_fill::Point& place)
    {
        low = {std::min(low.x, place.x), std::min(low.y, place.y)};
        high = {std::max(high.x, place.x), std::max(high.y, place.y)};
    }
    auto uv(const surface_fill::Point& place) const -> surface_fill::Point
    {
        const auto wide = high.x - low.x, tall = high.y - low.y;
        return {wide > 0 ? (place.x - low.x) / wide : 0, tall > 0 ? (high.y - place.y) / tall : 0};
    }
};

// uv in the box round everything, own in the box of its part.
static auto vertexOf(const Spot& place, const Spot& front, const surface_fill::Point& uv, const surface_fill::Point& own) -> LiberaProceduralModelVertex
{
    auto out = LiberaProceduralModelVertex{};
    const double position[]{place.x, place.y, place.z}, normal[]{front.x, front.y, front.z};
    for (auto lane = 0; lane < 3; ++lane)
    {
        out.position[lane] = static_cast<float>(position[lane]);
        out.normal[lane] = static_cast<float>(normal[lane]);
    }
    out.uv[0] = static_cast<float>(uv.x);
    out.uv[1] = static_cast<float>(uv.y);
    out.uv2[0] = static_cast<float>(own.x);
    out.uv2[1] = static_cast<float>(own.y);
    std::fill_n(out.color, 4, 1.0f);
    return out;
}

// The named columns of the parts, for the vertices of each: last[i] is the vertex after those of part i. Others read 0.
static auto columnsOf(const Lines& lines, const std::vector<LiberaProceduralModelVertex>& vertices, const std::vector<std::uint32_t>& last)
    -> std::vector<std::vector<float>>
{
    auto out = std::vector<std::vector<float>>{};
    auto vertex = 0u;
    for (auto i = std::size_t{}; i < lines.parts.size(); ++i)
    {
        const auto& part = lines.parts[i];
        if (part.set != nullptr)
        {
            for (const auto& column : part.set->curveParts()->columns)
            {
                out.resize(std::max<std::size_t>(out.size(), column.column + 1));
                auto& values = out[column.column];
                values.resize(vertices.size() * 4);
                for (auto v = vertex; v < last[i]; ++v)
                {
                    const auto value = column.at(part.number, vertices[v].position[0], vertices[v].position[1]);
                    std::copy(value.begin(), value.end(), values.begin() + std::size_t{v} * 4);
                }
            }
        }
        vertex = last[i];
    }
    return out;
}

static auto makeMesh(const Lines& lines, const MeshRule& rule, PointSet& mesh, FillNotes& notes) -> FillProblem
{
    const auto across = lines.points.empty() ? Spot{} : acrossOf(lines);
    if (!(length(across) > 0) || !finite(across))
    {
        return length(across) == 0 ? FillProblem::NoSurface : FillProblem::NotFinite;
    }
    const auto plane = planeOf(frontOf(across, lines, rule.flip != 0), lines.points.front());
    auto places = std::vector<surface_fill::Point>{};
    places.reserve(lines.points.size());
    auto whole = Box{};
    auto below = 0.0, above = 0.0;
    for (const auto& point : lines.points)
    {
        const auto from = point - plane.origin;
        const auto place = surface_fill::Point{dot(from, plane.right), dot(from, plane.up)};
        places.push_back(place);
        whole.add(place);
        below = std::min(below, dot(from, plane.front));
        above = std::max(above, dot(from, plane.front));
    }
    const auto size = std::max(whole.high.x - whole.low.x, whole.high.y - whole.low.y);
    const auto flat = above - below <= 1.e-6 * size; // then the points stay exactly where they are
    const auto depth = flat ? 0.0 : (below + above) / 2;

    auto filler = surface_fill::Filler{};
    auto vertices = std::vector<LiberaProceduralModelVertex>{};
    auto indices = std::vector<std::uint32_t>{};
    auto last = std::vector<std::uint32_t>{};
    vertices.reserve(lines.points.size());
    for (auto i = std::size_t{}; i < lines.parts.size(); ++i)
    {
        const auto line = lines.parts[i].line;
        const auto end = i + 1 < lines.parts.size() ? lines.parts[i + 1].line : static_cast<std::uint32_t>(lines.first.size()) - 1;
        const auto start = lines.first[line];
        auto first = std::vector<std::uint32_t>(lines.first.begin() + line, lines.first.begin() + end + 1);
        for (auto& point : first)
        {
            point -= start;
        }
        const auto outcome = filler.fill(places.data() + start, first.data(), end - line, rule.distance,
            rule.everyInnerLine != 0 ? surface_fill::Holes::EveryInnerLine : surface_fill::Holes::ByDirection);
        if (outcome != surface_fill::Outcome::Ok)
        {
            return outcome == surface_fill::Outcome::NotFinite ? FillProblem::NotFinite : FillProblem::TooMany;
        }
        notes.hiddenLines += filler.hiddenLines();
        if (vertices.size() + filler.vertices().size() > surface_fill::kLbMaxPoints)
        {
            return FillProblem::TooMany;
        }
        auto own = Box{};
        if (first.back() > 0)
        {
            own = {places[start], places[start]};
        }
        for (auto point = start; point < lines.first[end]; ++point)
        {
            own.add(places[point]);
        }
        const auto before = static_cast<std::uint32_t>(vertices.size());
        for (const auto& vertex : filler.vertices())
        {
            const auto exact = flat && vertex.source != surface_fill::kLbNoSource;
            const auto place = exact ? lines.points[start + vertex.source] :
                plane.origin + plane.right * vertex.place.x + plane.up * vertex.place.y + plane.front * depth;
            vertices.push_back(vertexOf(place, plane.front, whole.uv(vertex.place), own.uv(vertex.place)));
        }
        for (const auto& triangle : filler.triangles())
        {
            // right x up points away from the front, so the corners go the other way round.
            indices.insert(indices.end(), {before + triangle.corners[0], before + triangle.corners[2], before + triangle.corners[1]});
        }
        last.push_back(static_cast<std::uint32_t>(vertices.size()));
    }
    if (indices.empty())
    {
        return FillProblem::NoSurface;
    }
    auto view = LiberaProceduralModelView{};
    view.vertices = vertices.data();
    view.vertexCount = static_cast<std::uint32_t>(vertices.size());
    view.indices = indices.data();
    view.indexCount = static_cast<std::uint32_t>(indices.size());
    auto made = mesh.configure(view);
    if (auto columns = columnsOf(lines, vertices, last); made == Result::Ok && !columns.empty())
    {
        made = mesh.setUserColumns(std::move(columns));
    }
    return made == Result::Ok ? FillProblem::None : made == Result::NonFinite ? FillProblem::NotFinite : FillProblem::TooMany;
}

auto fillBytes(const MeshRule& rule) -> std::uint64_t
{
    // A point has 18 floats; a triangle its corners and its area.
    // Its sets are held here and by the plan.
    return rule.fill == 0 ? 0 : sizeof(Filled) + 1024 + 2 * kLbMaxGeometryPointSets * sizeof(PointSet) + std::uint64_t{rule.points} * 18 * sizeof(float) +
        std::uint64_t{rule.triangles} * (3 * sizeof(std::uint32_t) + sizeof(double)) +
        std::uint64_t{rule.columns} * (sizeof(std::vector<float>) + 4 * sizeof(float) * rule.points);
}

static auto sameSettings(const MeshRule& a, const MeshRule& b) -> bool
{
    return a.everyInnerLine == b.everyInnerLine && a.flip == b.flip && a.precision == b.precision && a.distance == b.distance;
}

// The surfaces in use, so that many copies of one effect fill once.
static auto fillMutex = std::mutex{};
static auto liveFills = std::vector<std::weak_ptr<const Filled>>{};

auto sameLines(const std::vector<PointSet>& held, const PointSet* const* sets, std::uint32_t count) -> bool
{
    return std::equal(held.begin(), held.end(), sets, sets + count,
        [](const PointSet& a, const PointSet* b) { return a.geometry() == b->geometry() && a.curveParts() == b->curveParts(); });
}

static auto findFill(const PointSet* const* sets, std::uint32_t count, const MeshRule& rule) -> std::shared_ptr<const Filled>
{
    auto found = std::shared_ptr<const Filled>{};
    const auto gone = [&](const std::weak_ptr<const Filled>& item)
    {
        const auto fill = item.lock();
        if (fill && sameLines(fill->lines, sets, count) && sameSettings(fill->rule, rule))
        {
            found = fill;
        }
        return !fill;
    };
    liveFills.erase(std::remove_if(liveFills.begin(), liveFills.end(), gone), liveFills.end());
    return found;
}

Result fillCurves(const PointSet* const* sets, std::uint32_t count, const MeshRule& rule, std::shared_ptr<const PointSet>& mesh,
    FillNotes& notes) noexcept
{
    notes = {};
    const auto curves = std::all_of(sets, sets + count, [](const PointSet* set) { return set->curve(); });
    if (!curves || count == 0 || rule.fill == 0 || !validMesh(rule))
    {
        notes.problem = curves ? FillProblem::None : FillProblem::NotCurves;
        return Result::InvalidArgument;
    }
    try
    {
        auto fill = std::shared_ptr<const Filled>{};
        {
            const auto lock = std::lock_guard{fillMutex};
            fill = findFill(sets, count, rule);
        }
        if (!fill)
        {
            auto made = std::make_shared<Filled>();
            made->rule = rule;
            auto read = Lines{};
            made->lines.reserve(count);
            for (auto i = 0u; i < count; ++i)
            {
                made->lines.push_back(*sets[i]);
            }
            // Lines without parts are one surface together, so they come first.
            read.parts.push_back({});
            for (const auto parted : {false, true})
            {
                for (auto i = 0u; i < count && notes.problem == FillProblem::None; ++i)
                {
                    notes.problem = (made->lines[i].curveParts() != nullptr) == parted ? readLines(made->lines[i], rule, read, notes) : notes.problem;
                }
            }
            notes.problem = notes.problem == FillProblem::None ? makeMesh(read, rule, made->mesh, notes) : notes.problem;
            if (notes.problem != FillProblem::None)
            {
                return notes.problem == FillProblem::NotFinite ? Result::NonFinite :
                    notes.problem == FillProblem::TooMany ? Result::InsufficientWork : Result::InvalidArgument;
            }
            made->notes = notes;
            const auto lock = std::lock_guard{fillMutex};
            fill = findFill(sets, count, rule); // another thread may have been faster
            if (!fill)
            {
                fill = std::move(made);
                liveFills.push_back(fill);
            }
        }
        notes = fill->notes;
        mesh = {fill, &fill->mesh};
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

}
