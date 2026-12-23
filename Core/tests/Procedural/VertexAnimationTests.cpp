// Models that move from a texture (#351, docs/design/vertex-animation.md). The files of Tools/Write-VertexAnimationData.py go
// through Core and through the text of the shader (VertexAnimation.lsl, compiled as C++), as an engine draws them, and every
// vertex must be where the script's formula says, in the axes of every engine.
#include "../../Source/Math/LbFloatPolicy.h"
#include "../../Source/Gpu/LbLslCpp.h"
#include "../../Source/Package/LbBake.h"
#include "../TestCheck.h"
#include "liberafx/engine/Procedural/LbVertexAnimation.h"
#include "liberafx/renderer/VertexAnimation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace liberafx::gpu_reference
{
#include "../../Source/Procedural/LbVertexAnimationShader.generated.inl"
} // namespace liberafx::gpu_reference

namespace vertex_animation_tests
{
namespace shader = liberafx::gpu_reference;
namespace animation = liberafx::vertex_animation;
using animation::Animation;
using animation::Movement;
using liberafx::CoordinateBasis;
using liberafx::Result;
using liberafx::SpatialValueKind;
using Vec3 = std::array<double, 3>;

constexpr auto kPi = 3.14159265358979323846;

struct Point final
{
    Vec3 position{}, normal{};
};

// What an engine does: it holds the texture and the box, and its vertex stage reads single texels.
struct Drawn final
{
    explicit Drawn(const Animation& source, const CoordinateBasis& host) : model(source), basis(host)
    {
        LIBERAFX_CHECK(animation::makeTexture(model, basis, texture) == Result::Ok);
        LIBERAFX_CHECK(texture.texels.size() == std::size_t{texture.width} * texture.height * 4);
    }
    auto texel(shader::float2 column, float frame, float part) const -> shader::float4
    {
        const auto at = shader::LiberaVertexAnimationTexel(column, frame, static_cast<float>(texture.rowsPerFrame), part);
        LIBERAFX_CHECK(at.x >= 0 && at.y >= 0 && at.x < static_cast<int>(texture.width) && at.y < static_cast<int>(texture.height));
        const auto* lanes = texture.texels.data() + (static_cast<std::size_t>(at.y) * texture.width + static_cast<std::size_t>(at.x)) * 4;
        return {lanes[0] / 65535.0f, lanes[1] / 65535.0f, lanes[2] / 65535.0f, lanes[3] / 65535.0f};
    }
    auto vertex(std::uint32_t index, float frame) const -> Point
    {
        const auto uv = animation::columnOf(model, index);
        LIBERAFX_CHECK(uv[0] < 1024 && uv[1] < 1024);
        const auto column = shader::float2(uv[0], uv[1]);
        const auto low = shader::float3(texture.boxMin[0], texture.boxMin[1], texture.boxMin[2]);
        const auto size = shader::float3(texture.boxSize[0], texture.boxSize[1], texture.boxSize[2]);
        const auto count = static_cast<float>(model.frames);
        auto first = 0.0f, second = 0.0f, blend = 0.0f;
        shader::LiberaVertexAnimationFrames(frame, count, model.loop, first, second, blend);
        const auto rest = host({{model.vertices[index].position[0], model.vertices[index].position[1], model.vertices[index].position[2]},
            {model.vertices[index].normal[0], model.vertices[index].normal[1], model.vertices[index].normal[2]}});
        auto position = shader::float3(float(rest.position[0]), float(rest.position[1]), float(rest.position[2]));
        auto normal = shader::float3(float(rest.normal[0]), float(rest.normal[1]), float(rest.normal[2]));
        if (model.movement == Movement::Vertices)
            shader::LiberaVertexAnimationVertex(texel(column, first, 0), texel(column, second, 0), blend, low, size, position, normal);
        else
            shader::LiberaVertexAnimationPiece(texel(column, first, 0), texel(column, first, 1), texel(column, second, 0),
                texel(column, second, 1), texel(column, count, 0), blend, low, size, position, normal);
        return {{position.x, position.y, position.z}, {normal.x, normal.y, normal.z}};
    }
    auto host(const Point& effect) const -> Point
    {
        auto result = Point{};
        LIBERAFX_CHECK(liberafx::convertCoordinates(basis, SpatialValueKind::Position, true, effect.position.data(), 3, result.position.data()) == Result::Ok);
        LIBERAFX_CHECK(liberafx::convertCoordinates(basis, SpatialValueKind::Normal, true, effect.normal.data(), 3, result.normal.data()) == Result::Ok);
        return result;
    }
    const Animation& model;
    CoordinateBasis basis;
    animation::Texture texture;
};

auto distance(const Vec3& a, const Vec3& b) -> double { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

auto turned(const std::array<double, 4>& q, const Vec3& v) -> Vec3
{
    // The rotation as a matrix, unlike the shader and Core.
    const auto [x, y, z, w] = q;
    return {(1 - 2 * (y * y + z * z)) * v[0] + 2 * (x * y - z * w) * v[1] + 2 * (x * z + y * w) * v[2],
        2 * (x * y + z * w) * v[0] + (1 - 2 * (x * x + z * z)) * v[1] + 2 * (y * z - x * w) * v[2],
        2 * (x * z - y * w) * v[0] + 2 * (y * z + x * w) * v[1] + (1 - 2 * (x * x + y * y)) * v[2]};
}

// The formulas of Tools/Write-VertexAnimationData.py.
auto flagPoint(std::uint32_t vertex, std::uint32_t frame) -> Point
{
    const auto u = (vertex % 13) / 12.0, v = (vertex / 13) / 8.0;
    const auto turn = 2 * kPi * (1.25 * u - frame / 24.0) + 0.6 * v;
    const auto x = 0.15 * (std::sin(turn) + u * std::cos(turn) * 2.5 * kPi) / 1.2, y = 0.15 * u * std::cos(turn) * 0.6 / 0.8;
    const auto length = std::sqrt(x * x + y * y + 1);
    return {{1.2 * u, 1 + 0.8 * v, 0.15 * u * std::sin(turn)}, {-x / length, -y / length, 1 / length}};
}

auto boxPivot(std::uint32_t piece) -> Vec3 { return {(piece & 1u) * 0.5 - 0.25, (piece >> 1u & 1u) * 0.5 + 0.25, (piece >> 2u & 1u) * 0.5 - 0.25}; }

struct BoxPose final
{
    Vec3 place{};
    double size = 1;
    std::array<double, 4> rotation{};
};
auto boxPose(std::uint32_t piece, std::uint32_t frame) -> BoxPose
{
    const auto pivot = boxPivot(piece);
    const auto seconds = frame / 30.0, half = seconds * (2 + piece) / 2, sine = std::sin(half) / std::sqrt(0.1875);
    const auto height = pivot[1] + (2 + 4 * (pivot[1] - 0.5)) * seconds - 4.905 * seconds * seconds;
    return {{pivot[0] * (1 + 4 * seconds), std::max(height, 0.25), pivot[2] * (1 + 4 * seconds)}, std::min(1.0, (30.0 - frame) / 10),
        {sine * pivot[2], sine * 0.25, sine * -pivot[0], std::cos(half)}};
}

auto boxPoint(const Animation& box, std::uint32_t vertex, std::uint32_t frame) -> Point
{
    const auto piece = vertex / 24;
    const auto pivot = boxPivot(piece);
    const auto pose = boxPose(piece, frame);
    const auto& rest = box.vertices[vertex];
    auto result = Point{turned(pose.rotation, {rest.position[0] - pivot[0], rest.position[1] - pivot[1], rest.position[2] - pivot[2]}),
        turned(pose.rotation, {rest.normal[0], rest.normal[1], rest.normal[2]})};
    for (auto axis = std::size_t{}; axis < 3; ++axis) result.position[axis] = result.position[axis] * pose.size + pose.place[axis];
    return result;
}

const CoordinateBasis kBases[] = {CoordinateBasis::unity(), CoordinateBasis::unreal(), CoordinateBasis::godot(),
    {{-3, 1, -2}, 10}, {{2, 1, 3}, 1}};

template <typename Formula>
void testPlaces(const Animation& model, double tolerance, const Formula& formula)
{
    for (const auto& basis : kBases)
    {
        const auto drawn = Drawn(model, basis);
        for (auto frame = 0u; frame < model.frames; ++frame)
            for (auto vertex = 0u; vertex < model.vertices.size(); ++vertex)
            {
                const auto wanted = drawn.host(formula(vertex, frame));
                const auto found = drawn.vertex(vertex, static_cast<float>(frame));
                LIBERAFX_CHECK(distance(found.position, wanted.position) < tolerance * basis.unitsPerMetre);
                LIBERAFX_CHECK(distance(found.normal, wanted.normal) < 0.02); // about a degree
            }
    }
}

// Every place at any time is in the box that hides and sorts the model, also between two frames.
void testBox(const Animation& model)
{
    const auto drawn = Drawn(model, CoordinateBasis::unreal());
    for (auto step = 0u; step < model.frames * 8; ++step)
        for (auto vertex = 0u; vertex < model.vertices.size(); ++vertex)
        {
            const auto place = drawn.vertex(vertex, static_cast<float>(step) / 8).position;
            for (auto axis = std::size_t{}; axis < 3; ++axis)
                LIBERAFX_CHECK(place[axis] >= drawn.texture.boxMin[axis] - 0.01 &&
                    place[axis] <= double{drawn.texture.boxMin[axis]} + drawn.texture.boxSize[axis] + 0.01);
        }
}

void testBetweenFrames(const Animation& flag, const Animation& box)
{
    const auto cloth = Drawn(flag, CoordinateBasis::unity());
    const auto pieces = Drawn(box, CoordinateBasis::unity());
    for (auto vertex = 0u; vertex < flag.vertices.size(); ++vertex)
    {
        // The loop goes from its last frame to its first; the end of the loop is its beginning.
        const auto last = flagPoint(vertex, 23).position, first = flagPoint(vertex, 0).position;
        const auto middle = Vec3{(last[0] + first[0]) / 2, (last[1] + first[1]) / 2, (last[2] + first[2]) / 2};
        LIBERAFX_CHECK(distance(cloth.vertex(vertex, 23.5f).position, middle) < 1e-4);
        LIBERAFX_CHECK(distance(cloth.vertex(vertex, 24.0f).position, first) < 1e-4);
    }
    for (auto vertex = 0u; vertex < box.vertices.size(); ++vertex)
    {
        // Half way between two frames a rigid piece has turned half way, and is still rigid.
        const auto piece = vertex / 24;
        const auto from = boxPose(piece, 7), to = boxPose(piece, 8);
        const auto half = 7.5 / 30 * (2 + piece) / 2, sine = std::sin(half) / std::sqrt(0.1875);
        const auto pivot = boxPivot(piece);
        const auto& rest = box.vertices[vertex].position;
        auto wanted = turned({sine * pivot[2], sine * 0.25, sine * -pivot[0], std::cos(half)},
            {rest[0] - pivot[0], rest[1] - pivot[1], rest[2] - pivot[2]});
        for (auto axis = std::size_t{}; axis < 3; ++axis) wanted[axis] += (from.place[axis] + to.place[axis]) / 2;
        LIBERAFX_CHECK(distance(pieces.vertex(vertex, 7.5f).position, wanted) < 2e-4);
        // Without a loop the last frame stays, and the pieces are gone.
        LIBERAFX_CHECK(distance(pieces.vertex(vertex, 99.0f).position, boxPose(piece, 30).place) < 2e-4);
    }
}

void testFrames()
{
    // One place, 0 to 1, for everybody. Without a loop the ends stay; a loop goes on, and its 1 is its first frame.
    const auto frame = [](float place, float frames, bool loops) { return shader::LiberaVertexAnimationFrame(place, frames, loops); };
    LIBERAFX_CHECK(frame(0, 31, false) == 0 && frame(0.5f, 31, false) == 15 && frame(1, 31, false) == 30);
    LIBERAFX_CHECK(frame(2, 31, false) == 30 && frame(-1, 31, false) == 0 && frame(0.7f, 1, false) == 0);
    LIBERAFX_CHECK(frame(0.5f, 24, true) == 12 && frame(1, 24, true) == 0 && frame(2.25f, 24, true) == 6 && frame(-0.25f, 24, true) == 18);
}

auto within(std::uint16_t a, std::uint16_t b) -> bool { return std::abs(int{a} - int{b}) <= 1; }

// Core makes the same from the same movement: the texels, and a box that is not smaller than the movement.
void testBuild(const Animation& flag, const Animation& box)
{
    auto cloth = flag;
    auto positions = std::vector<float>{}, normals = std::vector<float>{};
    for (auto frame = 0u; frame < flag.frames; ++frame)
        for (auto vertex = 0u; vertex < flag.vertices.size(); ++vertex)
        {
            const auto point = flagPoint(vertex, frame);
            for (const auto lane : point.position) positions.push_back(static_cast<float>(lane));
            for (const auto lane : point.normal) normals.push_back(static_cast<float>(lane));
        }
    cloth.texels.clear();
    LIBERAFX_CHECK(animation::setVertices(cloth, positions, normals) == Result::Ok);
    LIBERAFX_CHECK(cloth.texels.size() == flag.texels.size());
    for (auto i = std::size_t{}; i < flag.texels.size(); ++i)
        if (i % 4 != 3) LIBERAFX_CHECK(within(cloth.texels[i], flag.texels[i]));
        else LIBERAFX_CHECK(within(cloth.texels[i] >> 8, flag.texels[i] >> 8) && within(cloth.texels[i] & 255, flag.texels[i] & 255));
    LIBERAFX_CHECK(distance(cloth.boxMin, flag.boxMin) < 1e-5 && distance(cloth.boxSize, flag.boxSize) < 1e-5);
    positions.pop_back();
    LIBERAFX_CHECK(animation::setVertices(cloth, positions, normals) == Result::InvalidArgument);

    auto broken = box;
    auto poses = std::vector<animation::Pose>{};
    for (auto frame = 0u; frame < box.frames; ++frame)
        for (auto piece = 0u; piece < 8; ++piece)
        {
            const auto pose = boxPose(piece, frame);
            auto& stored = poses.emplace_back();
            stored.size = static_cast<float>(pose.size);
            for (auto axis = std::size_t{}; axis < 3; ++axis) stored.place[axis] = static_cast<float>(pose.place[axis]);
            // Any length, and either sign, is the same rotation.
            for (auto lane = std::size_t{}; lane < 4; ++lane) stored.rotation[lane] = static_cast<float>(pose.rotation[lane] * (frame % 2 ? -3 : 2));
        }
    LIBERAFX_CHECK(animation::setPieces(broken, poses) == Result::Ok);
    testPlaces(broken, 2e-4, [&](std::uint32_t vertex, std::uint32_t frame) { return boxPoint(broken, vertex, frame); });
    testBox(broken);
    // The script's box has two centimetres to spare; Core's own is not larger.
    for (auto axis = std::size_t{}; axis < 3; ++axis) LIBERAFX_CHECK(broken.boxSize[axis] <= box.boxSize[axis] + 1e-6);
    poses[5].rotation = {};
    LIBERAFX_CHECK(animation::setPieces(broken, poses) == Result::InvalidArgument);
    LIBERAFX_CHECK(animation::setVertices(broken, positions, normals) == Result::InvalidArgument);
}

// A lying bar turns from 45 to 135 degrees in one frame: it stands upright between the frames, higher than in either; the box knows it.
void testFastTurn()
{
    auto bar = Animation{};
    bar.movement = Movement::Pieces;
    bar.frames = 2;
    bar.frameRate = 10;
    bar.vertices = {{{-1, 0, 0}}, {{1, 0, 0}}, {{1, 0.1f, 0}}};
    bar.indices = {0, 1, 2};
    bar.pieceOf = {0, 0, 0};
    bar.pivots.push_back({0, 0, 0});
    const auto at = [](double degrees) -> animation::Pose
    {
        const auto half = degrees * kPi / 360;
        return {{0, 0, 0}, 1, {0, 0, static_cast<float>(std::sin(half)), static_cast<float>(std::cos(half))}};
    };
    LIBERAFX_CHECK(animation::setPieces(bar, {at(45), at(135)}) == Result::Ok);
    const auto upright = Drawn(bar, CoordinateBasis::unity()).vertex(1, 0.5f).position;
    LIBERAFX_CHECK(distance(upright, {0, 1, 0}) < 1e-3 && bar.boxMin[1] + bar.boxSize[1] > 1);
    testBox(bar);
}

// More texels a frame than the texture is wide: a frame takes several rows.
void testRows()
{
    auto strip = Animation{};
    strip.frames = 3;
    strip.frameRate = 30;
    strip.vertices.resize(2500);
    strip.indices = {0, 1, 2};
    auto positions = std::vector<float>{}, normals = std::vector<float>{};
    const auto place = [](std::uint32_t vertex, std::uint32_t frame) { return Vec3{vertex / 2500.0, frame * 1.0, (vertex % 7) * 0.1}; };
    for (auto frame = 0u; frame < strip.frames; ++frame)
        for (auto vertex = 0u; vertex < strip.vertices.size(); ++vertex)
        {
            for (const auto lane : place(vertex, frame)) positions.push_back(static_cast<float>(lane));
            normals.insert(normals.end(), {0, 0, -1});
        }
    LIBERAFX_CHECK(animation::setVertices(strip, positions, normals) == Result::Ok);
    const auto drawn = Drawn(strip, CoordinateBasis::unity());
    LIBERAFX_CHECK(drawn.texture.width == 1024 && drawn.texture.rowsPerFrame == 3 && drawn.texture.height == 9);
    testPlaces(strip, 1e-4, [&](std::uint32_t vertex, std::uint32_t frame) { return Point{place(vertex, frame), {0, 0, -1}}; });
    // 2,731 frames of 3 rows are one row more than a texture has.
    strip.frames = 2731;
    strip.texels.assign(std::size_t{2731} * 2500 * 4, 0);
    auto bytes = std::vector<std::uint8_t>{};
    LIBERAFX_CHECK(animation::write(strip, bytes) == Result::InvalidArgument && bytes.empty());
}

void testFile(const std::vector<std::uint8_t>& bytes)
{
    auto model = Animation{};
    LIBERAFX_CHECK(animation::read(bytes.data(), bytes.size(), model) == Result::Ok);
    auto again = std::vector<std::uint8_t>{};
    LIBERAFX_CHECK(animation::write(model, again) == Result::Ok && again == bytes);
    // The reader of the other kinds does not take it.
    auto data = liberafx::bake::Data{};
    LIBERAFX_CHECK(liberafx::bake::read(bytes.data(), bytes.size(), data) == Result::InvalidBinary);

    const auto refused = [&model](const std::vector<std::uint8_t>& broken)
    {
        auto out = model;
        out.frameRate = 77;
        return animation::read(broken.data(), broken.size(), out) == Result::InvalidBinary && out.frameRate == 77 && out.texels == model.texels;
    };
    for (auto length = std::size_t{}; length < bytes.size(); length += length < 200 ? 1 : 97)
        LIBERAFX_CHECK(refused({bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(length)}));
    const auto with = [&bytes](std::size_t at, std::uint32_t value)
    {
        auto changed = bytes;
        std::memcpy(changed.data() + at, &value, 4);
        return changed;
    };
    const auto tail = liberafx::bake::kLbHeaderBytes + model.texels.size() * 2;
    LIBERAFX_CHECK(refused(with(8, 1)) && refused(with(12, 3)) && refused(with(16, 0)) && refused(with(24, 2)) && refused(with(36, 0)));
    for (const auto huge : {0u, 0xffffffffu, 0x10000000u})
        for (const auto at : {std::size_t{20}, std::size_t{32}, std::size_t{136}, tail + 4, tail + 8, tail + 12})
            if (huge != 0 || model.movement == Movement::Pieces || at != tail + 12) LIBERAFX_CHECK(refused(with(at, huge)));
    LIBERAFX_CHECK(refused(with(tail, 2)) && refused(with(tail, model.movement == Movement::Pieces ? 0 : 1)));
    LIBERAFX_CHECK(refused(with(bytes.size() - 4, static_cast<std::uint32_t>(model.vertices.size())))); // an index of no vertex
    LIBERAFX_CHECK(refused(with(tail + 16, 0x7fc00000u)) && refused(with(tail + 16, 0x42c80000u))); // not a number, outside the box
    // Any other byte: read or refused, never a crash, and what is read can be drawn.
    auto state = 1u;
    for (auto round = 0; round < 3000; ++round)
    {
        state = state * 1664525u + 1013904223u;
        auto changed = bytes;
        const auto at = round % 2 ? state % 144u : static_cast<std::uint32_t>(tail + state % (bytes.size() - tail));
        changed[at] = static_cast<std::uint8_t>(state >> 24u);
        auto out = Animation{};
        if (animation::read(changed.data(), changed.size(), out) == Result::Ok) Drawn(out, CoordinateBasis::godot());
    }
}

// The C interface: the editor reads a file, sees its frames, and makes the same file from the movement.
void testInterface(const std::vector<std::uint8_t>& bytes, const Animation& box)
{
    auto* read = static_cast<LiberaVertexAnimation*>(nullptr);
    LIBERAFX_CHECK(libera_vertex_animation_read(bytes.data(), bytes.size() - 1, &read) == LIBERA_INVALID_BINARY && !read);
    LIBERAFX_CHECK(libera_vertex_animation_read(bytes.data(), bytes.size(), &read) == LIBERA_OK);
    auto info = LiberaVertexAnimationInfo{};
    LIBERAFX_CHECK(libera_vertex_animation_info(read, &info) == LIBERA_OK && info.movement == LIBERA_VERTEX_ANIMATION_PIECES &&
        info.vertexCount == 192 && info.pieceCount == 8 && info.frameCount == 31 && info.textureWidth == 16 && info.textureHeight == 32);
    auto view = LiberaProceduralModelView{};
    LIBERAFX_CHECK(libera_vertex_animation_pose(read, 12, &view) == LIBERA_OK && view.vertexCount == 192 && view.indexCount == box.indices.size());
    for (auto vertex = 0u; vertex < view.vertexCount; ++vertex)
    {
        const auto* found = view.vertices[vertex].position;
        LIBERAFX_CHECK(distance(boxPoint(box, vertex, 12).position, {found[0], found[1], found[2]}) < 2e-4);
    }
    // What an engine behind the C interface draws with: Core's own texture in its axes, and the resting mesh in effect axes.
    const auto unreal = LiberaCoordinateBasis{2, 3, 1, 100};
    auto texture = LiberaVertexAnimationTexture{};
    auto wanted = animation::Texture{};
    LIBERAFX_CHECK(libera_vertex_animation_texture(read, &unreal, &texture, &view) == LIBERA_OK);
    LIBERAFX_CHECK(animation::makeTexture(box, CoordinateBasis::unreal(), wanted) == Result::Ok);
    LIBERAFX_CHECK(texture.width == wanted.width && texture.height == wanted.height && texture.rowsPerFrame == wanted.rowsPerFrame &&
        std::equal(wanted.texels.begin(), wanted.texels.end(), texture.texels) && std::equal(wanted.boxMin.begin(), wanted.boxMin.end(), texture.boxMin) &&
        std::equal(wanted.boxSize.begin(), wanted.boxSize.end(), texture.boxSize));
    const auto column = animation::columnOf(box, 100);
    LIBERAFX_CHECK(view.vertexCount == 192 && view.vertices[100].position[0] == box.vertices[100].position[0] && view.vertices[100].uv2[0] == column[0] &&
        view.vertices[100].uv2[1] == column[1] && view.boundsMin[1] == static_cast<float>(box.boxMin[1]));
    // An engine uploads what has another revision than 0, the one of "nothing yet".
    LIBERAFX_CHECK(view.vertexRevision != 0 && view.indexRevision != 0);
    const auto nowhere = LiberaCoordinateBasis{1, 1, 3, 1};
    LIBERAFX_CHECK(libera_vertex_animation_texture(read, &nowhere, &texture, &view) == LIBERA_INVALID_ARGUMENT);
    // A package's frames are shared, and the handle keeps them.
    auto shared = std::make_shared<const Animation>(box);
    auto* opened = animation::handleOf(shared);
    LIBERAFX_CHECK(shared.use_count() == 2);
    shared.reset();
    auto same = LiberaVertexAnimationInfo{};
    LIBERAFX_CHECK(libera_vertex_animation_info(opened, &same) == LIBERA_OK && std::memcmp(&same, &info, sizeof(info)) == 0);
    LIBERAFX_CHECK(libera_vertex_animation_pose(opened, 12, &view) == LIBERA_OK);
    LIBERAFX_CHECK(distance(boxPoint(box, 100, 12).position, {view.vertices[100].position[0], view.vertices[100].position[1], view.vertices[100].position[2]}) < 2e-4);
    libera_vertex_animation_release(opened);
    const std::uint8_t* written = nullptr;
    auto size = std::uint64_t{};
    LIBERAFX_CHECK(libera_vertex_animation_bytes(read, &written, &size) == LIBERA_OK && std::vector<std::uint8_t>(written, written + size) == bytes);

    auto poses = std::vector<float>{};
    for (auto frame = 0u; frame < box.frames; ++frame)
        for (auto piece = 0u; piece < 8; ++piece)
        {
            const auto pose = boxPose(piece, frame);
            for (const auto lane : pose.place) poses.push_back(static_cast<float>(lane));
            poses.push_back(static_cast<float>(pose.size));
            for (const auto lane : pose.rotation) poses.push_back(static_cast<float>(lane));
        }
    auto source = LiberaVertexAnimationSource{};
    source.vertices = box.vertices[0].position.data();
    source.indices = box.indices.data();
    source.pieceOf = box.pieceOf.data();
    source.pivots = box.pivots[0].data();
    source.poses = poses.data();
    source.movement = LIBERA_VERTEX_ANIMATION_PIECES;
    source.vertexCount = 192;
    source.indexCount = static_cast<std::uint32_t>(box.indices.size());
    source.pieceCount = 8;
    source.frameCount = box.frames;
    source.frameRate = 30;
    auto* made = static_cast<LiberaVertexAnimation*>(nullptr);
    LIBERAFX_CHECK(libera_vertex_animation_create(&source, &made) == LIBERA_OK);
    LIBERAFX_CHECK(libera_vertex_animation_pose(made, 12, &view) == LIBERA_OK);
    LIBERAFX_CHECK(distance(boxPoint(box, 100, 12).position, {view.vertices[100].position[0], view.vertices[100].position[1], view.vertices[100].position[2]}) < 2e-4);
    libera_vertex_animation_release(made);
    source.frameCount = 8192; // one row too many with the pivots, and refused before the poses are read
    LIBERAFX_CHECK(libera_vertex_animation_create(&source, &made) == LIBERA_INVALID_ARGUMENT && !made);
    source.frameCount = box.frames;
    source.pieceOf = nullptr;
    LIBERAFX_CHECK(libera_vertex_animation_create(&source, &made) == LIBERA_INVALID_ARGUMENT && !made);
    libera_vertex_animation_release(read);
}

auto load(const std::string& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
} // namespace vertex_animation_tests

int main(int argc, char** argv)
{
    using namespace vertex_animation_tests;
    LIBERAFX_CHECK(argc == 2);
    const auto flagBytes = load(std::string(argv[1]) + "/Flag.lfbk"), boxBytes = load(std::string(argv[1]) + "/BreakingBox.lfbk");
    auto flag = Animation{}, box = Animation{};
    LIBERAFX_CHECK(animation::read(flagBytes.data(), flagBytes.size(), flag) == Result::Ok);
    LIBERAFX_CHECK(animation::read(boxBytes.data(), boxBytes.size(), box) == Result::Ok);
    LIBERAFX_CHECK(flag.loop && flag.frames == 24 && flag.vertices.size() == 117 && !box.loop && box.frames == 31 && box.pivots.size() == 8);
    testPlaces(flag, 1e-4, [](std::uint32_t vertex, std::uint32_t frame) { return flagPoint(vertex, frame); });
    testPlaces(box, 2e-4, [&box](std::uint32_t vertex, std::uint32_t frame) { return boxPoint(box, vertex, frame); });
    testBox(flag);
    testBox(box);
    testBetweenFrames(flag, box);
    testFrames();
    testBuild(flag, box);
    testFastTurn();
    testRows();
    testFile(flagBytes);
    testFile(boxBytes);
    testInterface(boxBytes, box);
    std::puts("Vertex animation tests passed.");
    return 0;
}
