#include "liberafx/internal/LbCpuRibbonEngineSessionInternal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <new>
#include <utility>

namespace liberafx::topology::internal {
namespace cpu_ribbon_engine_session_detail {

struct Span final {
    std::uintptr_t begin = 0, end = 0;
};

auto span(const void* pointer, std::size_t count, std::size_t element,
    std::size_t alignment, Span& output) noexcept -> bool
{
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    const auto maximum = (std::numeric_limits<std::uintptr_t>::max)();
    if (!pointer || begin % alignment || count > maximum / element ||
        count * element > maximum - begin)
    {
        return false;
    }
    output = {begin, begin + count * element};
    return true;
}

auto disjoint(const Span* spans, std::size_t count) noexcept -> bool
{
    for (auto first = std::size_t{}; first < count; ++first)
    {
        for (auto second = first + 1; second < count; ++second)
        {
            if (spans[first].begin < spans[second].end && spans[second].begin < spans[first].end)
            {
                return false;
            }
        }
    }
    return true;
}

struct Copy final {
    RenderVertex* vertices = nullptr;
    std::size_t vertexCapacity = 0, vertexCount = 0;
    std::uint32_t* indices = nullptr;
    std::size_t indexCapacity = 0, indexCount = 0;
    CpuRibbonCpuStamp stamp{};
};

auto copy(void* context, const CpuRibbonCpuStamp& stamp, RenderBatch batch) noexcept -> bool
{
    auto& output = *static_cast<Copy*>(context);
    if (!stamp.copySerial || batch.count > 1 || (batch.count && !batch.commands))
    {
        return false;
    }
    if (!batch.count)
    {
        output.stamp = stamp;
        return true;
    }
    const auto& command = batch.commands[0];
    if (!stamp.epoch || !stamp.geometryRevision ||
        command.primitive != Primitive::Triangles || !command.vertexCount || !command.indexCount ||
        command.vertexCount > output.vertexCapacity || command.indexCount > output.indexCapacity ||
        !command.vertices || !command.indices || command.indexCount % 3)
    {
        return false;
    }
    for (auto index = std::size_t{}; index < command.vertexCount; ++index)
    {
        const auto& vertex = command.vertices[index];
        for (auto value : vertex.position)
        {
            if (!std::isfinite(value))
            {
                return false;
            }
        }
        for (auto value : vertex.uv)
        {
            if (!std::isfinite(value))
            {
                return false;
            }
        }
        for (auto value : vertex.color)
        {
            if (!std::isfinite(value) || value < 0 || value > 1)
            {
                return false;
            }
        }
    }
    for (auto index = std::size_t{}; index < command.indexCount; ++index)
    {
        if (command.indices[index] >= command.vertexCount)
        {
            return false;
        }
    }
    std::copy_n(command.vertices, command.vertexCount, output.vertices);
    std::copy_n(command.indices, command.indexCount, output.indices);
    output.vertexCount = command.vertexCount;
    output.indexCount = command.indexCount;
    output.stamp = stamp;
    return true;
}

auto validDraw(const DrawCommand& draw) noexcept -> bool
{
    const auto identity = DrawCommand{};
    if (!draw.material.value || draw.texture.value || draw.geometry.value ||
        draw.vertices || draw.vertexCount || draw.indices || draw.indexCount ||
        draw.blend != BlendMode::Alpha || !draw.depthTest || draw.depthWrite || draw.sortKey)
    {
        return false;
    }
    for (auto index = std::size_t{}; index < 12; ++index)
    {
        if (draw.transform[index] != identity.transform[index])
        {
            return false;
        }
    }
    for (auto tint : draw.tint)
    {
        if (tint != 1)
        {
            return false;
        }
    }
    return true;
}
}

CpuRibbonEngineSession::CpuRibbonEngineSession(std::shared_ptr<CpuRibbonCpuConsumer> consumer,
    CpuRibbonPackageDescriptor descriptor, std::size_t vertexCapacity,
    std::size_t indexCapacity) noexcept
    : consumer_(std::move(consumer)), descriptor_(std::move(descriptor)),
      vertexCapacity_(vertexCapacity), indexCapacity_(indexCapacity)
{
}

CpuRibbonEngineSession::~CpuRibbonEngineSession() = default;

auto CpuRibbonEngineSession::create(const std::uint8_t* bytes, std::size_t byteCount,
    const char* engine, const char* bindingFormat, const std::uint8_t projectId[16],
    const CoordinateBasis& basis, std::unique_ptr<CpuRibbonEngineSession>& out,
    bool diagnostic) noexcept -> Result
{
    if (out)
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto package = SpawnablePackage{};
        auto descriptor = CpuRibbonPackageDescriptor{};
        auto result = diagnostic
            ? loadCpuRibbonEngineDiagnosticPackage(bytes, byteCount, engine, bindingFormat,
                projectId, package, descriptor)
            : loadCpuRibbonEngineMaterialPackage(bytes, byteCount, engine, bindingFormat,
                projectId, package, descriptor);
        if (result != Result::Ok)
        {
            return result;
        }
        const auto profiled = !descriptor.profileKeys.empty();
        const auto vertexCapacity = profiled ? std::size_t{10240} : std::size_t{1024};
        const auto indexCapacity = profiled ? std::size_t{30720} : std::size_t{3072};
        const auto limits = CpuRibbonLimits{1024, 256, 256, 8, 256, 512, 256,
            vertexCapacity, indexCapacity, profiled ? cpuRibbonProfileMaxKeys : 0,
            profiled ? std::size_t{512} : 0};
        auto options = SpawnableHostOptions{};
        options.cpuTopologyJournal = true;
        options.cpuTopologyJournalCapacityPerSystem = 1024;
        options.cpuTopologyRequireCoordinator = true;
        options.cpuTopologyMaxStreamsPerEpoch = 1;
        auto consumer = std::shared_ptr<CpuRibbonCpuConsumer>{};
        result = CpuRibbonCpuConsumer::createWithCoordinateBasis(std::move(package), options, basis,
            descriptor.relation, limits, 1, vertexCapacity, indexCapacity, consumer);
        if (result != Result::Ok)
        {
            return result;
        }
        if (descriptor.trailEnabled)
        {
            result = consumer->configureTrail(descriptor.trailMaxParticles,
                descriptor.trailMaxPoints, descriptor.trailMinDistance);
            if (result != Result::Ok)
            {
                return result;
            }
        }
        out.reset(new CpuRibbonEngineSession(std::move(consumer), std::move(descriptor),
            vertexCapacity, indexCapacity));
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
    catch (...)
    {
        return Result::NotReady;
    }
}

auto CpuRibbonEngineSession::advanceCopy(std::size_t slot, double at, double delta,
    const DrawCommand& draw, RenderVertex* vertices, std::size_t vertexCapacity,
    std::uint32_t* indices, std::size_t indexCapacity,
    std::size_t& vertexCount, std::size_t& indexCount, CpuRibbonCpuStamp& stamp) noexcept -> Result
{
    auto spans = std::array<cpu_ribbon_engine_session_detail::Span, 7>{};
    using cpu_ribbon_engine_session_detail::span;
    if (!span(vertices, vertexCapacity_, sizeof(*vertices), alignof(RenderVertex), spans[0]) ||
        !span(indices, indexCapacity_, sizeof(*indices), alignof(std::uint32_t), spans[1]) ||
        !span(&vertexCount, 1, sizeof(vertexCount), alignof(std::size_t), spans[2]) ||
        !span(&indexCount, 1, sizeof(indexCount), alignof(std::size_t), spans[3]) ||
        !span(&stamp, 1, sizeof(stamp), alignof(CpuRibbonCpuStamp), spans[4]) ||
        !span(&draw, 1, sizeof(draw), alignof(DrawCommand), spans[5]) ||
        !span(this, 1, sizeof(*this), alignof(CpuRibbonEngineSession), spans[6]) ||
        !cpu_ribbon_engine_session_detail::disjoint(spans.data(), spans.size()))
    {
        return Result::InvalidArgument;
    }
    vertexCount = 0;
    indexCount = 0;
    stamp = {};
    if (!consumer_ || closed_ || failed_)
    {
        return Result::NotReady;
    }
    if (slot >= 2 || !vertices || !indices || vertexCapacity < vertexCapacity_ ||
        indexCapacity < indexCapacity_ || !cpu_ribbon_engine_session_detail::validDraw(draw))
    {
        return Result::InvalidArgument;
    }
    auto ticket = std::uint64_t{};
    auto result = consumer_->reserveDetachedCopy(slot, ticket);
    if (result != Result::Ok)
    {
        return result;
    }
    result = consumer_->advanceReserved(ticket, at, delta, {});
    if (result == Result::Ok)
    {
        auto output = cpu_ribbon_engine_session_detail::Copy{
            vertices, vertexCapacity, 0, indices, indexCapacity, 0, {}};
        const auto plane = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
        const auto profile = RibbonProfile{descriptor_.profileKeys.data(), descriptor_.profileKeys.size()};
        result = descriptor_.profileKeys.empty()
            ? consumer_->prepareFrame(ticket, descriptor_.systemId.data(), descriptor_.widthScale,
                plane, descriptor_.mode, draw, cpu_ribbon_engine_session_detail::copy, &output)
            : descriptor_.waveEnabled
                ? consumer_->prepareFrame(ticket, descriptor_.systemId.data(), descriptor_.widthScale,
                    plane, descriptor_.mode, profile, cpuRibbonProfileSampling, descriptor_.wave, draw,
                    cpu_ribbon_engine_session_detail::copy, &output)
                : consumer_->prepareFrame(ticket, descriptor_.systemId.data(), descriptor_.widthScale,
                    plane, descriptor_.mode, profile, cpuRibbonProfileSampling, draw,
                    cpu_ribbon_engine_session_detail::copy, &output);
        if (result == Result::Ok)
        {
            result = consumer_->publishDetachedCopy(ticket);
        }
        if (result == Result::Ok)
        {
            vertexCount = output.vertexCount;
            indexCount = output.indexCount;
            stamp = output.stamp;
            return Result::Ok;
        }
    }
    // The host may already have advanced. Suppress stale output and do not
    // retry the operation; teardown is separate from engine retirement.
    failed_ = true;
    (void)consumer_->closeFrameAdmission();
    return result;
}

auto CpuRibbonEngineSession::peekHostEvent(SpawnableHostEvent& event,
    std::uint64_t& serial, bool& available) noexcept -> Result
{
    return consumer_ && !closed_ ? consumer_->peekHostEvent(event, serial, available) : Result::NotReady;
}

auto CpuRibbonEngineSession::acknowledgeHostEvent(std::uint64_t serial) noexcept -> Result
{
    return consumer_ && !closed_ ? consumer_->acknowledgeHostEvent(serial) : Result::NotReady;
}

auto CpuRibbonEngineSession::peekGameIoEvent(NamedIoEvent& event,
    std::uint64_t& serial, bool& available) noexcept -> Result
{
    return consumer_ && !closed_ ? consumer_->peekGameIoEvent(event, serial, available) : Result::NotReady;
}

auto CpuRibbonEngineSession::acknowledgeGameIoEvent(std::uint64_t serial) noexcept -> Result
{
    return consumer_ && !closed_ ? consumer_->acknowledgeGameIoEvent(serial) : Result::NotReady;
}

auto CpuRibbonEngineSession::close(Result& shutdownResult) noexcept -> Result
{
    shutdownResult = Result::NotReady;
    if (!consumer_ || closed_)
    {
        return Result::NotReady;
    }
    const auto status = consumer_->closeFrameAdmission();
    if (status != Result::Ok && !(failed_ && status == Result::NotReady))
    {
        return status;
    }
    const auto result = consumer_->discardDetachedForTeardown(shutdownResult);
    if (result == Result::Ok)
    {
        closed_ = true;
        consumer_.reset();
    }
    return result;
}

}
