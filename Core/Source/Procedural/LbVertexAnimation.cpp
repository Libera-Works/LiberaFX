#include "liberafx/engine/Procedural/LbVertexAnimation.h"
#include "../Package/LbBake.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace liberafx::vertex_animation
{
namespace vertex_animation_detail
{
constexpr auto kLbVertexFloats = std::size_t{12};
constexpr auto kLbTailHeaderBytes = std::size_t{16};

struct Box final
{
    std::array<double, 3> low, high;
    Box()
    {
        low.fill(std::numeric_limits<double>::infinity());
        high.fill(-std::numeric_limits<double>::infinity());
    }
    void add(const std::array<double, 3>& point, double margin = 0)
    {
        for (auto axis = std::size_t{}; axis < 3; ++axis)
        {
            low[axis] = std::min(low[axis], point[axis] - margin);
            high[axis] = std::max(high[axis], point[axis] + margin);
        }
    }
    void add(const std::array<float, 3>& point) { add(std::array<double, 3>{point[0], point[1], point[2]}); }
};

template <typename T>
auto finite(const T& values) -> bool
{
    return std::all_of(values.begin(), values.end(), [](auto value) { return std::isfinite(value); });
}

auto fraction(double value) -> std::uint16_t
{
    return static_cast<std::uint16_t>(std::floor(std::clamp(value, 0.0, 1.0) * 65535.0 + 0.5));
}

auto placeFraction(double value, double low, double size) -> std::uint16_t
{
    return size > 0 ? fraction((value - low) / size) : std::uint16_t{};
}

// The other way round without a loss: 1 - v for a place, and the negative of a part of a rotation.
auto turnedOver(std::uint16_t value) -> std::uint16_t { return static_cast<std::uint16_t>(65535u - value); }

// Two octahedral numbers, 0 to 254 with 127 as zero, the first in the high byte (LiberaVertexAnimationNormal).
auto packNormal(std::array<double, 3> normal) -> std::uint16_t
{
    const auto sum = std::abs(normal[0]) + std::abs(normal[1]) + std::abs(normal[2]);
    if (!(sum > 0)) normal = {0, 1, 0};
    else for (auto& lane : normal) lane /= sum;
    auto x = normal[0], y = normal[1];
    if (normal[2] < 0)
    {
        x = (1 - std::abs(normal[1])) * (normal[0] < 0 ? -1 : 1);
        y = (1 - std::abs(normal[0])) * (normal[1] < 0 ? -1 : 1);
    }
    const auto code = [](double value) { return static_cast<std::uint32_t>(std::floor(value * 127 + 0.5) + 127); };
    return static_cast<std::uint16_t>(code(x) * 256u + code(y));
}

auto unpackNormal(std::uint16_t bits) -> std::array<double, 3>
{
    auto x = (static_cast<double>(bits >> 8u) - 127) / 127, y = (static_cast<double>(bits & 255u) - 127) / 127;
    const auto z = 1 - std::abs(x) - std::abs(y);
    const auto fold = std::max(-z, 0.0);
    x += x >= 0 ? -fold : fold;
    y += y >= 0 ? -fold : fold;
    return {x, y, z};
}

auto rowsOfFrame(std::uint32_t columns) -> std::uint32_t { return (columns + kLbTextureWidth - 1) / kLbTextureWidth; }

// The mesh, the frames and the limits; not the box and the texels.
auto validShape(const Animation& a) -> bool
{
    const auto pieces = a.movement == Movement::Pieces;
    if (!pieces && a.movement != Movement::Vertices) return false;
    if (a.frames < 1 || a.frames > bake::kLbMaxFrames || !std::isfinite(a.frameRate) || a.frameRate < 0 ||
        (a.frames > 1 && a.frameRate <= 0)) return false;
    if (a.vertices.empty() || a.vertices.size() > kLbMaxVertices || a.indices.empty() || a.indices.size() > kLbMaxIndices ||
        a.indices.size() % 3 != 0) return false;
    if (pieces ? a.pivots.empty() || a.pivots.size() > kLbMaxPieces || a.pieceOf.size() != a.vertices.size()
               : !a.pivots.empty() || !a.pieceOf.empty()) return false;
    const auto rows = std::uint64_t{rowsOfFrame(a.columns())} * (a.frames + (pieces ? 1u : 0u));
    if (rows > kLbMaxTextureRows) return false;
    const auto below = [](const std::vector<std::uint32_t>& numbers, std::size_t limit)
    { return std::all_of(numbers.begin(), numbers.end(), [limit](std::uint32_t number) { return number < limit; }); };
    if (!below(a.indices, a.vertices.size()) || !below(a.pieceOf, a.pivots.size())) return false;
    return std::all_of(a.vertices.begin(), a.vertices.end(), [](const Vertex& vertex)
        { return finite(vertex.position) && finite(vertex.normal) && finite(vertex.color) && finite(vertex.uv); }) &&
        std::all_of(a.pivots.begin(), a.pivots.end(), [](const std::array<float, 3>& pivot) { return finite(pivot); });
}

auto texelValues(const Animation& a) -> std::size_t { return std::size_t{a.columns()} * a.frames * 4; }

// The resting mesh and the pivots lie in the box, as the texture and the drawing take for granted.
auto restInBox(const Animation& a) -> bool
{
    const auto inside = [&a](const std::array<float, 3>& point)
    {
        for (auto axis = std::size_t{}; axis < 3; ++axis)
        {
            const auto slack = 1e-6 * (std::abs(a.boxMin[axis]) + a.boxSize[axis]);
            if (point[axis] < a.boxMin[axis] - slack || point[axis] > a.boxMin[axis] + a.boxSize[axis] + slack) return false;
        }
        return true;
    };
    return std::all_of(a.vertices.begin(), a.vertices.end(), [&inside](const Vertex& vertex) { return inside(vertex.position); }) &&
        std::all_of(a.pivots.begin(), a.pivots.end(), inside);
}

auto headerOf(const Animation& a) -> bake::Header
{
    auto h = bake::Header{};
    h.kind = bake::Kind::VertexAnimation;
    h.format = bake::ValueFormat::Unorm16;
    h.channels = 4;
    h.dims = {a.columns(), 1, 1};
    h.frames = a.frames;
    h.frameRate = a.frameRate;
    h.loop = a.loop;
    h.boxMin = a.boxMin;
    h.boxSize = a.boxSize;
    h.sourceHash = a.sourceHash;
    return h;
}

void setBox(Animation& a, const Box& box)
{
    for (auto axis = std::size_t{}; axis < 3; ++axis)
    {
        a.boxMin[axis] = box.low[axis];
        a.boxSize[axis] = box.high[axis] - box.low[axis];
    }
}

auto turn(const std::array<double, 4>& q, const std::array<double, 3>& v) -> std::array<double, 3>
{
    const auto cross = [&q](const std::array<double, 3>& b)
    { return std::array<double, 3>{q[1] * b[2] - q[2] * b[1], q[2] * b[0] - q[0] * b[2], q[0] * b[1] - q[1] * b[0]}; };
    auto side = cross(v);
    for (auto& lane : side) lane *= 2;
    const auto last = cross(side);
    return {v[0] + side[0] * q[3] + last[0], v[1] + side[1] * q[3] + last[1], v[2] + side[2] * q[3] + last[2]};
}

template <typename T>
void append(std::vector<std::uint8_t>& out, const T* values, std::size_t count)
{
    if (count == 0) return;
    const auto at = out.size();
    out.resize(at + count * sizeof(T));
    std::memcpy(out.data() + at, values, count * sizeof(T));
}

template <typename T>
void take(const std::uint8_t*& at, T* values, std::size_t count)
{
    if (count == 0) return;
    std::memcpy(values, at, count * sizeof(T));
    at += count * sizeof(T);
}
} // namespace vertex_animation_detail
using namespace vertex_animation_detail;

static_assert(sizeof(Vertex) == kLbVertexFloats * sizeof(float));

auto setVertices(Animation& animation, const std::vector<float>& positions, const std::vector<float>& normals) -> Result
{
    if (animation.movement != Movement::Vertices || !validShape(animation)) return Result::InvalidArgument;
    const auto count = animation.vertices.size() * animation.frames;
    if (positions.size() != count * 3 || normals.size() != count * 3 || !finite(positions) || !finite(normals)) return Result::InvalidArgument;
    auto box = Box{};
    for (const auto& vertex : animation.vertices) box.add(vertex.position);
    for (auto i = std::size_t{}; i < count; ++i) box.add(std::array<float, 3>{positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]});
    auto next = animation;
    setBox(next, box);
    next.texels.resize(count * 4);
    for (auto i = std::size_t{}; i < count; ++i)
    {
        for (auto axis = std::size_t{}; axis < 3; ++axis)
            next.texels[i * 4 + axis] = placeFraction(positions[i * 3 + axis], next.boxMin[axis], next.boxSize[axis]);
        next.texels[i * 4 + 3] = packNormal({normals[i * 3], normals[i * 3 + 1], normals[i * 3 + 2]});
    }
    animation = std::move(next);
    return Result::Ok;
}

