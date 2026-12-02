#include "liberafx/LbCpuRibbonOwner.h"
#include "liberafx/LbCpuTopologyAttributes.h"
#include "liberafx/LbCpuRibbonQueue.h"
#include "../Core/LbCpuRibbonCapacityInternal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>

namespace {
using namespace liberafx;
using namespace liberafx::topology;

struct FakeSource final : CpuRibbonSource {
    NodeRef identity{};
    std::vector<CpuParticleLifecycleEvent> journal;
    std::vector<Node> nodes;
    std::vector<CpuParticleSnapshot> particles;
    Result failure = Result::Ok;
    Result captureFailure = Result::Ok;
    Result readFailure = Result::Ok;
    bool overrideInspection = false;
    std::size_t inspectedEvents = 0, inspectedNodes = 0;
    std::uint64_t currentEpoch = 1, capturedEpoch = 0, pending = 0, sequence = 0;
    std::size_t captures = 0, aborts = 0, timeReads = 0;
    double effectTime = 0;
    bool retired = false, failCommit = false;
    CpuRibbonOwner* reenterOwner = nullptr;
    Result reenterResult = Result::Ok;

    NodeRef domain() const noexcept override { return identity; }
    Result validateLifetime() noexcept override
    {
        if (failure != Result::Ok)
        {
            return failure;
        }
        return retired ? Result::InvalidHandle : pending ? Result::Busy : Result::Ok;
    }
    Result inspect(std::size_t& pendingEvents, std::size_t& liveNodes) noexcept override
    {
        pendingEvents = liveNodes = 0;
        if (failure != Result::Ok)
        {
            return failure;
        }
        if (retired)
        {
            return Result::InvalidHandle;
        }
        if (pending)
        {
            return Result::Busy;
        }
        if (capturedEpoch == currentEpoch)
        {
            return Result::InvalidArgument;
        }
        pendingEvents = overrideInspection ? inspectedEvents : journal.size();
        liveNodes = overrideInspection ? inspectedNodes : nodes.size();
        return Result::Ok;
    }
    Result capture(CpuParticleLifecycleEvent* outEvents, std::size_t eventCapacity,
        std::size_t& eventCount, Node* outNodes, std::size_t nodeCapacity,
        std::size_t& nodeCount, std::uint64_t& epoch, std::uint64_t& token) noexcept override
    {
        eventCount = nodeCount = 0;
        epoch = token = 0;
        if (captureFailure != Result::Ok)
        {
            return captureFailure;
        }
        if (failure != Result::Ok)
        {
            return failure;
        }
        if (retired)
        {
            return Result::InvalidHandle;
        }
        if (pending)
        {
            return Result::Busy;
        }
        if (capturedEpoch == currentEpoch)
        {
            return Result::InvalidArgument;
        }
        if (eventCapacity < journal.size() || nodeCapacity < nodes.size())
        {
            return Result::InsufficientWork;
        }
        std::copy(journal.begin(), journal.end(), outEvents);
        std::copy(nodes.begin(), nodes.end(), outNodes);
        eventCount = journal.size();
        nodeCount = nodes.size();
        epoch = currentEpoch;
        token = pending = ++sequence;
        ++captures;
        if (reenterOwner)
        {
            reenterResult = reenterOwner->maintain();
        }
        return Result::Ok;
    }
    Result readParticles(CpuParticleSnapshot* out, std::size_t capacity,
        std::size_t expected) noexcept override
    {
        if (readFailure != Result::Ok)
        {
            return readFailure;
        }
        if (failure != Result::Ok)
        {
            return failure;
        }
        if (retired)
        {
            return Result::InvalidHandle;
        }
        if (expected != particles.size())
        {
            return Result::InvalidHandle;
        }
        if (capacity < expected)
        {
            return Result::InsufficientWork;
        }
        std::copy(particles.begin(), particles.end(), out);
        return Result::Ok;
    }
    Result readEffectTime(double& out) noexcept override
    {
        ++timeReads;
        if (failure != Result::Ok)
        {
            return failure;
        }
        if (!pending)
        {
            return Result::InvalidHandle;
        }
        out = effectTime;
        return Result::Ok;
    }
    Result commit(std::uint64_t token) noexcept override
    {
        if (failure != Result::Ok)
        {
            return failure;
        }
        if (!pending || token != pending)
        {
            return Result::InvalidHandle;
        }
        if (failCommit)
        {
            return Result::NotReady;
        }
        pending = 0;
        capturedEpoch = currentEpoch;
        journal.clear();
        return Result::Ok;
    }
    Result abort(std::uint64_t token) noexcept override
    {
        if (!pending || token != pending)
        {
            return Result::InvalidHandle;
        }
        pending = 0;
        ++aborts;
        failure = Result::NotReady;
        return Result::Ok;
    }
    Result validate(std::uint64_t epoch) noexcept override
    {
        if (failure != Result::Ok)
        {
            return failure;
        }
        if (retired)
        {
            return Result::InvalidHandle;
        }
        if (pending)
        {
            return Result::Busy;
        }
        return epoch == currentEpoch && capturedEpoch == currentEpoch ? Result::Ok : Result::NotReady;
    }
    void birth(std::uint64_t id, double position)
    {
        auto value = CpuParticleLifecycleEvent{};
        value.kind = CpuParticleLifecycleKind::Birth;
        value.particleId = id;
        value.position[0] = position;
        journal.push_back(value);
    }
    void death(std::uint64_t id)
    {
        auto value = CpuParticleLifecycleEvent{};
        value.kind = CpuParticleLifecycleKind::Death;
        value.particleId = id;
        journal.push_back(value);
    }
    void live(std::uint64_t id, double position, double width, double red)
    {
        auto node = Node{};
        node.ref = identity;
        node.ref.particle = id;
        node.order = static_cast<std::int64_t>(id);
        node.position[0] = position;
        nodes.push_back(node);
        auto particle = CpuParticleSnapshot{};
        particle.id = id;
        particle.position[0] = position;
        particle.size[0] = width;
        particle.color[0] = red;
        particles.insert(particles.begin(), particle);
    }
};

struct Seen final {
    std::size_t calls = 0, paths = 0, vertices = 0, indices = 0;
    float firstX = 0, lastX = 0, firstRed = 0;
    std::array<double, 3> widths{};
    std::array<std::array<double, 3>, 3> centers{};
    std::uint64_t epoch = 0, revision = 0;
    double effectTime = 0;
    RibbonMode mode = RibbonMode::Single;
};

Result record(void* context, const CpuRibbonPacket& packet) noexcept
{
    auto& seen = *static_cast<Seen*>(context);
    ++seen.calls;
    seen.paths = packet.pathCount;
    seen.vertices = packet.vertexCount;
    seen.indices = packet.indexCount;
    seen.epoch = packet.epoch;
    seen.revision = packet.geometryRevision;
    seen.effectTime = packet.effectTime;
    seen.mode = packet.mode;
    if (packet.vertexCount)
    {
        seen.firstX = packet.vertices[0].x;
        seen.lastX = packet.vertices[packet.vertexCount - 1].x;
        seen.firstRed = packet.vertices[0].r;
        for (auto index = std::size_t{}; index < seen.widths.size() && index * 2 + 1 < packet.vertexCount; ++index)
        {
            const auto& left = packet.vertices[index * 2];
            const auto& right = packet.vertices[index * 2 + 1];
            const auto dx = static_cast<double>(right.x) - left.x;
            const auto dy = static_cast<double>(right.y) - left.y;
            const auto dz = static_cast<double>(right.z) - left.z;
            seen.widths[index] = std::sqrt(dx * dx + dy * dy + dz * dz);
            seen.centers[index] = {
                (static_cast<double>(right.x) + left.x) / 2,
                (static_cast<double>(right.y) + left.y) / 2,
                (static_cast<double>(right.z) + left.z) / 2};
        }
    }
    return Result::Ok;
}

Result reentrant(void* context, const CpuRibbonPacket&) noexcept
{
    auto& owner = *static_cast<CpuRibbonOwner*>(context);
    auto plane = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    return owner.update(1, plane) == Result::Busy && owner.maintain() == Result::Busy &&
        owner.grow({}) == Result::Busy &&
        owner.retire() == Result::Busy
        ? Result::Ok : Result::InvalidArgument;
}

struct BatchSeen final {
    std::size_t calls = 0, commands = 0, vertices = 0, indices = 0;
    float firstRed = 0;
    bool accept = true, validIndices = true, usesSecondStrip = false;
};

struct CopiedBatch final {
    CpuRibbonOwner* owner = nullptr;
    std::array<RenderVertex, 16> vertices{};
    std::array<std::uint32_t, 48> indices{};
    std::size_t calls = 0, vertexCount = 0, indexCount = 0;
    bool reentryBlocked = false;
};

auto copyBatch(void* context, RenderBatch batch) noexcept -> bool
{
    auto& seen = *static_cast<CopiedBatch*>(context);
    if (batch.count != 1 || batch.commands[0].vertexCount > seen.vertices.size() ||
        batch.commands[0].indexCount > seen.indices.size())
    {
        return false;
    }
    ++seen.calls;
    const auto& draw = batch.commands[0];
    seen.vertexCount = draw.vertexCount;
    seen.indexCount = draw.indexCount;
    std::copy_n(draw.vertices, seen.vertexCount, seen.vertices.data());
    std::copy_n(draw.indices, seen.indexCount, seen.indices.data());
    seen.reentryBlocked = seen.owner->retire() == Result::Busy;
    return true;
}

auto recordBatch(void* context, RenderBatch batch) noexcept -> bool
{
    auto& seen = *static_cast<BatchSeen*>(context);
    ++seen.calls;
    seen.commands = batch.count;
    if (batch.count)
    {
        const auto& draw = batch.commands[0];
        seen.vertices = draw.vertexCount;
        seen.indices = draw.indexCount;
        seen.firstRed = draw.vertices[0].color[0];
        seen.validIndices = true;
        seen.usesSecondStrip = false;
        for (auto index = std::size_t{}; index < draw.indexCount; ++index)
        {
            if (draw.indices[index] >= draw.vertexCount)
            {
                seen.validIndices = false;
            }
            if (draw.indices[index] >= draw.vertexCount / 2)
            {
                seen.usesSecondStrip = true;
            }
        }
    }
    return seen.accept;
}

auto limits() -> CpuRibbonLimits { return {16, 8, 8, 2, 8, 16, 8, 32, 96}; }
auto options() -> LibraFlexiblePlaneOptions { return {0, 0, 0, 1, 0, 0, 0, 0, 1}; }
auto identity(bool child) -> NodeRef
{
    auto domain = NodeRef{};
    domain.scope = 12;
    domain.generation = 1;
    domain.system[0] = 9;
    if (child)
    {
        domain.owner[0] = 4;
        domain.instance = 15;
    }
    return domain;
}

struct CrossSeen final {
    std::uint64_t epoch = 0, revision = 0;
    double effectTime = 0, widthScale = 1;
    bool valid = false;
    std::array<LibraSpriteVertex, 12> vertices{};
    std::array<std::uint32_t, 24> indices{};
};

Result recordCross(void* context, const CpuRibbonPacket& packet) noexcept
{
    auto& seen = *static_cast<CrossSeen*>(context);
    seen.epoch = packet.epoch;
    seen.revision = packet.geometryRevision;
    seen.effectTime = packet.effectTime;
    if (packet.mode != RibbonMode::Cross || packet.pathCount != 1 ||
        packet.vertexCount != 12 || packet.indexCount != 24 ||
        packet.paths[0].vertexOffset != 0 || packet.paths[0].vertexCount != 12 ||
        packet.paths[0].indexOffset != 0 || packet.paths[0].indexCount != 24)
    {
        return Result::InvalidBinary;
    }
    for (auto point = std::size_t{}; point < 3; ++point)
    {
        const auto& left = packet.vertices[point * 2];
        const auto& right = packet.vertices[point * 2 + 1];
        const auto& crossLeft = packet.vertices[6 + point * 2];
        const auto& crossRight = packet.vertices[6 + point * 2 + 1];
        const auto dx = static_cast<double>(right.x) - left.x;
        const auto dy = static_cast<double>(right.y) - left.y;
        const auto dz = static_cast<double>(right.z) - left.z;
        const auto crossDx = static_cast<double>(crossRight.x) - crossLeft.x;
        const auto crossDy = static_cast<double>(crossRight.y) - crossLeft.y;
        const auto crossDz = static_cast<double>(crossRight.z) - crossLeft.z;
        const auto width = static_cast<double>(point + 1) * seen.widthScale;
        if (std::abs(dx * crossDx + dy * crossDy + dz * crossDz) > 1e-5 ||
            std::abs(dx * dx + dy * dy + dz * dz - width * width) > 1e-5 ||
            std::abs(crossDx * crossDx + crossDy * crossDy + crossDz * crossDz - width * width) > 1e-5 ||
            std::abs((left.x + right.x) - (crossLeft.x + crossRight.x)) > 1e-5 ||
            std::abs((left.y + right.y) - (crossLeft.y + crossRight.y)) > 1e-5 ||
            std::abs((left.z + right.z) - (crossLeft.z + crossRight.z)) > 1e-5 ||
            left.u != crossLeft.u || left.v != crossLeft.v ||
            right.u != crossRight.u || right.v != crossRight.v ||
            left.r != crossLeft.r || left.g != crossLeft.g || left.b != crossLeft.b || left.a != crossLeft.a ||
            right.r != crossRight.r || right.g != crossRight.g || right.b != crossRight.b || right.a != crossRight.a)
        {
            return Result::InvalidBinary;
        }
    }
    for (auto index = std::size_t{}; index < 12; ++index)
    {
        if (packet.indices[index] >= 6 || packet.indices[index + 12] != packet.indices[index] + 6)
        {
            return Result::InvalidBinary;
        }
    }
    std::copy_n(packet.vertices, seen.vertices.size(), seen.vertices.begin());
    std::copy_n(packet.indices, seen.indices.size(), seen.indices.begin());
    seen.valid = true;
    return Result::Ok;
}

void lifetime(bool child)
{
    auto source = FakeSource{};
    source.identity = identity(child);
    source.effectTime = 1.25;
    for (auto id = 1u; id <= 3; ++id)
    {
        source.birth(id, id - 1);
        source.live(id, id - 1, id, static_cast<double>(id) / 10);
    }
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, limits(), owner) == Result::Ok);
    auto badOptions = options();
    badOptions.uvMode = 2;
    assert(owner->update(-1, options()) == Result::InvalidArgument);
    assert(owner->update((std::numeric_limits<double>::quiet_NaN)(), options()) == Result::NonFinite);
    assert(owner->update(1, badOptions) == Result::InvalidArgument);
    assert(source.captures == 0 && source.aborts == 0);
    assert(owner->update(1, options()) == Result::Ok && source.captures == 1);
    assert(owner->visit(reentrant, owner.get()) == Result::Ok);
    auto renderVertices = std::array<RenderVertex, 16>{};
    auto renderIndices = std::array<std::uint32_t, 48>{};
    auto renderStorage = CpuRibbonQueueStorage{renderVertices.data(), renderVertices.size(),
        renderIndices.data(), renderIndices.size()};
    auto draw = DrawCommand{};
    draw.material.value = 42;
    auto batch = BatchSeen{};
    auto submitted = submitCpuRibbonQueue(*owner, draw, renderStorage, recordBatch, &batch);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::Ok &&
        batch.calls == 1 && batch.commands == 1 && batch.vertices == 6 &&
        batch.indices == 12 && batch.firstRed == 0.1f);
    auto copied = CopiedBatch{};
    copied.owner = owner.get();
    submitted = submitCpuRibbonQueue(*owner, draw, renderStorage, copyBatch, &copied);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::Ok &&
        copied.calls == 1 && copied.vertexCount == 6 && copied.indexCount == 12 &&
        copied.reentryBlocked && copied.vertices[0].color[0] == 0.1f);
    const auto copiedFirstX = copied.vertices[0].position[0];
    const auto copiedFirstIndex = copied.indices[0];
    auto overlapStorage = renderStorage;
    overlapStorage.indices = reinterpret_cast<std::uint32_t*>(renderVertices.data());
    renderVertices[0].position[0] = 123;
    submitted = submitCpuRibbonQueue(*owner, draw, overlapStorage, recordBatch, &batch);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::InvalidArgument &&
        batch.calls == 1 && renderVertices[0].position[0] == 123);
    auto misalignedStorage = renderStorage;
    misalignedStorage.vertices = reinterpret_cast<RenderVertex*>(
        reinterpret_cast<unsigned char*>(renderVertices.data()) + 1);
    submitted = submitCpuRibbonQueue(*owner, draw, misalignedStorage, recordBatch, &batch);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::InvalidArgument &&
        batch.calls == 1 && renderVertices[0].position[0] == 123);
    auto shortStorage = renderStorage;
    shortStorage.indexCapacity = 1;
    submitted = submitCpuRibbonQueue(*owner, draw, shortStorage, recordBatch, &batch);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::CapacityExceeded && batch.calls == 1);
    batch.accept = false;
    submitted = submitCpuRibbonQueue(*owner, draw, renderStorage, recordBatch, &batch);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::Rejected && batch.calls == 2);
    batch.accept = true;
    auto invalidDraw = draw;
    invalidDraw.material.value = 0;
    submitted = submitCpuRibbonQueue(*owner, invalidDraw, renderStorage, recordBatch, &batch);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::InvalidArgument && batch.calls == 2);
    auto first = Seen{};
    auto second = Seen{};
    assert(owner->visit(record, &first) == Result::Ok && owner->visit(record, &second) == Result::Ok);
    assert(first.calls == 1 && second.calls == 1 && first.epoch == second.epoch &&
        first.paths == 1 && first.vertices == 6 && first.indices == 12 &&
        first.firstX == 0 && first.lastX == 2 && first.firstRed == 0.1f &&
        first.widths[0] == 1 && first.widths[1] == 2 && first.widths[2] == 3 &&
        first.widths == second.widths && first.revision && first.revision == second.revision &&
        first.effectTime == 1.25 && second.effectTime == 1.25 && source.timeReads == 1);
    assert(owner->update(1, options()) == Result::Ok && source.captures == 1);
    source.effectTime = 99; // A cached epoch must keep its capture-boundary clock.
    assert(owner->update(2, options()) == Result::Ok && source.captures == 1 && source.timeReads == 1);
    auto wider = Seen{};
    assert(owner->visit(record, &wider) == Result::Ok &&
        wider.epoch == first.epoch && wider.revision > first.revision &&
        wider.effectTime == first.effectTime && wider.centers == first.centers &&
        wider.widths[0] == 2 && wider.widths[1] == 4 && wider.widths[2] == 6);
    assert(owner->update(1, badOptions) == Result::InvalidArgument);
    assert(owner->visit(record, &second) == Result::InvalidArgument && second.calls == 1);
    assert(owner->update((std::numeric_limits<double>::max)(), options()) == Result::ArithmeticOverflow &&
        owner->visit(record, &second) == Result::ArithmeticOverflow && second.calls == 1 &&
        owner->update((std::numeric_limits<double>::max)(), options()) == Result::ArithmeticOverflow &&
        source.captures == 1);
    assert(owner->update(1, options()) == Result::Ok && source.captures == 1 &&
        owner->visit(record, &second) == Result::Ok && second.calls == 2 &&
        second.revision > wider.revision && second.centers == first.centers && second.widths == first.widths);
    auto otherPlane = options();
    otherPlane.repeatLength = 2;
    const auto previousRevision = second.revision;
    assert(owner->update(1, otherPlane) == Result::Ok && source.captures == 1 &&
        owner->visit(record, &second) == Result::Ok && second.calls == 3 &&
        second.revision > previousRevision && second.centers == first.centers);
    auto duplicate = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, limits(), duplicate) == Result::Ok &&
        duplicate->update(1, options()) == Result::InvalidArgument);

    ++source.currentEpoch;
    source.death(2);
    source.birth(4, 3);
    source.death(4);
    source.birth(5, 4);
    source.birth(6, 5);
    source.nodes.clear();
    source.particles.clear();
    source.live(1, 0, 1, 0.1);
    source.live(3, 2, 3, 0.3);
    source.live(5, 8, 5, 0.5);
    source.live(6, 9, 6, 0.6);
    assert(owner->visit(record, &first) == Result::NotReady && first.calls == 1);
    assert(owner->update(1, options()) == Result::Ok && source.captures == 2);
    assert(owner->visit(record, &first) == Result::Ok && first.paths == 1 && first.vertices == 4 &&
        first.effectTime == 99 && source.timeReads == 2 &&
        first.indices == 6 && first.firstX == 8 && first.lastX == 9 && first.firstRed == 0.5f);
    source.retired = true;
    assert(owner->visit(record, &first) == Result::InvalidHandle && first.calls == 2);
    assert(owner->visit(record, &first) == Result::InvalidHandle && first.calls == 2);
    submitted = submitCpuRibbonQueue(*owner, draw, renderStorage, recordBatch, &batch);
    assert(submitted.owner == Result::InvalidHandle && batch.calls == 2);
    // Retirement blocks future admission; it does not retract a copy already
    // accepted by a consumer or prove completion of that consumer's work.
    assert(copied.calls == 1 && copied.vertices[0].position[0] == copiedFirstX &&
        copied.indices[0] == copiedFirstIndex);
    owner->retire();
}

