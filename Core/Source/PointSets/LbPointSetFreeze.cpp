#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/LiberaFX.h"

#include <array>
#include <cmath>
#include <map>
#include <new>

// #110 frozen Point Sets: the data a set is built from, read back as the runtime sees it, and built again. And #192: only
// the places of its points, for the copies of a Procedural Model.
namespace liberafx::point_set {

Result places(const PointSet& set, std::vector<float>& positions, std::vector<float>& normals)
{
    positions.clear();
    normals.clear();
    const auto count = set.pickCount(Domain::Point);
    const auto mesh = set.count(Domain::Primitive) != 0 && !set.lines() && !set.curve();
    auto known = std::map<std::array<float, 3>, std::size_t>{};
    for (auto i = 0u; i < count; ++i)
    {
        auto location = Location{};
        double lanes[2][4]{};
        auto status = set.sample(0, Domain::Point, i, 0, 0, 0, location);
        status = status == Result::Ok ? set.read(location, static_cast<std::uint32_t>(Attribute::Position), lanes[0]) : status;
        status = status == Result::Ok ? set.read(location, static_cast<std::uint32_t>(Attribute::Normal), lanes[1]) : status;
        auto place = std::array<float, 3>{};
        for (auto axis = 0; axis < 3; ++axis)
        {
            place[axis] = static_cast<float>(lanes[0][axis]) + 0.0f; // -0 is the same place as 0
            status = status == Result::Ok && !(std::isfinite(place[axis]) && std::isfinite(lanes[1][axis])) ? Result::NonFinite : status;
        }
        if (status != Result::Ok)
        {
            return status;
        }
        const auto next = positions.size();
        const auto at = mesh ? known.emplace(place, next).first->second : next;
        if (at == next)
        {
            positions.insert(positions.end(), place.begin(), place.end());
            normals.resize(normals.size() + 3);
        }
        for (auto axis = 0; axis < 3; ++axis)
        {
            normals[at + axis] += static_cast<float>(lanes[1][axis]);
        }
    }
    for (auto at = std::size_t{}; at < normals.size(); at += 3)
    {
        auto* normal = normals.data() + at;
        const auto length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
        const auto flat = !(length > 1.e-6f);
        for (auto axis = 0; axis < 3; ++axis)
        {
            normal[axis] = flat ? (axis == 1 ? 1.0f : 0.0f) : normal[axis] / length;
        }
    }
    return Result::Ok;
}

Result freeze(const PointSet& set, std::vector<float>& points, std::vector<std::uint32_t>& indices, std::uint8_t& primitive)
{
    points.clear();
    indices.clear();
    primitive = 0;
    if (set.curve()) return Result::InvalidArgument;
    try {
        const auto count = set.count(Domain::Point);
        points.resize(std::size_t{count} * 12);
        static constexpr Attribute order[] = {Attribute::Position, Attribute::Normal, Attribute::Color, Attribute::UV0};
        static constexpr std::uint32_t offsets[] = {0, 3, 6, 10};
        double lanes[4];
        for (auto i = 0u; i < count; ++i) {
            const auto location = Location{0, Domain::Point, i};
            for (auto a = 0; a < 4; ++a) {
                const auto attribute = static_cast<std::uint32_t>(order[a]);
                if (const auto status = set.read(location, attribute, lanes); status != Result::Ok) return status;
                for (auto lane = 0u; lane < builtInWidth(order[a]); ++lane) {
                    if (!std::isfinite(lanes[lane])) return Result::NonFinite;
                    points[std::size_t{i} * 12 + offsets[a] + lane] = static_cast<float>(lanes[lane]);
                }
            }
        }
        const auto primitives = set.count(Domain::Primitive);
        if (primitives == 0) return Result::Ok;
        primitive = set.lines() ? 1 : 2;
        indices.reserve(std::size_t{primitives} * (set.lines() ? 2 : 3));
        std::uint32_t corners[3];
        for (auto p = 0u; p < primitives; ++p) {
            if (!set.corners(p, corners)) return Result::InvalidArgument;
            indices.push_back(corners[0]);
            indices.push_back(corners[1]);
            if (!set.lines()) indices.push_back(corners[2]);
        }
        return Result::Ok;
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

Result thaw(const float* points, std::uint32_t count, const std::uint32_t* indices, std::uint32_t indexCount,
    std::uint8_t primitive, PointSet& out)
{
    if ((count && !points) || (indexCount && !indices) || primitive > 2 || (primitive == 0 && indexCount) ||
        (primitive == 1 && indexCount % 2) || (primitive == 2 && indexCount % 3)) return Result::InvalidArgument;
    try {
        std::vector<LiberaProceduralModelVertex> vertices(count);
        for (auto i = 0u; i < count; ++i) {
            const auto* p = points + std::size_t{i} * 12;
            auto& v = vertices[i];
            for (auto k = 0; k < 3; ++k) { v.position[k] = p[k]; v.normal[k] = p[3 + k]; }
            for (auto k = 0; k < 4; ++k) v.color[k] = p[6 + k];
            v.uv[0] = p[10];
            v.uv[1] = p[11];
            v.tangent[3] = 1;
        }
        // Lines travel as (a, b, b) like Topology Points.
        std::vector<std::uint32_t> triples;
        if (primitive == 1) {
            triples.reserve(std::size_t{indexCount} / 2 * 3);
            for (auto i = 0u; i < indexCount; i += 2) triples.insert(triples.end(), {indices[i], indices[i + 1], indices[i + 1]});
        } else triples.assign(indices, indices + indexCount);
        auto view = LiberaProceduralModelView{};
        view.vertices = vertices.data();
        view.vertexCount = count;
        view.indices = triples.data();
        view.indexCount = static_cast<std::uint32_t>(triples.size());
        return out.configure(view, primitive == 1);
    } catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

} // namespace liberafx::point_set
