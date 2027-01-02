#include "GeometryPlanInternal.h"
#include <map>
#include <new>

namespace liberafx::geometry_plan {

using point_set::Attribute;
using point_set::Domain;

static auto valueAt(const point_set::PointSet& set, std::uint32_t attribute, std::uint32_t point) -> Rgba
{
    double lanes[4]{};
    auto location = point_set::Location{};
    location.domain = Domain::Point;
    location.index = point;
    set.read(location, attribute, lanes);
    return {static_cast<float>(lanes[0]), static_cast<float>(lanes[1]), static_cast<float>(lanes[2]), static_cast<float>(lanes[3])};
}

static auto vectorAt(const point_set::PointSet& set, Attribute attribute, std::uint32_t point) -> model::Vec3
{
    const auto value = valueAt(set, static_cast<std::uint32_t>(attribute), point);
    return {value[0], value[1], value[2]};
}

// Vertices at one place are one weld. Of those, vertices with one normal are smooth together: a UV seam does not become a hard
// edge, even when the importer left the last bits of the two normals different.
static auto topologyOf(const point_set::PointSet& set) -> std::shared_ptr<const model::Topology>
{
    constexpr auto kLbSameNormal = .9998f; // about one degree
    struct Smooth {
        model::Vec3 normal;
        std::uint32_t group;
    };
    auto out = std::make_shared<model::Topology>();
    out->vertexCount = set.count(Domain::Point);
    out->welds.reserve(out->vertexCount);
    out->normalGroups.reserve(out->vertexCount);
    auto known = std::map<std::array<float, 3>, std::uint32_t>{};
    auto smooth = std::vector<std::vector<Smooth>>{}; // of a weld
    for (auto i = 0u; i < out->vertexCount; ++i)
    {
        const auto position = vectorAt(set, Attribute::Position, i);
        const auto place = std::array<float, 3>{position.x + 0.0f, position.y + 0.0f, position.z + 0.0f}; // -0 is the same place as 0
        const auto weld = known.emplace(place, out->weldCount).first->second;
        if (weld == out->weldCount)
        {
            ++out->weldCount;
            smooth.emplace_back();
        }
        out->welds.push_back(weld);
        const auto normal = model::normalized(vectorAt(set, Attribute::Normal, i), {});
        auto& groups = smooth[weld];
        const auto same = std::find_if(groups.begin(), groups.end(), [&](const Smooth& other)
        {
            return model::dot(other.normal, normal) >= kLbSameNormal ||
                (model::dot(other.normal, other.normal) == 0 && model::dot(normal, normal) == 0);
        });
        if (same == groups.end())
        {
            groups.push_back({normal, out->normalGroupCount});
            out->normalGroups.push_back(out->normalGroupCount++);
        }
        else
        {
            out->normalGroups.push_back(same->group);
        }
    }
    const auto triangles = set.count(Domain::Primitive);
    out->indices.resize(std::size_t{triangles} * 3);
    for (auto triangle = 0u; triangle < triangles; ++triangle)
    {
        set.corners(triangle, out->indices.data() + std::size_t{triangle} * 3);
    }
    return out;
}

static auto usable(const point_set::PointSet& set) -> bool
{
    return set.count(Domain::Primitive) != 0 && !set.lines() && !set.curve() && !set.animated();
}

auto validMesh(const MeshRule& rule) -> bool
{
    const auto triangles = std::uint64_t{rule.triangles};
    const auto plain = rule.everyInnerLine == 0 && rule.flip == 0 && rule.precision == 0 && rule.distance == 0;
    const auto lengths = rule.precision >= kLbMinimumFillLength && rule.precision <= model::kLbMaximumCoordinate &&
        (rule.distance == 0 || (rule.distance >= kLbMinimumFillLength && rule.distance <= model::kLbMaximumCoordinate));
    return (rule.fill == 0 ? plain : rule.slot == 0 && rule.fill < 1u << kLbMaxGeometryPointSets && rule.everyInnerLine <= 1 && rule.flip <= 1 && lengths) &&
        rule.slot < kLbMaxGeometryPointSets && rule.columns <= kLbMaxGeometryColumns && (rule.points == 0) == (triangles == 0) &&
        (rule.points == 0) == (rule.places == 0) && (rule.points != 0 || rule.columns == 0) &&
        rule.places <= rule.points && rule.edges <= triangles * 3 && rule.boundary <= triangles * 3;
}

// Not known yet: one triangle, the least it can be.
auto meshCounts(const MeshRule& rule) -> model::MeshCounts
{
    auto out = model::MeshCounts{};
    out.vertices = rule.points != 0 ? rule.points : 3;
    out.triangles = rule.triangles != 0 ? rule.triangles : 1;
    out.edges = rule.points != 0 ? rule.edges : 3;
    out.boundary = rule.points != 0 ? rule.boundary : 3;
    out.places = rule.points != 0 ? rule.places : 3;
    return out;
}

Result describeMesh(const point_set::PointSet& set, MeshRule& rule) noexcept
{
    if (!usable(set))
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto out = rule;
        out.columns = out.edges = out.boundary = 0;
        out.points = out.places = set.count(Domain::Point);
        out.triangles = set.count(Domain::Primitive);
        for (auto k = 0u; k < kLbMaxGeometryColumns; ++k)
        {
            out.columns = set.hasUserColumn(k) ? k + 1 : out.columns;
        }
        // One over the limits is refused by its first two numbers.
        if (out.points <= LIBERA_PROCEDURAL_MAX_VERTICES && out.triangles <= LIBERA_PROCEDURAL_MAX_TRIANGLES)
        {
            const auto topology = topologyOf(set);
            auto split = model::Stage{}, shell = model::Stage{};
            model::subdividedTopology(*topology, split);
            model::solidifiedTopology(*topology, nullptr, 0, shell);
            out.edges = static_cast<std::uint32_t>(split.edges.size());
            out.boundary = static_cast<std::uint32_t>(shell.edges.size());
            out.places = topology->weldCount;
        }
        rule = out;
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

template<typename T, typename Value>
static auto columnOf(std::uint32_t count, Value value) -> Shared<T>
{
    auto out = std::vector<T>(count);
    for (auto i = 0u; i < count; ++i)
    {
        out[i] = value(i);
    }
    return std::make_shared<const std::vector<T>>(std::move(out));
}

auto buildPointSet(const MeshRule& rule, const point_set::PointSet& set, Mesh& mesh) -> Result
{
    mesh.topology = topologyOf(set);
    if (mesh.topology->weldCount > rule.places)
    {
        return Result::InvalidArgument;
    }
    const auto uvs = [&](Attribute attribute)
    {
        return columnOf<Uv>(rule.points, [&](std::uint32_t i)
        {
            const auto value = valueAt(set, static_cast<std::uint32_t>(attribute), i);
            return Uv{value[0], value[1]};
        });
    };
    mesh.uvs = uvs(Attribute::UV0);
    auto& columns = mesh.columns;
    columns.uv1 = uvs(Attribute::UV1);
    columns.colors = columnOf<Rgba>(rule.points, [&](std::uint32_t i) { return valueAt(set, static_cast<std::uint32_t>(Attribute::Color), i); });
    columns.normals = columnOf<model::Vec3>(rule.points, [&](std::uint32_t i) { return model::normalized(vectorAt(set, Attribute::Normal, i), {}); });
    if (set.sectionCount() > 1)
    {
        columns.sections = columnOf<std::uint32_t>(rule.triangles, [&](std::uint32_t i) { return set.section(i); });
    }
    columns.user.resize(rule.columns);
    for (auto k = 0u; k < rule.columns; ++k)
    {
        if (set.hasUserColumn(k))
        {
            columns.user[k] = columnOf<Rgba>(rule.points, [&](std::uint32_t i) { return valueAt(set, point_set::kLbUserColumnBase + k, i); });
        }
    }
    return Result::Ok;
}

void runPointSet(const point_set::PointSet& set, std::vector<model::Vec3>& out)
{
    for (auto i = 0u; i < out.size(); ++i)
    {
        out[i] = vectorAt(set, Attribute::Position, i);
    }
}

auto columnsBytes(const MeshColumns& columns) -> std::uint64_t
{
    const auto bytes = [](const auto& column) { return column ? column->capacity() * sizeof((*column)[0]) : std::size_t{}; };
    auto out = std::uint64_t{bytes(columns.uv1) + bytes(columns.colors) + bytes(columns.normals) + bytes(columns.sections) +
        columns.user.capacity() * sizeof(Shared<Rgba>)};
    for (const auto& column : columns.user)
    {
        out += bytes(column);
    }
    return out;
}

}