void crossModeAndQueue()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.effectTime = 2.5;
    for (auto id = 1u; id <= 3; ++id)
    {
        source.birth(id, id - 1);
        source.live(id, id - 1, id, static_cast<double>(id) / 10);
    }
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, limits(), owner) == Result::Ok);
    auto invalidFirst = CrossSeen{};
    assert(owner->update(1, options(), static_cast<RibbonMode>(255)) == Result::InvalidArgument &&
        owner->visit(recordCross, &invalidFirst) == Result::InvalidArgument && source.captures == 0);
    assert(owner->update(1, options()) == Result::Ok);
    auto single = Seen{};
    assert(owner->visit(record, &single) == Result::Ok && single.mode == RibbonMode::Single &&
        single.vertices == 6 && single.indices == 12 && source.captures == 1);
    assert(owner->update(1, options(), RibbonMode::Single) == Result::Ok);
    auto sameSingle = Seen{};
    assert(owner->visit(record, &sameSingle) == Result::Ok && sameSingle.revision == single.revision);

    assert(owner->update(1, options(), RibbonMode::Cross) == Result::Ok &&
        source.captures == 1 && source.timeReads == 1);
    auto first = CrossSeen{};
    auto second = CrossSeen{};
    assert(owner->visit(recordCross, &first) == Result::Ok &&
        owner->visit(recordCross, &second) == Result::Ok &&
        first.valid && second.valid && first.epoch == single.epoch &&
        first.revision > single.revision && second.revision == first.revision && first.effectTime == 2.5);
    assert(owner->update(1, options(), RibbonMode::Cross) == Result::Ok);
    auto repeated = CrossSeen{};
    assert(owner->visit(recordCross, &repeated) == Result::Ok && repeated.revision == first.revision);

    auto renderVertices = std::array<RenderVertex, 16>{};
    auto renderIndices = std::array<std::uint32_t, 48>{};
    auto storage = CpuRibbonQueueStorage{renderVertices.data(), renderVertices.size(),
        renderIndices.data(), renderIndices.size()};
    auto draw = DrawCommand{};
    draw.material.value = 42;
    auto batch = BatchSeen{};
    auto shortStorage = storage;
    shortStorage.vertexCapacity = 6;
    shortStorage.indexCapacity = 12;
    auto submitted = submitCpuRibbonQueue(*owner, draw, shortStorage, recordBatch, &batch);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::CapacityExceeded && !batch.calls);
    submitted = submitCpuRibbonQueue(*owner, draw, storage, recordBatch, &batch);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::Ok &&
        batch.calls == 1 && batch.commands == 1 && batch.vertices == 12 && batch.indices == 24 &&
        batch.validIndices && batch.usesSecondStrip && batch.firstRed == 0.1f);
    for (auto index = std::size_t{}; index < first.vertices.size(); ++index)
    {
        const auto& original = first.vertices[index];
        const auto& output = renderVertices[index];
        assert(output.position[0] == original.x && output.position[1] == original.y &&
            output.position[2] == original.z && output.uv[0] == original.u && output.uv[1] == original.v &&
            output.color[0] == original.r && output.color[1] == original.g &&
            output.color[2] == original.b && output.color[3] == original.a);
    }
    assert(std::equal(first.indices.begin(), first.indices.end(), renderIndices.begin()));
    submitted = submitCpuRibbonQueue(*owner, draw, storage, recordBatch, &batch);
    assert(submitted.owner == Result::Ok && submitted.queue == RenderResult::Ok &&
        batch.calls == 2 && source.captures == 1);

    assert(owner->update(2, options(), RibbonMode::Cross) == Result::Ok && source.captures == 1);
    auto wider = CrossSeen{};
    wider.widthScale = 2;
    assert(owner->visit(recordCross, &wider) == Result::Ok && wider.revision > first.revision);
    assert(owner->update(1, options(), RibbonMode::Cross) == Result::Ok && source.captures == 1);
    auto changedPlane = options();
    changedPlane.repeatLength = 2;
    assert(owner->update(1, changedPlane, RibbonMode::Cross) == Result::Ok && source.captures == 1);
    auto changed = CrossSeen{};
    assert(owner->visit(recordCross, &changed) == Result::Ok && changed.revision > wider.revision);
    auto invalidPlane = changedPlane;
    invalidPlane.uvMode = 2;
    assert(owner->update(1, invalidPlane, RibbonMode::Cross) == Result::InvalidArgument);
    auto afterInvalidPlane = CrossSeen{};
    assert(owner->visit(recordCross, &afterInvalidPlane) == Result::InvalidArgument);
    assert(owner->update(1, changedPlane, RibbonMode::Cross) == Result::Ok && source.captures == 1 &&
        owner->visit(recordCross, &afterInvalidPlane) == Result::Ok &&
        afterInvalidPlane.revision > changed.revision);
    assert(owner->update(1, options(), static_cast<RibbonMode>(255)) == Result::InvalidArgument &&
        owner->visit(recordCross, &changed) == Result::InvalidArgument);
    submitted = submitCpuRibbonQueue(*owner, draw, storage, recordBatch, &batch);
    assert(submitted.owner == Result::InvalidArgument && submitted.queue == RenderResult::NotReady && batch.calls == 2);
    assert(owner->update(1, options(), RibbonMode::Cross) == Result::Ok && source.captures == 1);
    auto recovered = CrossSeen{};
    assert(owner->visit(recordCross, &recovered) == Result::Ok && recovered.revision > afterInvalidPlane.revision);
    assert(owner->update(1, options()) == Result::Ok && source.captures == 1);
    auto backToSingle = Seen{};
    assert(owner->visit(record, &backToSingle) == Result::Ok && backToSingle.mode == RibbonMode::Single &&
        backToSingle.revision > recovered.revision && backToSingle.vertices == 6 && backToSingle.indices == 12);

    ++source.currentEpoch;
    submitted = submitCpuRibbonQueue(*owner, draw, storage, recordBatch, &batch);
    assert(submitted.owner == Result::NotReady && batch.calls == 2);
    assert(owner->update(1, options(), RibbonMode::Cross) == Result::Ok && source.captures == 2);
    source.retired = true;
    submitted = submitCpuRibbonQueue(*owner, draw, storage, recordBatch, &batch);
    assert(submitted.owner == Result::InvalidHandle && batch.calls == 2);
}

