#include "liberafx/LbCpuRibbonQueue.h"
#include <initializer_list>
#include <limits>

namespace liberafx::topology {
namespace cpu_ribbon_queue_detail {

struct Span final {
    std::uintptr_t begin = 0;
    std::uintptr_t end = 0;
};

auto makeSpan(const void* data, std::size_t count, std::size_t size, Span& out) noexcept -> bool
{
    out = {};
    if (!count)
    {
        return true;
    }
    const auto maximum = (std::numeric_limits<std::uintptr_t>::max)();
    if (!data || count > maximum / size)
    {
        return false;
    }
    const auto begin = reinterpret_cast<std::uintptr_t>(data);
    const auto bytes = static_cast<std::uintptr_t>(count) * size;
    if (bytes > maximum - begin)
    {
        return false;
    }
    out = {begin, begin + bytes};
    return true;
}

auto overlaps(Span left, Span right) noexcept -> bool
{
    return left.begin != left.end && right.begin != right.end &&
        left.begin < right.end && right.begin < left.end;
}

auto validStorage(const CpuRibbonPacket& packet, const CpuRibbonQueueStorage& storage,
    const DrawCommand& draw) noexcept -> bool
{
    if ((packet.vertexCount &&
         reinterpret_cast<std::uintptr_t>(storage.vertices) % alignof(RenderVertex) != 0) ||
        (packet.indexCount &&
         reinterpret_cast<std::uintptr_t>(storage.indices) % alignof(std::uint32_t) != 0))
    {
        return false;
    }
    auto outputVertices = Span{};
    auto outputIndices = Span{};
    auto inputVertices = Span{};
    auto inputIndices = Span{};
    auto inputPaths = Span{};
    auto inputPacket = Span{};
    auto inputDraw = Span{};
    if (!makeSpan(storage.vertices, packet.vertexCount, sizeof(RenderVertex), outputVertices) ||
        !makeSpan(storage.indices, packet.indexCount, sizeof(std::uint32_t), outputIndices) ||
        !makeSpan(packet.vertices, packet.vertexCount, sizeof(LibraSpriteVertex), inputVertices) ||
        !makeSpan(packet.indices, packet.indexCount, sizeof(std::uint32_t), inputIndices) ||
        !makeSpan(packet.paths, packet.pathCount, sizeof(RibbonPath), inputPaths) ||
        !makeSpan(&packet, 1, sizeof(packet), inputPacket) ||
        !makeSpan(&draw, 1, sizeof(draw), inputDraw))
    {
        return false;
    }
    const auto inputs = {inputVertices, inputIndices, inputPaths, inputPacket, inputDraw};
    if (overlaps(outputVertices, outputIndices))
    {
        return false;
    }
    for (const auto& input : inputs)
    {
        if (overlaps(outputVertices, input) || overlaps(outputIndices, input))
        {
            return false;
        }
    }
    return true;
}

struct Submission final {
    const DrawCommand& draw;
    CpuRibbonQueueStorage storage;
    SubmitRenderBatch submit;
    void* context;
    RenderResult result = RenderResult::NotReady;
};

auto submitPacket(void* opaque, const CpuRibbonPacket& packet) noexcept -> Result
{
    auto& submission = *static_cast<Submission*>(opaque);
    auto& storage = submission.storage;
    if (packet.vertexCount > storage.vertexCapacity || packet.indexCount > storage.indexCapacity)
    {
        submission.result = RenderResult::CapacityExceeded;
        return Result::Ok;
    }
    if ((packet.vertexCount && (!packet.vertices || !storage.vertices)) ||
        (packet.indexCount && (!packet.indices || !storage.indices)))
    {
        submission.result = RenderResult::InvalidArgument;
        return Result::Ok;
    }
    if (packet.vertexCount > 1000000 || packet.indexCount > 3000000)
    {
        submission.result = RenderResult::InvalidArgument;
        return Result::Ok;
    }
    if (!validStorage(packet, storage, submission.draw))
    {
        submission.result = RenderResult::InvalidArgument;
        return Result::Ok;
    }
    for (auto index = std::size_t{}; index < packet.vertexCount; ++index)
    {
        const auto& input = packet.vertices[index];
        auto vertex = RenderVertex{};
        vertex.position[0] = input.x;
        vertex.position[1] = input.y;
        vertex.position[2] = input.z;
        vertex.uv[0] = input.u;
        vertex.uv[1] = input.v;
        vertex.color[0] = input.r;
        vertex.color[1] = input.g;
        vertex.color[2] = input.b;
        vertex.color[3] = input.a;
        storage.vertices[index] = vertex;
    }
    for (auto index = std::size_t{}; index < packet.indexCount; ++index)
    {
        storage.indices[index] = packet.indices[index];
    }
    auto command = submission.draw;
    command.primitive = Primitive::Triangles;
    command.geometry = {};
    command.vertices = storage.vertices;
    command.vertexCount = packet.vertexCount;
    command.indices = storage.indices;
    command.indexCount = packet.indexCount;
    auto queue = RenderQueue{};
    submission.result = queue.initialize(&command, 1);
    if (submission.result != RenderResult::Ok)
    {
        return Result::Ok;
    }
    submission.result = queue.begin();
    if (submission.result != RenderResult::Ok)
    {
        return Result::Ok;
    }
    if (packet.indexCount)
    {
        submission.result = queue.append(command);
        if (submission.result != RenderResult::Ok)
        {
            return Result::Ok;
        }
    }
    submission.result = queue.seal();
    if (submission.result == RenderResult::Ok)
    {
        submission.result = queue.submit(submission.submit, submission.context);
    }
    return Result::Ok;
}

template<typename Source>
auto submit(Source& source, const DrawCommand& draw, CpuRibbonQueueStorage storage,
    SubmitRenderBatch callback, void* context) noexcept -> CpuRibbonQueueResult
{
    if (!callback)
    {
        return {Result::InvalidArgument, RenderResult::InvalidArgument};
    }
    auto submission = Submission{draw, storage, callback, context};
    const auto result = source.visit(submitPacket, &submission);
    return {result, submission.result};
}
}

CpuRibbonQueueResult submitCpuRibbonQueue(CpuRibbonOwner& owner, const DrawCommand& draw,
    CpuRibbonQueueStorage storage, SubmitRenderBatch submit, void* context) noexcept
{
    return cpu_ribbon_queue_detail::submit(owner, draw, storage, submit, context);
}

CpuRibbonQueueResult submitCpuRibbonQueue(CpuRibbonLifetime& lifetime, const DrawCommand& draw,
    CpuRibbonQueueStorage storage, SubmitRenderBatch submit, void* context) noexcept
{
    return cpu_ribbon_queue_detail::submit(lifetime, draw, storage, submit, context);
}

CpuRibbonQueueResult submitCpuRibbonQueue(CpuRibbonAttachment& attachment, const DrawCommand& draw,
    CpuRibbonQueueStorage storage, SubmitRenderBatch submit, void* context) noexcept
{
    return cpu_ribbon_queue_detail::submit(attachment, draw, storage, submit, context);
}

}
