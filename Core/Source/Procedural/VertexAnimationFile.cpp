// The C entry points of a vertex animation (#351), for hosts without C++: the editor makes the file and shows its frames.
#include "liberafx/engine/Procedural/LbVertexAnimation.h"
#include "liberafx/renderer/VertexAnimation.h"
#include "../Math/LbFloatPolicy.h"
#include "../Gpu/LbLslCpp.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

struct LiberaVertexAnimation
{
    liberafx::vertex_animation::Animation animation;
    liberafx::vertex_animation::Texture texture; // in effect axes
    std::vector<std::uint8_t> bytes;
    std::vector<LiberaProceduralModelVertex> posed;
    std::uint64_t revision = 0;
};

namespace liberafx::vertex_animation_shader
{
using namespace liberafx::gpu_reference;
#include "LbVertexAnimationShader.generated.inl"
} // namespace liberafx::vertex_animation_shader

namespace liberafx::vertex_animation
{
namespace vertex_animation_file_detail
{
namespace shader = vertex_animation_shader;

auto finish(Animation&& animation, LiberaVertexAnimation** out) -> Result
{
    auto created = std::make_unique<LiberaVertexAnimation>();
    created->animation = std::move(animation);
    if (const auto result = makeTexture(created->animation, CoordinateBasis::unity(), created->texture); result != Result::Ok) return result;
    *out = created.release();
    return Result::Ok;
}

auto create(const LiberaVertexAnimationSource& source, LiberaVertexAnimation** out) -> Result
{
    const auto pieces = source.movement == LIBERA_VERTEX_ANIMATION_PIECES;
    if (source.movement > LIBERA_VERTEX_ANIMATION_PIECES || source.loop > 1 || source.reserved != 0 || !source.vertices || !source.indices ||
        source.vertexCount > kLbMaxVertices || source.indexCount > kLbMaxIndices || source.pieceCount > kLbMaxPieces ||
        source.frameCount > kLbMaxTextureRows) return Result::InvalidArgument;
    if (pieces ? !source.pieceOf || !source.pivots || !source.poses || source.positions || source.normals
               : !source.positions || !source.normals || source.pieceOf || source.pivots || source.poses || source.pieceCount != 0)
        return Result::InvalidArgument;
    // The rows of the texture bound the frames; checked before the frames are copied.
    const auto columns = std::uint64_t{pieces ? source.pieceCount * 2 : source.vertexCount};
    if ((columns + kLbTextureWidth - 1) / kLbTextureWidth * (std::uint64_t{source.frameCount} + (pieces ? 1 : 0)) > kLbMaxTextureRows)
        return Result::InvalidArgument;
    auto animation = Animation{};
    animation.movement = static_cast<Movement>(source.movement);
    animation.frames = source.frameCount;
    animation.frameRate = source.frameRate;
    animation.loop = source.loop != 0;
    std::copy_n(source.sourceHash, animation.sourceHash.size(), animation.sourceHash.begin());
    static_assert(sizeof(Vertex) == 12 * sizeof(float) && sizeof(Pose) == 8 * sizeof(float));
    animation.vertices.resize(source.vertexCount);
    if (source.vertexCount) std::memcpy(animation.vertices.data(), source.vertices, animation.vertices.size() * sizeof(Vertex));
    animation.indices.assign(source.indices, source.indices + source.indexCount);
    auto result = Result::Ok;
    if (pieces)
    {
        animation.pieceOf.assign(source.pieceOf, source.pieceOf + source.vertexCount);
        animation.pivots.resize(source.pieceCount);
        auto poses = std::vector<Pose>(std::size_t{source.pieceCount} * source.frameCount);
        if (source.pieceCount) std::memcpy(animation.pivots.data(), source.pivots, animation.pivots.size() * 3 * sizeof(float));
        if (!poses.empty()) std::memcpy(poses.data(), source.poses, poses.size() * sizeof(Pose));
        result = setPieces(animation, poses);
    }
    else
    {
        const auto count = std::size_t{source.vertexCount} * source.frameCount * 3;
        result = setVertices(animation, {source.positions, source.positions + count}, {source.normals, source.normals + count});
    }
    return result == Result::Ok ? finish(std::move(animation), out) : result;
}

auto texel(const Texture& texture, shader::float2 column, float frame, float part) -> shader::float4
{
    const auto at = shader::LiberaVertexAnimationTexel(column, frame, static_cast<float>(texture.rowsPerFrame), part);
    const auto* lanes = texture.texels.data() + (static_cast<std::size_t>(at.y) * texture.width + static_cast<std::size_t>(at.x)) * 4;
    return {lanes[0] / 65535.0f, lanes[1] / 65535.0f, lanes[2] / 65535.0f, lanes[3] / 65535.0f};
}

void pose(LiberaVertexAnimation& self, float frame)
{
    const auto& a = self.animation;
    const auto& t = self.texture;
    const auto low = shader::float3(t.boxMin[0], t.boxMin[1], t.boxMin[2]), size = shader::float3(t.boxSize[0], t.boxSize[1], t.boxSize[2]);
    const auto frames = static_cast<float>(a.frames);
    auto first = 0.0f, second = 0.0f, blend = 0.0f;
    shader::LiberaVertexAnimationFrames(frame, frames, a.loop, first, second, blend);
    self.posed.resize(a.vertices.size());
    for (auto index = std::size_t{}; index < a.vertices.size(); ++index)
    {
        const auto& rest = a.vertices[index];
        const auto uv = columnOf(a, static_cast<std::uint32_t>(index));
        const auto column = shader::float2(uv[0], uv[1]);
        auto position = shader::float3(rest.position[0], rest.position[1], rest.position[2]);
        auto normal = shader::float3(rest.normal[0], rest.normal[1], rest.normal[2]);
        if (a.movement == Movement::Vertices)
            shader::LiberaVertexAnimationVertex(texel(t, column, first, 0), texel(t, column, second, 0), blend, low, size, position, normal);
        else
            shader::LiberaVertexAnimationPiece(texel(t, column, first, 0), texel(t, column, first, 1), texel(t, column, second, 0),
                texel(t, column, second, 1), texel(t, column, frames, 0), blend, low, size, position, normal);
        self.posed[index] = {{position.x, position.y, position.z}, {normal.x, normal.y, normal.z}, {1, 0, 0, 1}, {rest.uv[0], rest.uv[1]},
            {uv[0], uv[1]}, {rest.color[0], rest.color[1], rest.color[2], rest.color[3]}};
    }
    ++self.revision;
}

template <typename Work>
auto guarded(Work&& work) -> LiberaResult
{
    try { return static_cast<LiberaResult>(work()); }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}
} // namespace vertex_animation_file_detail
} // namespace liberafx::vertex_animation

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_vertex_animation_create(const LiberaVertexAnimationSource* source, LiberaVertexAnimation** animation)
{
    if (!source || !animation) return LIBERA_INVALID_ARGUMENT;
    *animation = nullptr;
    return liberafx::vertex_animation::vertex_animation_file_detail::guarded(
        [&] { return liberafx::vertex_animation::vertex_animation_file_detail::create(*source, animation); });
}