void crossCapacityAndRecovery()
{
    for (auto startCross = 0; startCross != 2; ++startCross)
    {
        auto source = FakeSource{};
        source.identity = identity(false);
        for (auto id = 1u; id <= 3; ++id)
        {
            source.birth(id, id - 1);
            source.live(id, id - 1, id, 1);
        }
        auto bounded = limits();
        bounded.vertices = 12;
        bounded.indices = 18;
        auto owner = std::unique_ptr<CpuRibbonOwner>{};
        assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, bounded, owner) == Result::Ok);
        auto before = Seen{};
        if (!startCross)
        {
            assert(owner->update(1, options()) == Result::Ok && owner->visit(record, &before) == Result::Ok);
        }
        assert(owner->update(1, options(), RibbonMode::Cross) == Result::InsufficientWork &&
            source.captures == static_cast<std::size_t>(startCross ? 0 : 1) && source.aborts == 0 &&
            owner->visit(record, &before) == Result::InsufficientWork);
        const auto capacity = owner->capacityDiagnostic();
        assert(capacity.cause == CpuRibbonCapacityCause::OwnerCapacity && capacity.growRetrySafe &&
            capacity.requiredValid && (capacity.shortages & CpuRibbonShortageVertices) &&
            (capacity.shortages & CpuRibbonShortageIndices) &&
            capacity.stage == (startCross ? CpuRibbonCapacityStage::Preflight : CpuRibbonCapacityStage::Geometry));
        assert(!startCross || source.journal.size() == 3);
        auto draw = DrawCommand{};
        draw.material.value = 1;
        auto batch = BatchSeen{};
        auto submitted = submitCpuRibbonQueue(*owner, draw, {}, recordBatch, &batch);
        assert(submitted.owner == Result::InsufficientWork && submitted.queue == RenderResult::NotReady && !batch.calls);
        assert(owner->update(1, options(), RibbonMode::Cross) == Result::InsufficientWork &&
            source.captures == static_cast<std::size_t>(startCross ? 0 : 1));
        assert(owner->grow(limits()) == Result::Ok &&
            owner->update(1, options(), RibbonMode::Cross) == Result::Ok && source.captures == 1);
        auto cross = CrossSeen{};
        assert(owner->visit(recordCross, &cross) == Result::Ok && cross.valid &&
            (!before.revision || cross.revision > before.revision));
        assert(owner->update(1, options()) == Result::Ok && source.captures == 1);
        auto recovered = Seen{};
        assert(owner->visit(record, &recovered) == Result::Ok && recovered.mode == RibbonMode::Single &&
            recovered.vertices == 6 && recovered.indices == 12 &&
            (!before.revision || recovered.revision > before.revision));
    }
}