auto setPieces(Animation& animation, const std::vector<Pose>& poses) -> Result
{
    if (animation.movement != Movement::Pieces || !validShape(animation)) return Result::InvalidArgument;
    const auto pieces = animation.pivots.size();
    if (poses.size() != pieces * animation.frames) return Result::InvalidArgument;
    auto rotations = std::vector<std::array<double, 4>>(poses.size());
    for (auto i = std::size_t{}; i < poses.size(); ++i)
    {
        const auto& pose = poses[i];
        if (!finite(pose.place) || !finite(pose.rotation) || !(pose.size >= 0 && pose.size <= 1)) return Result::InvalidArgument;
        auto square = 0.0;
        for (const auto lane : pose.rotation) square += double{lane} * lane;
        if (square < 1e-12) return Result::InvalidArgument;
        for (auto lane = std::size_t{}; lane < 4; ++lane) rotations[i][lane] = pose.rotation[lane] / std::sqrt(square);
    }
    const auto arm = [&animation](std::size_t vertex)
    {
        auto result = std::array<double, 3>{};
        const auto& pivot = animation.pivots[animation.pieceOf[vertex]];
        for (auto axis = std::size_t{}; axis < 3; ++axis) result[axis] = double{animation.vertices[vertex].position[axis]} - pivot[axis];
        return result;
    };
    auto box = Box{};
    auto reach = std::vector<double>(pieces); // how far the farthest vertex of a piece is from its pivot
    for (const auto& pivot : animation.pivots) box.add(pivot);
    for (auto vertex = std::size_t{}; vertex < animation.vertices.size(); ++vertex)
    {
        box.add(animation.vertices[vertex].position);
        const auto offset = arm(vertex);
        auto& farthest = reach[animation.pieceOf[vertex]];
        farthest = std::max(farthest, std::sqrt(offset[0] * offset[0] + offset[1] * offset[1] + offset[2] * offset[2]));
    }
    // Between two frames a turning vertex leaves the straight line by at most r (1 - cos(a / 2)); |dot| is that cosine.
    auto margins = std::vector<double>(poses.size());
    for (auto frame = std::uint32_t{}; frame < animation.frames; ++frame)
    {
        const auto last = frame + 1 == animation.frames;
        if (last && !animation.loop) break;
        for (auto piece = std::size_t{}; piece < pieces; ++piece)
        {
            const auto from = frame * pieces + piece, to = (last ? 0 : frame + 1) * pieces + piece;
            auto dot = 0.0;
            for (auto lane = std::size_t{}; lane < 4; ++lane) dot += rotations[from][lane] * rotations[to][lane];
            const auto margin = reach[piece] * std::max(poses[from].size, poses[to].size) * std::max(0.0, 1 - std::abs(dot));
            margins[from] = std::max(margins[from], margin);
            margins[to] = std::max(margins[to], margin);
        }
    }
    for (auto frame = std::uint32_t{}; frame < animation.frames; ++frame)
    {
        for (auto piece = std::size_t{}; piece < pieces; ++piece) box.add(poses[frame * pieces + piece].place);
        for (auto vertex = std::size_t{}; vertex < animation.vertices.size(); ++vertex)
        {
            const auto at = frame * pieces + animation.pieceOf[vertex];
            auto point = turn(rotations[at], arm(vertex));
            for (auto axis = std::size_t{}; axis < 3; ++axis) point[axis] = point[axis] * poses[at].size + poses[at].place[axis];
            box.add(point, margins[at]);
        }
    }
    auto next = animation;
    setBox(next, box);
    next.texels.resize(poses.size() * 8);
    for (auto i = std::size_t{}; i < poses.size(); ++i)
    {
        for (auto axis = std::size_t{}; axis < 3; ++axis)
            next.texels[i * 8 + axis] = placeFraction(poses[i].place[axis], next.boxMin[axis], next.boxSize[axis]);
        next.texels[i * 8 + 3] = fraction(poses[i].size);
        for (auto lane = std::size_t{}; lane < 4; ++lane) next.texels[i * 8 + 4 + lane] = fraction(rotations[i][lane] * 0.5 + 0.5);
    }
    animation = std::move(next);
    return Result::Ok;
}