LiberaResult LIBERA_INTEROP_CALL libera_vertex_animation_read(const uint8_t* bytes, uint64_t size, LiberaVertexAnimation** animation)
{
    if (!bytes || !animation) return LIBERA_INVALID_ARGUMENT;
    *animation = nullptr;
    return liberafx::vertex_animation::vertex_animation_file_detail::guarded([&]
    {
        auto read = liberafx::vertex_animation::Animation{};
        const auto result = liberafx::vertex_animation::read(bytes, static_cast<std::size_t>(size), read);
        return result == liberafx::Result::Ok ? liberafx::vertex_animation::vertex_animation_file_detail::finish(std::move(read), animation) : result;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_vertex_animation_info(const LiberaVertexAnimation* animation, LiberaVertexAnimationInfo* info)
{
    if (!animation || !info) return LIBERA_INVALID_ARGUMENT;
    const auto& a = animation->animation;
    *info = {};
    info->movement = static_cast<uint32_t>(a.movement);
    info->vertexCount = static_cast<uint32_t>(a.vertices.size());
    info->indexCount = static_cast<uint32_t>(a.indices.size());
    info->pieceCount = static_cast<uint32_t>(a.pivots.size());
    info->frameCount = a.frames;
    info->frameRate = a.frameRate;
    info->loop = a.loop ? 1u : 0u;
    info->textureWidth = animation->texture.width;
    info->textureHeight = animation->texture.height;
    for (auto axis = 0; axis < 3; ++axis)
    {
        info->boundsMin[axis] = animation->texture.boxMin[axis];
        info->boundsMax[axis] = static_cast<float>(a.boxMin[axis] + a.boxSize[axis]);
    }
    std::copy(a.sourceHash.begin(), a.sourceHash.end(), info->sourceHash);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_vertex_animation_bytes(LiberaVertexAnimation* animation, const uint8_t** bytes, uint64_t* size)
{
    if (!animation || !bytes || !size) return LIBERA_INVALID_ARGUMENT;
    return liberafx::vertex_animation::vertex_animation_file_detail::guarded([&]
    {
        if (animation->bytes.empty())
            if (const auto result = liberafx::vertex_animation::write(animation->animation, animation->bytes); result != liberafx::Result::Ok) return result;
        *bytes = animation->bytes.data();
        *size = animation->bytes.size();
        return liberafx::Result::Ok;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_vertex_animation_pose(LiberaVertexAnimation* animation, float frame, LiberaProceduralModelView* view)
{
    if (!animation || !view || !std::isfinite(frame)) return LIBERA_INVALID_ARGUMENT;
    return liberafx::vertex_animation::vertex_animation_file_detail::guarded([&]
    {
        liberafx::vertex_animation::vertex_animation_file_detail::pose(*animation, frame);
        *view = {};
        view->vertices = animation->posed.data();
        view->indices = animation->animation.indices.data();
        view->vertexCount = static_cast<uint32_t>(animation->posed.size());
        view->indexCount = static_cast<uint32_t>(animation->animation.indices.size());
        view->vertexRevision = animation->revision;
        for (auto axis = 0; axis < 3; ++axis)
        {
            view->boundsMin[axis] = animation->texture.boxMin[axis];
            view->boundsMax[axis] = animation->texture.boxMin[axis] + animation->texture.boxSize[axis];
        }
        return liberafx::Result::Ok;
    });
}

void LIBERA_INTEROP_CALL libera_vertex_animation_release(LiberaVertexAnimation* animation) { delete animation; }

}