void capacityDiagnostics()
{
    const auto flags = std::array<std::uint32_t, 9>{CpuRibbonShortageEvents, CpuRibbonShortageNodes,
        CpuRibbonShortageEdges, CpuRibbonShortageGroups, CpuRibbonShortagePaths,
        CpuRibbonShortagePathIndices, CpuRibbonShortagePoints, CpuRibbonShortageVertices,
        CpuRibbonShortageIndices};
    for (auto index = std::size_t{}; index < flags.size(); ++index)
    {
        auto source = FakeSource{};
        source.identity = identity(false);
        for (auto id = 1u; id <= 3; ++id)
        {
            source.birth(id, id - 1);
            source.live(id, id - 1, 1, 1);
        }
        auto bounded = limits();
        switch (index)
        {
        case 0: bounded.events = 0; break;
        case 1: bounded.nodes = 0; break;
        case 2: bounded.edges = 0; break;
        case 3: bounded.groups = 0; break;
        case 4: bounded.paths = 0; break;
        case 5: bounded.pathIndices = 0; break;
        case 6: bounded.points = 0; break;
        case 7: bounded.vertices = 0; break;
        default: bounded.indices = 0; break;
        }
        auto lifetime = std::shared_ptr<CpuRibbonLifetime>{};
        assert(CpuRibbonLifetime::createUnmanagedForTesting(source, 7, bounded, lifetime) == Result::Ok);
        auto attachment = lifetime->attach();
        assert(lifetime->update(1, options(), RibbonMode::Single) == Result::InsufficientWork &&
            source.captures == 0 && source.journal.size() == 3);
        auto diagnostic = CpuRibbonCapacityDiagnostic{};
        assert(attachment.capacityDiagnostic(diagnostic) == Result::Ok &&
            diagnostic.cause == CpuRibbonCapacityCause::OwnerCapacity && diagnostic.growRetrySafe &&
            diagnostic.stage == CpuRibbonCapacityStage::Preflight && diagnostic.requiredValid &&
            diagnostic.countsValid && !diagnostic.streamCountsValid &&
            diagnostic.pendingEvents == 3 && diagnostic.liveNodes == 3 &&
            diagnostic.shortages == flags[index] && diagnostic.required.events == 3 &&
            diagnostic.required.nodes == 3 && diagnostic.required.edges == 3 &&
            diagnostic.required.groups == 1 && diagnostic.required.paths == 3 &&
            diagnostic.required.pathIndices == 6 && diagnostic.required.points == 3 &&
            diagnostic.required.vertices == 12 && diagnostic.required.indices == 18);
        assert(lifetime->grow(limits()) == Result::Ok &&
            lifetime->update(1, options(), RibbonMode::Single) == Result::Ok &&
            source.captures == 1 && lifetime->capacityDiagnostic().cause == CpuRibbonCapacityCause::None);
        attachment.detach();
        assert(attachment.capacityDiagnostic(diagnostic) == Result::InvalidHandle &&
            diagnostic.cause == CpuRibbonCapacityCause::None);
    }

    struct ProfileSeen final {
        std::uint64_t revision = 0, epoch = 0;
        std::size_t paths = 0, vertices = 0, indices = 0;
        std::array<double, 8> widths{}, centers{};
    };

    Result recordProfile(void* context, const CpuRibbonPacket& packet) noexcept
    {
        auto& seen = *static_cast<ProfileSeen*>(context);
        seen.revision = packet.geometryRevision;
        seen.epoch = packet.epoch;
        seen.paths = packet.pathCount;
        seen.vertices = packet.vertexCount;
        seen.indices = packet.indexCount;
        for (auto index = std::size_t{}; index < seen.widths.size() && index * 2 + 1 < packet.vertexCount; ++index)
        {
            const auto& left = packet.vertices[index * 2];
            const auto& right = packet.vertices[index * 2 + 1];
            const auto dx = static_cast<double>(right.x) - left.x;
            const auto dy = static_cast<double>(right.y) - left.y;
            const auto dz = static_cast<double>(right.z) - left.z;
            seen.widths[index] = std::sqrt(dx * dx + dy * dy + dz * dz);
            seen.centers[index] = (left.x + right.x) * 0.5;
        }
        return Result::Ok;
    }

    void profiledOwner()
    {
        auto source = FakeSource{};
        source.identity = identity(false);
        for (auto id = 1u; id <= 3; ++id)
        {
            source.birth(id, id - 1);
            source.live(id, id - 1, id * 2, 1);
        }
        auto bounded = limits();
        bounded.profileKeys = 2;
        bounded.preparedPoints = 2;
        auto owner = std::unique_ptr<CpuRibbonOwner>{};
        assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, bounded, owner) == Result::Ok);
        auto keys = std::array<RibbonProfileKey, 2>{};
        keys[0].value = 1;
        keys[1].distance = 1;
        keys[1].value = 0.5;
        auto sampling = RibbonProfileSampling{2, 1, 0};
        auto profile = RibbonProfile{keys.data(), keys.size()};
        assert(owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::InsufficientWork &&
            source.captures == 1 && source.aborts == 0 && source.journal.empty());
        const auto shortage = owner->capacityDiagnostic();
        assert(shortage.cause == CpuRibbonCapacityCause::OwnerCapacity && shortage.growRetrySafe &&
            shortage.stage == CpuRibbonCapacityStage::Geometry && shortage.requiredValid &&
            shortage.requiredComplete && (shortage.shortages & CpuRibbonShortagePreparedPoints) &&
            shortage.firstRequiredPreparedPoints == 5 && shortage.required.preparedPoints == 5 &&
            shortage.required.vertices == 10 && shortage.required.indices == 24);
        assert(owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::InsufficientWork &&
            owner->capacityDiagnostic().firstRequiredPreparedPoints == 5 && source.captures == 1);
        // The failed geometry configuration owns its keys even if the caller
        // edits/releases the original buffer before the retained retry.
        keys[1].value = 1;
        bounded.preparedPoints = 5;
        assert(owner->grow(bounded) == Result::Ok && owner->retryGeometry() == Result::Ok && source.captures == 1);
        auto seen = ProfileSeen{};
        assert(owner->visit(recordProfile, &seen) == Result::Ok && seen.paths == 1 &&
            seen.vertices == 10 && seen.indices == 24);
        const auto near = [](double a, double b) { return std::abs(a - b) < 1e-5; };
        assert(near(seen.centers[0], 0) && near(seen.centers[4], 2) &&
            near(seen.widths[0], 2) && near(seen.widths[1], 2.625) &&
            near(seen.widths[2], 3) && near(seen.widths[3], 3.125) && near(seen.widths[4], 3));
        const auto originalRevision = seen.revision;
        auto retained = ProfileSeen{};
        assert(owner->visit(recordProfile, &retained) == Result::Ok &&
            retained.revision == originalRevision && near(retained.widths[4], 3));
        assert(owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok &&
            owner->visit(recordProfile, &seen) == Result::Ok && seen.revision > originalRevision &&
            seen.epoch == retained.epoch && near(seen.widths[4], 6) && source.captures == 1);
        auto changedRevision = seen.revision;
        keys[0].interpolation = RibbonProfileInterpolation::Cubic;
        keys[0].outSlope = 0.25;
        keys[0].outWeight = 0.4;
        keys[1].inSlope = 0.5;
        keys[1].inWeight = 0.45;
        assert(owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok &&
            owner->visit(recordProfile, &seen) == Result::Ok && seen.revision > changedRevision &&
            source.captures == 1);
        changedRevision = seen.revision;
        sampling.effectTime = 30;
        assert(owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok &&
            owner->visit(recordProfile, &seen) == Result::Ok && seen.revision == changedRevision);
        assert(owner->update(1, options(), RibbonMode::Cross, profile, sampling) == Result::Ok &&
            owner->visit(recordProfile, &seen) == Result::Ok && seen.vertices == 20 &&
            seen.indices == 48 && seen.revision > changedRevision && source.captures == 1);
        sampling.minimumSegmentsPerEdge = 3;
        assert(owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::InsufficientWork &&
            owner->capacityDiagnostic().required.preparedPoints == 7 && source.captures == 1);
        bounded.preparedPoints = 7;
        assert(owner->grow(bounded) == Result::Ok &&
            owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok &&
            owner->visit(recordProfile, &seen) == Result::Ok && seen.vertices == 14 && source.captures == 1);
        const auto samplingRevision = seen.revision;
        sampling.maxNormalizedStep = 0.2;
        assert(owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok &&
            owner->visit(recordProfile, &seen) == Result::Ok && seen.revision > samplingRevision &&
            source.captures == 1);
        assert(owner->update(1, options()) == Result::Ok &&
            owner->visit(recordProfile, &seen) == Result::Ok && seen.vertices == 6 &&
            seen.indices == 12 && source.captures == 1);
    }

    void profileOutputCapacityAndPathReset()
    {
        auto source = FakeSource{};
        source.identity = identity(false);
        for (auto id = 1u; id <= 3; ++id)
        {
            source.birth(id, id - 1);
            source.live(id, id - 1, 2, 1);
        }
        auto bounded = limits();
        bounded.profileKeys = 2;
        bounded.preparedPoints = 16;
        bounded.vertices = 12;
        bounded.indices = 18;
        auto owner = std::unique_ptr<CpuRibbonOwner>{};
        assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, bounded, owner) == Result::Ok);
        auto keys = std::array<RibbonProfileKey, 2>{};
        keys[0].value = 0.5;
        keys[1].distance = 1;
        keys[1].value = 1;
        auto profile = RibbonProfile{keys.data(), keys.size()};
        auto sampling = RibbonProfileSampling{2, 1, 0};
        assert(owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::InsufficientWork &&
            source.captures == 1 && source.aborts == 0);
        const auto output = owner->capacityDiagnostic();
        // Five samples give 10 vertices, but four segments need 24 indices.
        assert(output.cause == CpuRibbonCapacityCause::OwnerCapacity && output.requiredComplete &&
            output.growRetrySafe && output.firstRequiredPreparedPoints == 0 &&
            output.shortages == CpuRibbonShortageIndices && output.required.vertices == 10 &&
            output.required.indices == 24);
        bounded.indices = 24;
        assert(owner->grow(bounded) == Result::Ok &&
            owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok && source.captures == 1);
        ++source.currentEpoch;
        source.death(3);
        source.nodes.clear();
        source.particles.clear();
        source.live(1, 0, 2, 1);
        source.live(2, 1, 2, 1);
        source.birth(4, 3);
        source.birth(5, 4);
        source.live(4, 3, 2, 1);
        source.live(5, 4, 2, 1);
        bounded = limits();
        bounded.profileKeys = 2;
        bounded.preparedPoints = 16;
        assert(owner->grow(bounded) == Result::Ok &&
            owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok);
        auto seen = ProfileSeen{};
        assert(owner->visit(recordProfile, &seen) == Result::Ok && seen.paths == 2 && seen.vertices == 12);
        const auto near = [](double a, double b) { return std::abs(a - b) < 1e-5; };
        assert(near(seen.widths[0], 1) && near(seen.widths[2], 2) &&
            near(seen.widths[3], 1) && near(seen.widths[5], 2));
        // A separate owner starts with no prepared scratch. The first failing
        // path is shorter than the later path, so the first count is not a max.
        auto other = FakeSource{};
        other.identity = identity(false);
        for (auto id = 1u; id <= 3; ++id)
        {
            other.birth(id, id - 1);
            other.live(id, id - 1, 2, 1);
        }
        auto smaller = limits();
        smaller.profileKeys = 2;
        auto anotherOwner = std::unique_ptr<CpuRibbonOwner>{};
        assert(CpuRibbonOwner::createUnmanagedForTesting(other, 7, smaller, anotherOwner) == Result::Ok &&
            anotherOwner->update(1, options()) == Result::Ok);
        ++other.currentEpoch;
        other.death(3);
        other.nodes.clear();
        other.particles.clear();
        other.live(1, 0, 2, 1);
        other.live(2, 1, 2, 1);
        for (auto id = 4u; id <= 6; ++id)
        {
            other.birth(id, id - 1);
            other.live(id, id - 1, 2, 1);
        }
        assert(anotherOwner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::InsufficientWork);
        const auto multiple = anotherOwner->capacityDiagnostic();
        assert(multiple.firstRequiredPreparedPoints == 3 && multiple.requiredComplete &&
            multiple.required.preparedPoints == 5 && multiple.required.vertices == 16 &&
            multiple.required.indices == 36 && other.captures == 2);
        smaller.preparedPoints = 5;
        assert(anotherOwner->grow(smaller) == Result::Ok &&
            anotherOwner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok &&
            other.captures == 2);
    }

    void profileKeyCapacity()
    {
        auto source = FakeSource{};
        source.identity = identity(false);
        source.birth(1, 0);
        source.birth(2, 1);
        source.live(1, 0, 1, 1);
        source.live(2, 1, 1, 1);
        auto bounded = limits();
        bounded.preparedPoints = 8;
        auto owner = std::unique_ptr<CpuRibbonOwner>{};
        assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, bounded, owner) == Result::Ok &&
            owner->update(1, options()) == Result::Ok);
        auto keys = std::array<RibbonProfileKey, 1>{};
        const auto profile = RibbonProfile{keys.data(), keys.size()};
        const auto sampling = RibbonProfileSampling{1, 1, 0};
        assert(owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::InsufficientWork);
        const auto diagnostic = owner->capacityDiagnostic();
        assert(diagnostic.cause == CpuRibbonCapacityCause::OwnerCapacity && diagnostic.growRetrySafe &&
            diagnostic.requiredValid && !diagnostic.requiredComplete &&
            diagnostic.shortages == CpuRibbonShortageProfileKeys && diagnostic.required.profileKeys == 1);
        auto seen = ProfileSeen{};
        assert(owner->visit(recordProfile, &seen) == Result::InsufficientWork);
        bounded.profileKeys = 1;
        assert(owner->grow(bounded) == Result::Ok &&
            owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok &&
            source.captures == 1);
        keys[0].value = -1;
        assert(owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::InvalidArgument &&
            owner->profileDiagnostic() == RibbonProfileDiagnostic::Curve &&
            owner->visit(recordProfile, &seen) == Result::InvalidArgument);
        keys[0].value = 1;
        assert(owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok &&
            source.captures == 1);
    }

    auto source = FakeSource{};
    source.identity = identity(false);
    source.failure = Result::InsufficientWork;
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, limits(), owner) == Result::Ok &&
        owner->update(1, options()) == Result::InsufficientWork);
    const auto unknown = owner->capacityDiagnostic();
    assert(unknown.cause == CpuRibbonCapacityCause::Unknown &&
        unknown.stage == CpuRibbonCapacityStage::Inspect && !unknown.growRetrySafe &&
        !unknown.countsValid && !unknown.requiredValid && !unknown.streamCountsValid);

    source.failure = Result::Ok;
    source.captureFailure = Result::InsufficientWork;
    assert(owner->update(1, options()) == Result::InsufficientWork);
    const auto captureUnknown = owner->capacityDiagnostic();
    assert(captureUnknown.cause == CpuRibbonCapacityCause::Unknown &&
        captureUnknown.stage == CpuRibbonCapacityStage::Capture && !captureUnknown.growRetrySafe);

    source.captureFailure = Result::Ok;
    source.overrideInspection = true;
    source.inspectedEvents = (std::numeric_limits<std::size_t>::max)();
    assert(owner->update(1, options()) == Result::ArithmeticOverflow);
    const auto overflow = owner->capacityDiagnostic();
    assert(overflow.cause == CpuRibbonCapacityCause::Unrepresentable &&
        overflow.stage == CpuRibbonCapacityStage::Preflight && overflow.countsValid &&
        !overflow.requiredValid && !overflow.growRetrySafe && source.captures == 0);

    source.overrideInspection = false;
    source.readFailure = Result::InsufficientWork;
    assert(owner->update(1, options()) == Result::InsufficientWork && source.aborts == 1);
    const auto terminal = owner->capacityDiagnostic();
    assert(terminal.cause == CpuRibbonCapacityCause::Unknown &&
        terminal.stage == CpuRibbonCapacityStage::ParticleRead && !terminal.growRetrySafe &&
        owner->grow(limits()) == Result::NotReady);

    auto validatedSource = FakeSource{};
    validatedSource.identity = identity(false);
    assert(CpuRibbonOwner::createUnmanagedForTesting(validatedSource, 7, limits(), owner) == Result::Ok &&
        owner->update(1, options()) == Result::Ok);
    validatedSource.failure = Result::InsufficientWork;
    assert(owner->update(1, options()) == Result::InsufficientWork);
    const auto validationFailure = owner->capacityDiagnostic();
    assert(validationFailure.cause == CpuRibbonCapacityCause::Unknown &&
        validationFailure.stage == CpuRibbonCapacityStage::Validate && !validationFailure.growRetrySafe);
}