auto same(const Animation& a, const Animation& b) noexcept -> bool
{
    const auto equal = [](const auto& x, const auto& y) { // by their bits: every list holds plain numbers without gaps
        return x.size() == y.size() && (x.empty() || std::memcmp(x.data(), y.data(), x.size() * sizeof(x[0])) == 0);
    };
    return a.movement == b.movement && a.frames == b.frames && a.frameRate == b.frameRate && a.loop == b.loop && a.boxMin == b.boxMin && a.boxSize == b.boxSize &&
        a.sourceHash == b.sourceHash && equal(a.vertices, b.vertices) && equal(a.indices, b.indices) && equal(a.pieceOf, b.pieceOf) && equal(a.pivots, b.pivots) &&
        equal(a.texels, b.texels);
}

auto read(const std::uint8_t* bytes, std::size_t count, Animation& out) -> Result
{
    auto h = bake::Header{};
    auto payload = std::uint64_t{};
    if (const auto result = bake::readHeader(bytes, count, h, payload); result != Result::Ok) return result;
    if (h.kind != bake::Kind::VertexAnimation || payload > bake::kLbMaxPayload || payload != h.valuesPerFrame() * h.frames * 2 ||
        count - bake::kLbHeaderBytes < payload + kLbTailHeaderBytes) return Result::InvalidBinary;
    // Every size is checked against the bytes that are there before anything is allocated.
    const auto* at = bytes + bake::kLbHeaderBytes + payload;
    auto sizes = std::array<std::uint32_t, 4>{};
    take(at, sizes.data(), sizes.size());
    const auto movement = sizes[0], vertexCount = sizes[1], indexCount = sizes[2], pieceCount = sizes[3];
    const auto pieces = movement == static_cast<std::uint32_t>(Movement::Pieces);
    if (movement > 1 || vertexCount > kLbMaxVertices || indexCount > kLbMaxIndices || pieceCount > kLbMaxPieces) return Result::InvalidBinary;
    const auto tail = kLbTailHeaderBytes + std::uint64_t{vertexCount} * sizeof(Vertex) + std::uint64_t{pieceCount} * 12 +
        (pieces ? std::uint64_t{vertexCount} * 4 : 0) + std::uint64_t{indexCount} * 4;
    if (count - bake::kLbHeaderBytes - payload != tail) return Result::InvalidBinary;
    auto a = Animation{};
    a.movement = static_cast<Movement>(movement);
    a.frames = h.frames;
    a.frameRate = h.frameRate;
    a.loop = h.loop;
    a.boxMin = h.boxMin;
    a.boxSize = h.boxSize;
    a.sourceHash = h.sourceHash;
    a.vertices.resize(vertexCount);
    a.pivots.resize(pieceCount);
    a.pieceOf.resize(pieces ? vertexCount : 0);
    a.indices.resize(indexCount);
    take(at, a.vertices.data(), a.vertices.size());
    take(at, a.pivots.data(), a.pivots.size());
    take(at, a.pieceOf.data(), a.pieceOf.size());
    take(at, a.indices.data(), a.indices.size());
    if (!validShape(a) || a.columns() != h.dims[0] || !restInBox(a)) return Result::InvalidBinary;
    a.texels.resize(texelValues(a));
    const auto* values = bytes + bake::kLbHeaderBytes;
    take(values, a.texels.data(), a.texels.size());
    out = std::move(a);
    return Result::Ok;
}