void growRetainsHistory()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    for (auto id = 1u; id <= 2; ++id)
    {
        source.birth(id, id - 1);
        source.live(id, id - 1, 1, 1);
    }
    auto initial = limits();
    initial.nodes = 3;
    initial.edges = 3;
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, initial, owner) == Result::Ok &&
        owner->update(1, options()) == Result::Ok && source.captures == 1);
    ++source.currentEpoch;
    source.birth(3, 2);
    source.birth(4, 3);
    source.live(3, 2, 1, 1);
    source.live(4, 3, 1, 1);
    auto seen = Seen{};
    assert(owner->update(1, options()) == Result::InsufficientWork &&
        source.captures == 1 && source.journal.size() == 2 && source.aborts == 0 &&
        owner->visit(record, &seen) == Result::InsufficientWork && !seen.calls);
    assert(owner->grow(limits()) == Result::Ok &&
        owner->update(1, options()) == Result::Ok && source.captures == 2);
    assert(owner->visit(record, &seen) == Result::Ok && seen.paths == 1 &&
        seen.vertices == 8 && seen.indices == 18);
}

void lifetimeAttachments()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    for (auto id = 1u; id <= 3; ++id)
    {
        source.birth(id, id - 1);
        source.live(id, id - 1, 1, 1);
    }
    auto lifetime = std::shared_ptr<CpuRibbonLifetime>{};
    assert(CpuRibbonLifetime::createUnmanagedForTesting(source, 7, limits(), lifetime) == Result::Ok);
    auto first = lifetime->attach();
    auto second = lifetime->attach();
    assert(first.update(1, options(), RibbonMode::Single) == Result::Ok && source.captures == 1);
    auto seen = Seen{};
    assert(second.visit(record, &seen) == Result::Ok && seen.paths == 1);
    auto renderVertices = std::array<RenderVertex, 16>{};
    auto renderIndices = std::array<std::uint32_t, 48>{};
    auto storage = CpuRibbonQueueStorage{renderVertices.data(), renderVertices.size(),
        renderIndices.data(), renderIndices.size()};
    auto draw = DrawCommand{};
    draw.material.value = 42;
    auto batch = BatchSeen{};
    auto submission = submitCpuRibbonQueue(second, draw, storage, recordBatch, &batch);
    assert(submission.owner == Result::Ok && submission.queue == RenderResult::Ok &&
        batch.calls == 1 && batch.vertices == 6 && source.captures == 1);
    const auto revision = seen.revision;
    first.detach();
    assert(first.visit(record, &seen) == Result::InvalidHandle &&
        second.visit(record, &seen) == Result::Ok && seen.revision == revision);
    submission = submitCpuRibbonQueue(first, draw, storage, recordBatch, &batch);
    assert(submission.owner == Result::InvalidHandle && batch.calls == 1);
    auto invalidGrow = limits();
    invalidGrow.nodes = 0;
    assert(lifetime->grow(invalidGrow) == Result::InvalidArgument);
    source.pending = 7;
    assert(lifetime->grow(limits()) == Result::Busy);
    source.pending = 0;
    auto impossible = limits();
    impossible.events = (std::numeric_limits<std::size_t>::max)();
    assert(lifetime->grow(impossible) == Result::InsufficientWork &&
        second.visit(record, &seen) == Result::Ok && seen.revision == revision);
    assert(lifetime->grow(limits()) == Result::Ok &&
        second.visit(record, &seen) == Result::Ok && seen.revision == revision);

    second.detach();
    ++source.currentEpoch;
    source.death(3);
    source.nodes.clear();
    source.particles.clear();
    source.live(1, 0, 1, 1);
    source.live(2, 1, 1, 1);
    assert(lifetime->update(1, options(), RibbonMode::Single) == Result::Ok && source.captures == 2);
    auto expanded = limits();
    expanded.nodes = 12;
    expanded.edges = 12;
    assert(lifetime->grow(expanded) == Result::Ok);
    ++source.currentEpoch;
    source.birth(4, 3);
    source.birth(5, 4);
    source.live(4, 3, 1, 1);
    source.live(5, 4, 1, 1);
    // The scope owner continues draining and retaining history with no Draw.
    assert(lifetime->update(1, options(), RibbonMode::Single) == Result::Ok && source.captures == 3);
    auto reattached = lifetime->attach();
    seen = {};
    assert(reattached.visit(record, &seen) == Result::Ok && seen.paths == 2 &&
        seen.vertices == 8 && seen.indices == 12);
    lifetime.reset();
    assert(reattached.visit(record, &seen) == Result::InvalidHandle);
}

void failures()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.birth(2, 1);
    source.live(1, 0, 1, 1);
    source.live(2, 1, 1, 1);
    auto tooSmall = limits();
    tooSmall.edges = 0;
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, tooSmall, owner) == Result::Ok);
    assert(owner->update(1, options()) == Result::InsufficientWork && source.aborts == 0 &&
        source.captures == 0 && source.journal.size() == 2);
    auto seen = Seen{};
    assert(owner->visit(record, &seen) == Result::InsufficientWork && seen.calls == 0);
    assert(owner->grow(limits()) == Result::Ok &&
        owner->update(1, options()) == Result::Ok && source.captures == 1 && source.aborts == 0 &&
        owner->visit(record, &seen) == Result::Ok && seen.vertices == 4);
    seen = {};

    auto staleStyle = FakeSource{};
    staleStyle.identity = identity(false);
    staleStyle.birth(1, 0);
    staleStyle.live(1, 0, 1, 1);
    staleStyle.particles[0].position[0] = 5;
    assert(CpuRibbonOwner::createUnmanagedForTesting(staleStyle, 7, limits(), owner) == Result::Ok);
    assert(owner->update(1, options()) == Result::InvalidHandle && staleStyle.aborts == 1 &&
        owner->visit(record, &seen) == Result::InvalidHandle && seen.calls == 0);

    auto commitFailure = FakeSource{};
    commitFailure.identity = identity(true);
    commitFailure.birth(1, 0);
    commitFailure.live(1, 0, 1, 1);
    commitFailure.failCommit = true;
    assert(CpuRibbonOwner::createUnmanagedForTesting(commitFailure, 7, limits(), owner) == Result::Ok);
    assert(owner->update(1, options()) == Result::NotReady && commitFailure.aborts == 1 &&
        owner->visit(record, &seen) == Result::NotReady && seen.calls == 0);

    auto overflow = FakeSource{};
    overflow.identity = identity(false);
    overflow.birth(1, 0);
    overflow.live(1, 0, 1, 1);
    assert(CpuRibbonOwner::createUnmanagedForTesting(overflow, 7, limits(), owner) == Result::Ok &&
        owner->update(1, options()) == Result::Ok);
    auto emptyBatch = BatchSeen{};
    auto emptyDraw = DrawCommand{};
    emptyDraw.material.value = 1;
    const auto emptyResult = submitCpuRibbonQueue(*owner, emptyDraw, {}, recordBatch, &emptyBatch);
    assert(emptyResult.owner == Result::Ok && emptyResult.queue == RenderResult::Ok &&
        emptyBatch.calls == 1 && emptyBatch.commands == 0);
    overflow.failure = Result::InsufficientWork;
    assert(owner->visit(record, &seen) == Result::InsufficientWork &&
        owner->visit(record, &seen) == Result::InsufficientWork && seen.calls == 0);

    auto changedStyle = FakeSource{};
    changedStyle.identity = identity(false);
    changedStyle.birth(1, 0);
    changedStyle.live(1, 0, 1, 1);
    assert(CpuRibbonOwner::createUnmanagedForTesting(changedStyle, 7, limits(), owner) == Result::Ok &&
        owner->update(1, options()) == Result::Ok &&
        owner->update(2, options()) == Result::Ok &&
        owner->visit(record, &seen) == Result::Ok && seen.calls == 1);
}

void geometryFailureDoesNotAbort()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.birth(2, 0);
    source.live(1, 0, 1, 1);
    source.live(2, 0, 1, 1);
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, limits(), owner) == Result::Ok);
    assert(owner->update(1, options()) == Result::InvalidArgument &&
        owner->ribbonDiagnostic() == RibbonDiagnostic::CollapsedPosition &&
        source.aborts == 0 && source.captures == 1);
    auto seen = Seen{};
    assert(owner->visit(record, &seen) == Result::InvalidArgument && seen.calls == 0);
    assert(owner->update(1, options()) == Result::InvalidArgument && source.captures == 1);
    ++source.currentEpoch;
    assert(owner->visit(record, &seen) == Result::NotReady && seen.calls == 0);
    source.nodes[1].position[0] = 1;
    source.particles[0].position[0] = 1;
    assert(owner->update(1, options()) == Result::Ok &&
        source.captures == 2 && source.aborts == 0);
    assert(owner->visit(record, &seen) == Result::Ok && seen.vertices == 4);
}

void sameEpochRecoveryAfterInitialWidthFailure()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.birth(2, 1);
    source.live(1, 0, 1, 1);
    source.live(2, 1, 2, 1);
    source.effectTime = 3.5;
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, limits(), owner) == Result::Ok);
    assert(owner->update((std::numeric_limits<double>::max)(), options()) == Result::ArithmeticOverflow &&
        source.captures == 1 && source.aborts == 0 && !source.pending);
    auto seen = Seen{};
    assert(owner->visit(record, &seen) == Result::ArithmeticOverflow && seen.calls == 0);
    assert(owner->update(1, options()) == Result::Ok && source.captures == 1 &&
        source.timeReads == 1 && owner->visit(record, &seen) == Result::Ok &&
        seen.effectTime == 3.5 && seen.widths[0] == 1 && seen.widths[1] == 2);
}

void invalidCaptureTimeAborts()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.effectTime = (std::numeric_limits<double>::quiet_NaN)();
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, limits(), owner) == Result::Ok &&
        owner->update(1, options()) == Result::InvalidArgument && source.aborts == 1);
}

void styleFailureDoesNotAbort()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.live(1, 0, 1, 1);
    source.particles[0].color[0] = (std::numeric_limits<double>::quiet_NaN)();
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, limits(), owner) == Result::Ok);
    assert(owner->update(1, options()) == Result::NonFinite &&
        source.aborts == 0 && source.captures == 1);
    auto seen = Seen{};
    source.retired = true;
    assert(owner->visit(record, &seen) == Result::InvalidHandle && seen.calls == 0);
    source.retired = false;
    ++source.currentEpoch;
    source.particles[0].color[0] = 1;
    assert(owner->update(1, options()) == Result::Ok &&
        source.captures == 2 && source.aborts == 0);
}

void reusedIdentity()
{
    auto oldSource = FakeSource{};
    oldSource.identity = identity(false);
    oldSource.birth(1, 0);
    oldSource.live(1, 0, 1, 1);
    auto oldOwner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(oldSource, 7, limits(), oldOwner) == Result::Ok &&
        oldOwner->update(1, options()) == Result::Ok);
    // A real pool reset changes the host generation; emulate its terminal
    // validation result for the old target before IDs are reused.
    oldSource.retired = true;
    auto nextSource = FakeSource{};
    nextSource.identity = oldSource.identity;
    ++nextSource.identity.scope;
    nextSource.birth(1, 10);
    nextSource.live(1, 10, 1, 1);
    auto nextOwner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(nextSource, 7, limits(), nextOwner) == Result::Ok &&
        nextOwner->update(1, options()) == Result::Ok);
    auto seen = Seen{};
    assert(oldOwner->visit(record, &seen) == Result::InvalidHandle && seen.calls == 0 &&
        nextOwner->visit(record, &seen) == Result::Ok && seen.calls == 1);
}

void invalidInputsSuppressAndRecover()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    for (auto id = 1u; id <= 3; ++id)
    {
        source.birth(id, id - 1);
        source.live(id, id - 1, id, 1);
    }
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, limits(), owner) == Result::Ok &&
        owner->update(1, options()) == Result::Ok);
    auto seen = Seen{};
    assert(owner->visit(record, &seen) == Result::Ok);
    const auto invalidWidths = std::array<double, 3>{
        -1, (std::numeric_limits<double>::quiet_NaN)(), (std::numeric_limits<double>::infinity)()};
    auto draw = DrawCommand{};
    draw.material.value = 1;
    auto batch = BatchSeen{};
    for (const auto width : invalidWidths)
    {
        const auto revision = seen.revision;
        const auto expected = std::isfinite(width) ? Result::InvalidArgument : Result::NonFinite;
        assert(owner->update(width, options()) == expected &&
            owner->visit(record, &seen) == expected &&
            owner->capacityDiagnostic().stage == CpuRibbonCapacityStage::Validate &&
            !owner->capacityDiagnostic().growRetrySafe);
        const auto submitted = submitCpuRibbonQueue(*owner, draw, {}, recordBatch, &batch);
        assert(submitted.owner == expected && submitted.queue == RenderResult::NotReady && !batch.calls);
        assert(owner->update(1, options()) == Result::Ok && owner->visit(record, &seen) == Result::Ok &&
            seen.revision > revision && source.captures == 1 && source.aborts == 0);
    }
    auto badPlane = options();
    badPlane.uvMode = 2;
    const auto revision = seen.revision;
    assert(owner->update(1, badPlane) == Result::InvalidArgument &&
        owner->visit(record, &seen) == Result::InvalidArgument);
    assert(owner->update(1, options()) == Result::Ok && owner->visit(record, &seen) == Result::Ok &&
        seen.revision > revision && source.captures == 1 && source.aborts == 0);
    const auto beforeBusy = seen.revision;
    source.pending = 7;
    assert(owner->update(1, options()) == Result::Busy);
    source.pending = 0;
    assert(owner->visit(record, &seen) == Result::Busy &&
        owner->update(1, options()) == Result::Ok && owner->visit(record, &seen) == Result::Ok &&
        seen.revision > beforeBusy && source.captures == 1);
    auto profileLimits = limits();
    profileLimits.profileKeys = 1;
    profileLimits.preparedPoints = 8;
    auto keys = std::array<RibbonProfileKey, 1>{};
    const auto profile = RibbonProfile{keys.data(), keys.size()};
    const auto sampling = RibbonProfileSampling{1, 1, 0};
    assert(owner->grow(profileLimits) == Result::Ok &&
        owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok &&
        owner->visit(record, &seen) == Result::Ok);
    const auto profileRevision = seen.revision;
    assert(owner->update(-1, options(), RibbonMode::Single, profile, sampling) == Result::InvalidArgument &&
        owner->visit(record, &seen) == Result::InvalidArgument &&
        owner->update(1, options(), RibbonMode::Single, profile, sampling) == Result::Ok &&
        owner->visit(record, &seen) == Result::Ok && seen.revision > profileRevision &&
        source.captures == 1 && source.aborts == 0);
}

void unrepresentablePreparedDiagnostic()
{
    auto capacity = CpuRibbonCapacityDiagnostic{};
    capacity.stage = CpuRibbonCapacityStage::Geometry;
    capacity.requiredValid = true;
    capacity.requiredComplete = true;
    capacity.growRetrySafe = true;
    capacity.shortages = CpuRibbonShortageVertices;
    cpu_ribbon_owner_detail::markUnrepresentable(capacity);
    cpu_ribbon_owner_detail::recordPreparedPointShortage(capacity, 17);
    assert(capacity.cause == CpuRibbonCapacityCause::Unrepresentable &&
        !capacity.requiredValid && !capacity.requiredComplete && !capacity.growRetrySafe &&
        capacity.shortages == 0 && capacity.required.preparedPoints == 0 &&
        capacity.firstRequiredPreparedPoints == 17);
    capacity = {};
    capacity.requiredValid = true;
    cpu_ribbon_owner_detail::recordPreparedPointShortage(capacity, 17);
    assert(capacity.cause == CpuRibbonCapacityCause::OwnerCapacity &&
        capacity.requiredValid && capacity.required.preparedPoints == 17 &&
        (capacity.shortages & CpuRibbonShortagePreparedPoints));
}

void revisionExhaustionFailsClosed()
{
    const auto maximum = (std::numeric_limits<std::uint64_t>::max)();
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.birth(2, 1);
    source.live(1, 0, 1, 1);
    source.live(2, 1, 1, 1);
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, limits(), maximum - 1, owner) == Result::Ok &&
        owner->update(1, options()) == Result::Ok);
    auto seen = Seen{};
    assert(owner->visit(record, &seen) == Result::Ok && seen.revision == maximum);
    // Even an identical key closes the exhausted owner on the next update.
    assert(owner->update(1, options()) == Result::CounterOverflow && source.captures == 1);
    assert(owner->visit(record, &seen) == Result::CounterOverflow &&
        owner->update(1, options()) == Result::CounterOverflow &&
        owner->retryGeometry() == Result::CounterOverflow &&
        owner->grow(limits()) == Result::CounterOverflow && source.captures == 1);

    auto other = FakeSource{};
    other.identity = identity(false);
    other.birth(1, 0);
    other.birth(2, 1);
    other.live(1, 0, 1, 1);
    other.live(2, 1, 1, 1);
    auto second = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(other, 7, limits(), maximum, second) == Result::Ok);
    assert(second->update(1, options()) == Result::CounterOverflow &&
        other.captures == 0 && other.aborts == 0);
    assert(second->visit(record, &seen) == Result::CounterOverflow &&
        second->update(1, options()) == Result::CounterOverflow && other.captures == 0);
}

void maintainWithoutRenderer(bool child)
{
    auto source = FakeSource{};
    source.identity = identity(child);
    for (auto id = 1u; id <= 3; ++id)
    {
        source.birth(id, id - 1);
        source.live(id, id - 1, id, 1);
    }
    auto bounded = limits();
    bounded.paths = 0;
    bounded.pathIndices = 0;
    bounded.points = 0;
    bounded.vertices = 0;
    bounded.indices = 0;
    bounded.events = 0;
    auto lifetime = std::shared_ptr<CpuRibbonLifetime>{};
    assert(CpuRibbonLifetime::createUnmanagedForTesting(source, 7, bounded, lifetime) == Result::Ok);
    auto detached = lifetime->attach();
    detached.detach();
    assert(lifetime->maintain() == Result::InsufficientWork && source.captures == 0 &&
        source.journal.size() == 3 && !source.aborts);
    const auto shortage = lifetime->capacityDiagnostic();
    assert(shortage.cause == CpuRibbonCapacityCause::OwnerCapacity && shortage.growRetrySafe &&
        shortage.requiredValid && shortage.requiredComplete &&
        shortage.shortages == CpuRibbonShortageEvents && shortage.required.events == 3 &&
        shortage.required.paths == 0 && shortage.required.vertices == 0 && shortage.required.indices == 0);
    bounded.events = limits().events;
    assert(lifetime->grow(bounded) == Result::Ok && lifetime->maintain() == Result::Ok &&
        source.captures == 1 && source.journal.empty());
    auto seen = Seen{};
    assert(lifetime->visit(record, &seen) == Result::NotReady && seen.calls == 0);
    assert(lifetime->maintain() == Result::Ok && source.captures == 1);

    ++source.currentEpoch;
    source.death(2);
    source.birth(4, 3);
    source.nodes.clear();
    source.particles.clear();
    source.live(1, 0, 1, 1);
    source.live(3, 2, 3, 1);
    source.live(4, 3, 4, 1);
    assert(lifetime->maintain() == Result::Ok && source.captures == 2 &&
        source.journal.empty() && source.aborts == 0);
    assert(lifetime->visit(record, &seen) == Result::NotReady && seen.calls == 0);
    assert(lifetime->update(1, options(), RibbonMode::Single) == Result::InsufficientWork &&
        source.captures == 2 && source.aborts == 0);
    const auto geometryShortage = lifetime->capacityDiagnostic();
    assert(geometryShortage.stage == CpuRibbonCapacityStage::Geometry &&
        geometryShortage.cause == CpuRibbonCapacityCause::OwnerCapacity && geometryShortage.growRetrySafe &&
        lifetime->maintain() == Result::Ok && lifetime->visit(record, &seen) == Result::InsufficientWork &&
        lifetime->capacityDiagnostic().stage == CpuRibbonCapacityStage::Geometry && source.captures == 2);
    assert(lifetime->grow(limits()) == Result::Ok &&
        lifetime->retryGeometry() == Result::Ok &&
        lifetime->visit(record, &seen) == Result::Ok &&
        seen.paths == 1 && seen.vertices == 4 && seen.firstX == 2 && seen.lastX == 3 &&
        source.captures == 2);
    const auto revision = seen.revision;
    assert(lifetime->maintain() == Result::Ok &&
        lifetime->visit(record, &seen) == Result::Ok && seen.revision == revision &&
        source.captures == 2);
    source.retired = true;
    assert(lifetime->maintain() == Result::InvalidHandle &&
        lifetime->visit(record, &seen) == Result::InvalidHandle);
}

struct ChainAlphaCheck final {
    CpuRibbonLifetime* lifetime = nullptr;
    std::size_t budget = 0, calls = 0, count = 0;
    std::uint64_t epoch = 0;
    std::array<std::uint64_t, 3> ids{};
    std::array<double, 3> alpha{};
    Result reentrant = Result::Ok;
};

Result readChainAlpha(void* context, const CpuTopologyChainFrame& frame) noexcept
{
    auto& output = *static_cast<ChainAlphaCheck*>(context);
    ++output.calls;
    output.reentrant = output.lifetime->maintain();
    if (frame.chain.nodeCount > output.ids.size())
    {
        return Result::InsufficientWork;
    }
    auto styles = std::array<RibbonStyle, 3>{};
    auto alignment = std::array<std::size_t, 3>{};
    auto count = std::size_t{};
    auto status = alignCpuRibbonStyles(frame.domain, frame.chain.nodes, frame.chain.nodeCount,
        frame.particles, frame.particleCount, 1, alignment.data(), alignment.size(),
        styles.data(), styles.size(), count);
    if (status != Result::Ok)
    {
        return status;
    }
    auto input = std::array<double, 3>{};
    auto result = std::array<double, 3>{};
    auto neighbors = std::array<std::size_t, 8>{};
    for (auto index = std::size_t{}; index < count; ++index)
    {
        input[index] = styles[index].color[3];
    }
    auto written = std::size_t{};
    status = propagateNeighbors(frame.chain, input.data(), count, Direction::Either, true, 7,
        Aggregate::Average, false, EmptyNeighbors::KeepInput, output.budget,
        neighbors.data(), neighbors.size(), result.data(), result.size(), written);
    if (status != Result::Ok)
    {
        return status;
    }
    output.count = written;
    output.epoch = frame.epoch;
    for (auto index = std::size_t{}; index < written; ++index)
    {
        output.ids[index] = styles[index].ref.particle;
        output.alpha[index] = result[index];
    }
    return Result::Ok;
}