auto write(const Animation& animation, std::vector<std::uint8_t>& out) -> Result
{
    if (!validShape(animation) || animation.texels.size() != texelValues(animation) || !restInBox(animation)) return Result::InvalidArgument;
    auto bytes = std::vector<std::uint8_t>{};
    if (const auto result = bake::writeHeader(headerOf(animation), animation.texels.size() * 2, bytes); result != Result::Ok) return result;
    append(bytes, animation.texels.data(), animation.texels.size());
    const auto sizes = std::array<std::uint32_t, 4>{static_cast<std::uint32_t>(animation.movement),
        static_cast<std::uint32_t>(animation.vertices.size()), static_cast<std::uint32_t>(animation.indices.size()),
        static_cast<std::uint32_t>(animation.pivots.size())};
    append(bytes, sizes.data(), sizes.size());
    append(bytes, animation.vertices.data(), animation.vertices.size());
    append(bytes, animation.pivots.data(), animation.pivots.size());
    append(bytes, animation.pieceOf.data(), animation.pieceOf.size());
    append(bytes, animation.indices.data(), animation.indices.size());
    out = std::move(bytes);
    return Result::Ok;
}

auto makeTexture(const Animation& animation, const CoordinateBasis& basis, Texture& out) -> Result
{
    if (!validCoordinateBasis(basis) || !validShape(animation) || animation.texels.size() != texelValues(animation)) return Result::InvalidArgument;
    const auto pieces = animation.movement == Movement::Pieces;
    const auto columns = animation.columns();
    auto texture = Texture{};
    texture.width = std::min(columns, kLbTextureWidth);
    texture.rowsPerFrame = rowsOfFrame(columns);
    texture.height = texture.rowsPerFrame * (animation.frames + (pieces ? 1u : 0u));
    texture.texels.resize(std::size_t{texture.width} * texture.height * 4);
    // An engine's axes are a swap and a change of sign (LbCoordinateBasis.h).
    auto target = std::array<std::size_t, 3>{};
    auto turned = std::array<bool, 3>{};
    auto mirrored = false;
    for (auto axis = std::size_t{}; axis < 3; ++axis)
    {
        target[axis] = static_cast<std::size_t>(std::abs(basis.axes[axis]) - 1);
        turned[axis] = basis.axes[axis] < 0;
        const auto low = turned[axis] ? -(animation.boxMin[axis] + animation.boxSize[axis]) : animation.boxMin[axis];
        texture.boxMin[target[axis]] = static_cast<float>(low * basis.unitsPerMetre);
        texture.boxSize[target[axis]] = static_cast<float>(animation.boxSize[axis] * basis.unitsPerMetre);
        mirrored = mirrored != turned[axis];
        for (auto other = std::size_t{}; other < axis; ++other) mirrored = mirrored != (target[other] > target[axis]);
    }
    const auto texelAt = [&texture](std::size_t frame, std::size_t column)
    {
        const auto row = frame * texture.rowsPerFrame + column / kLbTextureWidth;
        return texture.texels.data() + (row * texture.width + column % kLbTextureWidth) * 4;
    };
    const auto writePlace = [&target, &turned](const std::uint16_t* from, std::uint16_t* to)
    {
        for (auto axis = std::size_t{}; axis < 3; ++axis) to[target[axis]] = turned[axis] ? turnedOver(from[axis]) : from[axis];
    };
    for (auto frame = std::uint32_t{}; frame < animation.frames; ++frame)
        for (auto column = std::uint32_t{}; column < columns; ++column)
        {
            const auto* from = animation.texels.data() + (std::size_t{frame} * columns + column) * 4;
            auto* to = texelAt(frame, column);
            to[3] = from[3];
            if (pieces && column % 2 == 1)
            {
                // A mirroring change of axes turns a rotation the other way.
                for (auto axis = std::size_t{}; axis < 3; ++axis) to[target[axis]] = turned[axis] != mirrored ? turnedOver(from[axis]) : from[axis];
                continue;
            }
            writePlace(from, to);
            if (pieces) continue;
            const auto normal = unpackNormal(from[3]);
            auto host = std::array<double, 3>{};
            for (auto axis = std::size_t{}; axis < 3; ++axis) host[target[axis]] = turned[axis] ? -normal[axis] : normal[axis];
            to[3] = packNormal(host);
        }
    for (auto piece = std::size_t{}; piece < animation.pivots.size(); ++piece)
    {
        auto rest = std::array<std::uint16_t, 3>{};
        for (auto axis = std::size_t{}; axis < 3; ++axis)
            rest[axis] = placeFraction(animation.pivots[piece][axis], animation.boxMin[axis], animation.boxSize[axis]);
        auto* to = texelAt(animation.frames, piece * 2);
        writePlace(rest.data(), to);
        to[3] = 65535;
    }
    out = std::move(texture);
    return Result::Ok;
}

auto columnOf(const Animation& animation, std::uint32_t vertex) noexcept -> std::array<float, 2>
{
    const auto column = animation.movement == Movement::Pieces ? (vertex < animation.pieceOf.size() ? animation.pieceOf[vertex] * 2 : 0u) : vertex;
    return {static_cast<float>(column % kLbTextureWidth), static_cast<float>(column / kLbTextureWidth)};
}

auto restingMesh(const Animation& animation) -> std::vector<LiberaProceduralModelVertex>
{
    auto out = std::vector<LiberaProceduralModelVertex>(animation.vertices.size());
    for (auto index = std::size_t{}; index < out.size(); ++index)
    {
        const auto& from = animation.vertices[index];
        const auto column = columnOf(animation, static_cast<std::uint32_t>(index));
        out[index] = {{from.position[0], from.position[1], from.position[2]}, {from.normal[0], from.normal[1], from.normal[2]}, {1, 0, 0, 1},
            {from.uv[0], from.uv[1]}, {column[0], column[1]}, {from.color[0], from.color[1], from.color[2], from.color[3]}};
    }
    return out;
}
} // namespace liberafx::vertex_animation