void sharedChainAttributeRead(bool child)
{
    auto source = FakeSource{};
    source.identity = identity(child);
    for (auto id = 1u; id <= 3; ++id)
    {
        source.birth(id, id - 1);
        source.live(id, id - 1, 1, 1);
    }
    for (auto& particle : source.particles)
    {
        particle.color[3] = particle.id == 1 ? 0.2 : particle.id == 2 ? 0.4 : 0.8;
    }
    auto bounded = limits();
    bounded.paths = bounded.pathIndices = bounded.points = bounded.vertices = bounded.indices = 0;
    auto lifetime = std::shared_ptr<CpuRibbonLifetime>{};
    assert(CpuRibbonLifetime::createUnmanagedForTesting(source, 7, bounded, lifetime) == Result::Ok);
    auto first = lifetime->attach();
    auto second = lifetime->attach();
    auto read = ChainAlphaCheck{lifetime.get(), 9};
    assert(first.visitChain(readChainAlpha, &read) == Result::NotReady && read.calls == 0);
    assert(lifetime->visitChain(nullptr, nullptr) == Result::InvalidArgument);
    assert(lifetime->maintain() == Result::Ok && source.captures == 1);
    assert(first.visitChain(readChainAlpha, &read) == Result::Ok && read.reentrant == Result::Busy);
    assert(read.count == 3 && read.epoch == 1 && read.ids[0] == 1 && read.ids[1] == 2 &&
        read.ids[2] == 3 && std::abs(read.alpha[0] - 0.4) < 1e-12 &&
        std::abs(read.alpha[1] - 0.5) < 1e-12 && std::abs(read.alpha[2] - 0.4) < 1e-12);
    auto other = ChainAlphaCheck{lifetime.get(), 9};
    assert(second.visitChain(readChainAlpha, &other) == Result::Ok && source.captures == 1 &&
        other.epoch == read.epoch && other.alpha == read.alpha);
    auto insufficient = ChainAlphaCheck{lifetime.get(), 8};
    assert(second.visitChain(readChainAlpha, &insufficient) == Result::InstructionBudgetExceeded &&
        insufficient.count == 0);
    source.pending = 1;
    assert(first.visitChain(readChainAlpha, &read) == Result::Busy);
    source.pending = 0;
    ++source.currentEpoch;
    const auto oldCalls = read.calls;
    assert(first.visitChain(readChainAlpha, &read) == Result::NotReady && read.calls == oldCalls);
    source.death(2);
    source.birth(4, 3);
    source.nodes.clear();
    source.particles.clear();
    source.live(1, 0, 1, 1);
    source.live(3, 2, 1, 1);
    source.live(4, 3, 1, 1);
    for (auto& particle : source.particles)
    {
        particle.color[3] = particle.id == 1 ? 0.2 : particle.id == 3 ? 0.8 : 0.6;
    }
    assert(lifetime->maintain() == Result::Ok && source.captures == 2);
    read = ChainAlphaCheck{lifetime.get(), 6};
    assert(first.visitChain(readChainAlpha, &read) == Result::Ok && read.epoch == 2 &&
        read.ids[0] == 1 && read.ids[1] == 3 && read.ids[2] == 4 &&
        std::abs(read.alpha[0] - 0.2) < 1e-12 &&
        std::abs(read.alpha[1] - 0.6) < 1e-12 &&
        std::abs(read.alpha[2] - 0.8) < 1e-12);
    source.retired = true;
    assert(first.visitChain(readChainAlpha, &read) == Result::InvalidHandle);
    second.detach();
    assert(second.visitChain(readChainAlpha, &read) == Result::InvalidHandle);
}

struct AlphaOperationCheck final {
    CpuTopologyAlphaOperation operation{};
    std::array<std::size_t, 3> alignment{};
    std::array<std::size_t, 8> neighbors{};
    std::array<double, 3> input{}, result{};
    std::array<CpuParticleSnapshot, 3> output{};
    std::size_t written = 91;
    bool overlap = false;
};

Result evaluateAlpha(void* context, const CpuTopologyChainFrame& frame) noexcept
{
    auto& test = *static_cast<AlphaOperationCheck*>(context);
    auto workspace = CpuTopologyAlphaWorkspace{test.alignment.data(), test.alignment.size(),
        test.neighbors.data(), test.neighbors.size(), test.input.data(),
        test.overlap ? test.input.data() : test.result.data(), test.input.size()};
    return evaluateCpuTopologyAlpha(frame, test.operation, workspace,
        test.output.data(), test.output.size(), test.written);
}

void explicitAlphaOperation()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    for (auto id = 1u; id <= 3; ++id)
    {
        source.birth(id, id - 1);
        source.live(id, id - 1, id, id * 0.1);
    }
    for (auto& particle : source.particles)
    {
        particle.color[3] = particle.id == 1 ? 0.2 : particle.id == 2 ? 0.4 : 0.8;
    }
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 1, limits(), owner) == Result::Ok);
    assert(owner->maintain() == Result::Ok);
    auto test = AlphaOperationCheck{};
    test.output[0].id = 777;
    assert(owner->visitChain(evaluateAlpha, &test) == Result::InvalidArgument &&
        test.written == 91 && test.output[0].id == 777);
    test.operation = {CpuTopologyScalarSource::ParticleAlpha, CpuTopologyScalarDestination::SpriteAlpha,
        Direction::Either, Aggregate::Average, EmptyNeighbors::KeepInput, 1, 9, CpuTopologySelf::Exclude};
    assert(owner->visitChain(evaluateAlpha, &test) == Result::Ok && test.written == 3);
    assert(test.output[0].id == 3 && test.output[1].id == 2 && test.output[2].id == 1);
    assert(std::abs(test.output[0].color[3] - 0.4) < 1e-12 &&
        std::abs(test.output[1].color[3] - 0.5) < 1e-12 &&
        std::abs(test.output[2].color[3] - 0.4) < 1e-12 &&
        test.output[0].color[0] == source.particles[0].color[0] &&
        test.output[0].size[0] == source.particles[0].size[0]);
    test.written = 91;
    test.output[0].id = 777;
    test.operation.budget = 8;
    assert(owner->visitChain(evaluateAlpha, &test) == Result::InstructionBudgetExceeded &&
        test.written == 91 && test.output[0].id == 777);
    test.operation.budget = 9;
    test.operation.direction = Direction::Incoming;
    assert(owner->visitChain(evaluateAlpha, &test) == Result::Ok &&
        std::abs(test.output[0].color[3] - 0.4) < 1e-12 &&
        std::abs(test.output[1].color[3] - 0.2) < 1e-12 &&
        std::abs(test.output[2].color[3] - 0.2) < 1e-12);
    test.operation.empty = EmptyNeighbors::Error;
    test.written = 91;
    test.output[0].id = 777;
    assert(owner->visitChain(evaluateAlpha, &test) == Result::InvalidArgument &&
        test.written == 91 && test.output[0].id == 777);
    test.operation.direction = Direction::Either;
    test.operation.empty = EmptyNeighbors::KeepInput;
    test.overlap = true;
    assert(owner->visitChain(evaluateAlpha, &test) == Result::InvalidArgument &&
        test.written == 91 && test.output[0].id == 777);
    test.overlap = false;
    test.operation.aggregate = Aggregate::Sum;
    assert(owner->visitChain(evaluateAlpha, &test) == Result::Ok);
    test.operation.self = CpuTopologySelf::Include;
    test.written = 91;
    test.output[0].id = 777;
    assert(owner->visitChain(evaluateAlpha, &test) == Result::InvalidArgument &&
        test.written == 91 && test.output[0].id == 777);
    test.operation.relation = 7;
    assert(owner->visitChain(evaluateAlpha, &test) == Result::InvalidArgument);
    ++source.currentEpoch;
    assert(owner->visitChain(evaluateAlpha, &test) == Result::NotReady);
    source.particles[0].color[3] = 1.1;
    assert(owner->maintain() == Result::Ok);
    test.operation.relation = 1;
    test.operation.aggregate = Aggregate::Average;
    test.operation.self = CpuTopologySelf::Exclude;
    assert(owner->visitChain(evaluateAlpha, &test) == Result::InvalidArgument &&
        test.written == 91 && test.output[0].id == 777);
}

void maintenanceCommitFailure()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.live(1, 0, 1, 1);
    source.failCommit = true;
    auto lifetime = std::shared_ptr<CpuRibbonLifetime>{};
    assert(CpuRibbonLifetime::createUnmanagedForTesting(source, 7, limits(), lifetime) == Result::Ok);
    assert(lifetime->maintain() == Result::NotReady && source.captures == 1 &&
        source.aborts == 1 && source.failure == Result::NotReady);
    assert(lifetime->capacityDiagnostic().stage == CpuRibbonCapacityStage::Commit &&
        !lifetime->capacityDiagnostic().growRetrySafe);
    assert(lifetime->maintain() == Result::NotReady && source.captures == 1 &&
        lifetime->grow(limits()) == Result::NotReady);
}

void maintainedProfileRebuild()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.birth(2, 1);
    source.live(1, 0, 1, 1);
    source.live(2, 1, 2, 1);
    auto bounded = limits();
    bounded.profileKeys = 1;
    bounded.preparedPoints = 8;
    auto lifetime = std::shared_ptr<CpuRibbonLifetime>{};
    assert(CpuRibbonLifetime::createUnmanagedForTesting(source, 7, bounded, lifetime) == Result::Ok);
    auto keys = std::array<RibbonProfileKey, 1>{};
    keys[0].value = 0.5;
    const auto profile = RibbonProfile{keys.data(), keys.size()};
    const auto sampling = RibbonProfileSampling{1, 1, 0};
    assert(lifetime->update(1, options(), RibbonMode::Cross, profile, sampling) == Result::Ok);
    auto before = Seen{};
    assert(lifetime->visit(record, &before) == Result::Ok && before.widths[0] == 0.5 &&
        before.mode == RibbonMode::Cross && before.vertices == 8 && before.indices == 12);
    source.pending = 7;
    assert(lifetime->maintain() == Result::Busy);
    source.pending = 0;
    auto recovered = Seen{};
    assert(lifetime->maintain() == Result::Ok && lifetime->visit(record, &recovered) == Result::Busy &&
        recovered.calls == 0 && lifetime->retryGeometry() == Result::NotReady && source.captures == 1);
    assert(lifetime->update(1, options(), RibbonMode::Cross, profile, sampling) == Result::Ok &&
        lifetime->visit(record, &recovered) == Result::Ok && recovered.mode == RibbonMode::Cross &&
        recovered.widths[0] == before.widths[0] && recovered.vertices == before.vertices &&
        recovered.indices == before.indices && recovered.revision > before.revision && source.captures == 1);
    ++source.currentEpoch;
    assert(lifetime->maintain() == Result::Ok && source.captures == 2);
    auto after = Seen{};
    assert(lifetime->visit(record, &after) == Result::NotReady &&
        lifetime->update(1, options(), RibbonMode::Cross, profile, sampling) == Result::Ok &&
        lifetime->visit(record, &after) == Result::Ok &&
        after.epoch != before.epoch && after.revision > recovered.revision &&
        after.mode == RibbonMode::Cross && after.vertices == before.vertices &&
        after.indices == before.indices && after.widths[0] == before.widths[0] && source.captures == 2);
}

void maintenanceReentrantAndNewEpochShortage()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.birth(2, 1);
    source.live(1, 0, 1, 1);
    source.live(2, 1, 1, 1);
    auto bounded = limits();
    bounded.events = 2;
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, bounded, owner) == Result::Ok);
    source.reenterOwner = owner.get();
    assert(owner->maintain() == Result::Ok && source.reenterResult == Result::Busy &&
        source.captures == 1 && source.aborts == 0 && !source.pending);
    source.reenterOwner = nullptr;
    assert(owner->update(1, options()) == Result::Ok);
    auto seen = Seen{};
    assert(owner->visit(record, &seen) == Result::Ok && seen.calls == 1);
    ++source.currentEpoch;
    for (auto id = 3u; id <= 5; ++id)
    {
        source.birth(id, id - 1);
        source.live(id, id - 1, 1, 1);
    }
    assert(owner->maintain() == Result::InsufficientWork && source.captures == 1 &&
        source.journal.size() == 3 && source.aborts == 0);
    const auto diagnostic = owner->capacityDiagnostic();
    assert(diagnostic.stage == CpuRibbonCapacityStage::Preflight &&
        diagnostic.cause == CpuRibbonCapacityCause::OwnerCapacity && diagnostic.growRetrySafe &&
        diagnostic.required.events == 3 && (diagnostic.shortages & CpuRibbonShortageEvents));
    assert(owner->visit(record, &seen) == Result::InsufficientWork && seen.calls == 1);
    bounded.events = 3;
    assert(owner->grow(bounded) == Result::Ok && owner->maintain() == Result::Ok &&
        source.captures == 2 && source.journal.empty() &&
        owner->visit(record, &seen) == Result::NotReady && seen.calls == 1 &&
        owner->update(1, options()) == Result::Ok &&
        owner->visit(record, &seen) == Result::Ok && seen.calls == 2);
}

void maintainedCrossProfileGeometryRetry()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.birth(2, 1);
    source.live(1, 0, 2, 1);
    source.live(2, 1, 2, 1);
    auto bounded = limits();
    bounded.profileKeys = 2;
    bounded.preparedPoints = 8;
    bounded.indices = 18;
    auto lifetime = std::shared_ptr<CpuRibbonLifetime>{};
    assert(CpuRibbonLifetime::createUnmanagedForTesting(source, 7, bounded, lifetime) == Result::Ok &&
        lifetime->maintain() == Result::Ok);
    auto keys = std::array<RibbonProfileKey, 2>{};
    keys[0].value = 0.5;
    keys[1].distance = 1;
    keys[1].value = 1;
    const auto profile = RibbonProfile{keys.data(), keys.size()};
    const auto sampling = RibbonProfileSampling{2, 1, 0};
    assert(lifetime->update(1, options(), RibbonMode::Cross, profile, sampling) == Result::InsufficientWork &&
        source.captures == 1 && source.aborts == 0);
    const auto diagnostic = lifetime->capacityDiagnostic();
    assert(diagnostic.stage == CpuRibbonCapacityStage::Geometry && diagnostic.growRetrySafe &&
        diagnostic.required.indices == 24);
    keys[0].value = 0;
    keys[1].value = 0;
    assert(lifetime->maintain() == Result::Ok &&
        lifetime->capacityDiagnostic().stage == CpuRibbonCapacityStage::Geometry);
    bounded.indices = 24;
    auto seen = Seen{};
    assert(lifetime->grow(bounded) == Result::Ok && lifetime->retryGeometry() == Result::Ok &&
        lifetime->visit(record, &seen) == Result::Ok && seen.mode == RibbonMode::Cross &&
        seen.vertices == 12 && seen.indices == 24 &&
        std::abs(seen.widths[0] - 1) < 1e-5 && std::abs(seen.widths[2] - 2) < 1e-5 &&
        source.captures == 1 && source.aborts == 0);
}

void waveUsesCapturedRootTime()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.birth(2, 0);
    source.live(1, 0, 1, 1);
    source.live(2, 1, 1, 1);
    auto bounded = limits();
    bounded.profileKeys = 1;
    bounded.preparedPoints = 8;
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    auto key = RibbonProfileKey{};
    const auto profile = RibbonProfile{&key, 1};
    const auto sampling = RibbonProfileSampling{1, 1, 999};
    const auto wave = RibbonWidthWave{1, 0, 1, .25};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, bounded, owner) == Result::Ok);
    auto first = Seen{};
    auto second = Seen{};
    assert(owner->update(1, options(), RibbonMode::Single, profile, sampling, wave) == Result::Ok &&
        owner->visit(record, &first) == Result::Ok && first.effectTime == 0 &&
        std::abs(first.widths[0] - 2) < 1e-5);
    ++source.currentEpoch;
    source.effectTime = .25;
    assert(owner->update(1, options(), RibbonMode::Single, profile, sampling, wave) == Result::Ok &&
        owner->visit(record, &second) == Result::Ok && second.effectTime == .25 &&
        std::abs(second.widths[0] - 1) < 1e-5 && second.centers == first.centers);
    const auto frozenRevision = second.revision;
    assert(owner->update(1, options(), RibbonMode::Single, profile, sampling, wave) == Result::Ok &&
        owner->visit(record, &second) == Result::Ok && second.revision == frozenRevision);
    source.retired = true;
    assert(owner->visit(record, &second) == Result::InvalidHandle);

    // A Spawnable instance domain samples its own scope-local clock (the
    // Host supplies the instance age), so a child wave is accepted.
    auto child = FakeSource{};
    child.identity = identity(true);
    child.birth(1, 0);
    child.live(1, 0, 1, 1);
    child.effectTime = .25;
    auto childOwner = std::unique_ptr<CpuRibbonOwner>{};
    auto childSeen = Seen{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(child, 7, bounded, childOwner) == Result::Ok &&
        childOwner->update(1, options(), RibbonMode::Single, profile, sampling, wave) == Result::Ok &&
        child.captures == 1 && childOwner->visit(record, &childSeen) == Result::Ok &&
        childSeen.effectTime == .25);
}
void trailUsesCapturedParticleHistory()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.live(1, 0, 1, 1);
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    auto bounded = limits();
    bounded.profileKeys = 32;
    bounded.preparedPoints = 32;
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, bounded, owner) == Result::Ok);
    assert(owner->configureTrail(2, 4, .1) == Result::Ok);
    assert(owner->maintain() == Result::Ok && source.captures == 1);
    ++source.currentEpoch;
    source.effectTime = 1;
    source.nodes.clear();
    source.particles.clear();
    source.live(1, 1, 2, .5);
    assert(owner->maintain() == Result::Ok && source.captures == 2);
    assert(owner->update(1, options(), RibbonMode::Single) == Result::Ok);
    auto seen = Seen{};
    assert(owner->visit(record, &seen) == Result::Ok && seen.paths == 1 &&
        seen.vertices == 4 && seen.firstX == 0 && seen.lastX == 1 &&
        std::abs(seen.widths[0] - 1) < 1e-5 &&
        std::abs(seen.widths[1] - 2) < 1e-5 && seen.firstRed == 1);
    auto key = RibbonProfileKey{};
    const auto profile = RibbonProfile{&key, 1};
    const auto sampling = RibbonProfileSampling{1, 1, 0};
    const auto wave = RibbonWidthWave{.5, 0, 0, .25};
    auto cross = Seen{};
    assert(owner->update(1, options(), RibbonMode::Cross, profile, sampling, wave) == Result::Ok &&
        owner->visit(record, &cross) == Result::Ok && cross.paths == 1 &&
        cross.vertices == 8 && cross.mode == RibbonMode::Cross &&
        std::abs(cross.widths[0] - 1.5) < 1e-5 &&
        std::abs(cross.widths[1] - 3) < 1e-5);
    assert(owner->grow(limits()) == Result::UnsupportedBinary);
    ++source.currentEpoch;
    source.effectTime = 2;
    source.death(1);
    source.nodes.clear();
    source.particles.clear();
    assert(owner->update(1, options(), RibbonMode::Single) == Result::Ok);
    seen = {};
    assert(owner->visit(record, &seen) == Result::Ok && seen.paths == 0 && seen.vertices == 0);

    auto child = FakeSource{};
    child.identity = identity(true);
    auto childOwner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(child, 7, limits(), childOwner) == Result::Ok);
    // Each Spawnable instance owner keeps its own Trail history.
    assert(childOwner->configureTrail(2, 4, .1) == Result::Ok);

    auto failure = FakeSource{};
    failure.identity = identity(false);
    failure.birth(1, 0);
    failure.live(1, 0, 1, 1);
    failure.failCommit = true;
    auto failedOwner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(failure, 7, limits(), failedOwner) == Result::Ok);
    assert(failedOwner->configureTrail(2, 4, .1) == Result::Ok);
    assert(failedOwner->maintain() == Result::NotReady && failure.aborts == 1);
    assert(failedOwner->update(1, options(), RibbonMode::Single) == Result::NotReady);
}

void trailConsecutiveDeathsDoNotReuseHistory()
{
    auto source = FakeSource{};
    source.identity = identity(false);
    source.birth(1, 0);
    source.birth(2, 2);
    source.live(1, 0, 1, 1);
    source.live(2, 2, 1, 1);
    auto owner = std::unique_ptr<CpuRibbonOwner>{};
    assert(CpuRibbonOwner::createUnmanagedForTesting(source, 7, limits(), owner) == Result::Ok);
    assert(owner->configureTrail(2, 4, .1) == Result::Ok);
    assert(owner->maintain() == Result::Ok);
    ++source.currentEpoch;
    source.effectTime = 1;
    source.nodes.clear();
    source.particles.clear();
    source.live(1, 1, 1, 1);
    source.live(2, 3, 1, 1);
    assert(owner->maintain() == Result::Ok);
    ++source.currentEpoch;
    source.effectTime = 2;
    source.death(1);
    source.death(2);
    source.birth(3, 10);
    source.nodes.clear();
    source.particles.clear();
    source.live(3, 10, 1, 1);
    assert(owner->update(1, options(), RibbonMode::Single) == Result::Ok);
    auto seen = Seen{};
    assert(owner->visit(record, &seen) == Result::Ok && seen.paths == 0 && seen.vertices == 0);
    ++source.currentEpoch;
    source.effectTime = 3;
    source.nodes.clear();
    source.particles.clear();
    source.live(3, 11, 1, 1);
    assert(owner->update(1, options(), RibbonMode::Single) == Result::Ok);
    seen = {};
    assert(owner->visit(record, &seen) == Result::Ok && seen.paths == 1 &&
        seen.vertices == 4 && seen.firstX == 10 && seen.lastX == 11);
}
}

int main()
{
    lifetime(false);
    lifetime(true);
    crossModeAndQueue();
    crossCapacityAndRecovery();
    capacityDiagnostics();
    profiledOwner();
    waveUsesCapturedRootTime();
    profileKeyCapacity();
    profileOutputCapacityAndPathReset();
    growRetainsHistory();
    lifetimeAttachments();
    failures();
    geometryFailureDoesNotAbort();
    sameEpochRecoveryAfterInitialWidthFailure();
    invalidCaptureTimeAborts();
    styleFailureDoesNotAbort();
    reusedIdentity();
    invalidInputsSuppressAndRecover();
    unrepresentablePreparedDiagnostic();
    revisionExhaustionFailsClosed();
    maintainWithoutRenderer(false);
    maintainWithoutRenderer(true);
    sharedChainAttributeRead(false);
    sharedChainAttributeRead(true);
    explicitAlphaOperation();
    maintenanceCommitFailure();
    maintainedProfileRebuild();
    maintenanceReentrantAndNewEpochShortage();
    maintainedCrossProfileGeometryRetry();
    trailUsesCapturedParticleHistory();
    trailConsecutiveDeathsDoNotReuseHistory();
}
