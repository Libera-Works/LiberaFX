// Private, portable fixture. This does not accept or expose an ordinary Host,
// engine resource, callback, or engine SDK type.
#include "LbCpuRibbonCpuConsumerInternal.h"
#include "liberafx/internal/LbCpuRibbonOffscreenFixture.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>

namespace {
using namespace liberafx;
using namespace liberafx::topology;

static_assert(sizeof(RenderVertex) == 9 * sizeof(float), "Unity fixture vertex ABI changed");
static_assert(offsetof(RenderVertex, uv) == 3 * sizeof(float), "Unity fixture UV ABI changed");
static_assert(offsetof(RenderVertex, color) == 5 * sizeof(float), "Unity fixture color ABI changed");

struct FixtureCopy final {
    std::array<RenderVertex, 1024> vertices{};
    std::array<std::uint32_t, 3072> indices{};
    std::size_t vertexCount = 0;
    std::size_t indexCount = 0;
};

struct FixtureRecord final {
    enum class TicketState { Empty, AdvanceReserved, Issued, Recording, Submitted };
    enum class Action { None, Stop, Force };
    struct Ticket final {
        std::uint64_t id = 0;
        TicketState state = TicketState::Empty;
        std::thread::id thread;
    };
    std::shared_ptr<CpuRibbonCpuConsumer> consumer;
    std::thread::id thread;
    SpawnableScope root{};
    std::array<std::uint8_t, 16> system{};
    std::array<Ticket, 16> tickets{};
    std::uint64_t nextTicket = 0, frame = 1;
    Action pending = Action::None, completed = Action::None;
    bool admission = true;
    bool busy = false;
    bool stopped = false;
    bool failed = false;
    bool replacementAttempted = false;
};

auto fixtureMutex = std::mutex{};
auto fixtureRecords = std::unordered_map<std::uint64_t, FixtureRecord>{};
auto fixtureSerial = std::uint64_t{};

struct Span final {
    std::uintptr_t begin = 0;
    std::uintptr_t end = 0;
};

auto makeSpan(const void* pointer, std::size_t count, std::size_t element,
    std::size_t alignment, Span& output) noexcept -> bool
{
    const auto start = reinterpret_cast<std::uintptr_t>(pointer);
    const auto max = (std::numeric_limits<std::uintptr_t>::max)();
    if (!pointer || start % alignment || count > max / element ||
        count * element > max - start)
    {
        return false;
    }
    output = {start, start + count * element};
    return true;
}

auto copyFixture(void* context, const CpuRibbonCpuStamp& stamp, RenderBatch batch) noexcept -> bool
{
    auto& output = *static_cast<FixtureCopy*>(context);
    if (!stamp.epoch || !stamp.geometryRevision || !stamp.copySerial ||
        batch.count != 1 || !batch.commands ||
        batch.commands[0].vertexCount < 4 || batch.commands[0].indexCount < 6 ||
        batch.commands[0].vertexCount > output.vertices.size() ||
        batch.commands[0].indexCount > output.indices.size())
    {
        return false;
    }
    const auto& command = batch.commands[0];
    output.vertexCount = command.vertexCount;
    output.indexCount = command.indexCount;
    std::copy_n(command.vertices, output.vertexCount, output.vertices.begin());
    std::copy_n(command.indices, output.indexCount, output.indices.begin());
    return true;
}
}

// CPU-copy acknowledgement only. The arrays are caller-owned and must remain
// valid for the duration of this call. Overlapping spans are rejected. On error
// their contents and counts are not a usable packet.
auto liberafx::topology::cpuRibbonFixtureCopy(const std::uint8_t* bytes, std::uint32_t byteCount,
    liberafx::RenderVertex* vertices, std::uint32_t vertexCapacity,
    std::uint32_t* indices, std::uint32_t indexCapacity,
    std::uint32_t* vertexCount, std::uint32_t* indexCount, std::uint64_t* handle) noexcept -> std::int32_t
{
    if (!bytes || !byteCount || !vertices || !indices || !vertexCount || !indexCount || !handle ||
        byteCount > 128u * 1024u * 1024u ||
        vertexCapacity < 1024 || indexCapacity < 3072)
    {
        return static_cast<std::int32_t>(liberafx::Result::InvalidArgument);
    }
    auto spans = std::array<Span, 6>{};
    if (!makeSpan(bytes, byteCount, 1, 1, spans[0]) ||
        !makeSpan(vertices, 1024, sizeof(*vertices), alignof(liberafx::RenderVertex), spans[1]) ||
        !makeSpan(indices, 3072, sizeof(*indices), alignof(std::uint32_t), spans[2]) ||
        !makeSpan(vertexCount, 1, sizeof(*vertexCount), alignof(std::uint32_t), spans[3]) ||
        !makeSpan(indexCount, 1, sizeof(*indexCount), alignof(std::uint32_t), spans[4]) ||
        !makeSpan(handle, 1, sizeof(*handle), alignof(std::uint64_t), spans[5]))
    {
        return static_cast<std::int32_t>(liberafx::Result::InvalidArgument);
    }
    for (auto first = std::size_t{}; first < spans.size(); ++first)
    {
        for (auto second = first + 1; second < spans.size(); ++second)
        {
            if (spans[first].begin < spans[second].end && spans[second].begin < spans[first].end)
            {
                return static_cast<std::int32_t>(liberafx::Result::InvalidArgument);
            }
        }
    }
    try
    {
        auto package = liberafx::SpawnablePackage{};
        auto status = liberafx::loadSpawnablePackage(bytes, byteCount, package);
        if (status != liberafx::Result::Ok || package.cpuPrograms.size() <= 24)
        {
            return static_cast<std::int32_t>(status == liberafx::Result::Ok
                ? liberafx::Result::InvalidBinary : status);
        }
        auto system = std::array<std::uint8_t, 16>{};
        std::copy_n(package.cpuPrograms.data() + 8, system.size(), system.data());
        package.autoDestroyWhenIdle = false;
        auto options = liberafx::SpawnableHostOptions{};
        options.cpuTopologyJournal = true;
        options.cpuTopologyJournalCapacityPerSystem = 1024;
        options.cpuTopologyRequireCoordinator = true;
        auto consumer = std::shared_ptr<liberafx::topology::CpuRibbonCpuConsumer>{};
        const auto limits = liberafx::topology::CpuRibbonLimits{1024, 256, 256, 8, 256, 512, 256, 1024, 3072};
        status = liberafx::topology::CpuRibbonCpuConsumer::create(
            std::move(package), options, 7, limits, 128, 1024, 3072, consumer);
        if (status != liberafx::Result::Ok)
        {
            return static_cast<std::int32_t>(status);
        }
        status = consumer->advance(0, 0);
        if (status == liberafx::Result::Ok)
        {
            status = consumer->advance(0, 0);
        }
        auto streams = std::array<liberafx::SpawnableCpuTopologyStream, 128>{};
        auto written = std::size_t{};
        auto required = std::size_t{};
        if (status == liberafx::Result::Ok)
        {
            status = consumer->copyStreams(streams.data(), streams.size(), written, required);
        }
        if (status != liberafx::Result::Ok)
        {
            return static_cast<std::int32_t>(status);
        }
        const auto root = std::find_if(streams.begin(), streams.begin() + written, [&](const auto& stream) {
            return stream.target.scope.kind == liberafx::SpawnableScopeKind::Effect &&
                std::equal(system.begin(), system.end(), stream.systemId);
        });
        if (root == streams.begin() + written)
        {
            return static_cast<std::int32_t>(liberafx::Result::NotReady);
        }
        const auto plane = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
        status = consumer->update(*root, 1, plane, liberafx::topology::RibbonMode::Single);
        if (status != liberafx::Result::Ok)
        {
            return static_cast<std::int32_t>(status);
        }
        auto copy = FixtureCopy{};
        auto draw = liberafx::DrawCommand{};
        draw.material.value = 1; // Verification command only; no engine asset is selected here.
        const auto result = consumer->consume(*root, draw, copyFixture, &copy);
        if (result.owner != liberafx::Result::Ok || result.queue != liberafx::RenderResult::Ok)
        {
            return static_cast<std::int32_t>(result.owner != liberafx::Result::Ok
                ? result.owner : liberafx::Result::NotReady);
        }
        auto id = std::uint64_t{};
        {
            auto lock = std::lock_guard<std::mutex>{fixtureMutex};
            if (fixtureSerial == (std::numeric_limits<std::uint64_t>::max)())
            {
                return static_cast<std::int32_t>(liberafx::Result::CounterOverflow);
            }
            id = ++fixtureSerial;
            auto record = FixtureRecord{};
            record.consumer = std::move(consumer);
            record.thread = std::this_thread::get_id();
            record.root = root->target.scope;
            record.system = system;
            fixtureRecords.emplace(id, std::move(record));
        }
        std::copy_n(copy.vertices.data(), copy.vertexCount, vertices);
        std::copy_n(copy.indices.data(), copy.indexCount, indices);
        *vertexCount = static_cast<std::uint32_t>(copy.vertexCount);
        *indexCount = static_cast<std::uint32_t>(copy.indexCount);
        *handle = id;
        return static_cast<std::int32_t>(liberafx::Result::Ok);
    }
    catch (...)
    {
        return static_cast<std::int32_t>(liberafx::Result::NotReady);
    }
}

namespace {
auto advanceFixtureCopy(std::uint64_t handle, std::uint64_t reserved, double at, double delta,
    RenderVertex* vertices, std::uint32_t vertexCapacity, std::uint32_t* indices,
    std::uint32_t indexCapacity, std::uint32_t* vertexCount, std::uint32_t* indexCount,
    std::uint64_t* frame) noexcept -> std::int32_t
{
    if (!vertices || !indices || !vertexCount || !indexCount || !frame ||
        vertexCapacity < 1024 || indexCapacity < 3072)
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    auto spans = std::array<Span, 5>{};
    if (!makeSpan(vertices, 1024, sizeof(*vertices), alignof(RenderVertex), spans[0]) ||
        !makeSpan(indices, 3072, sizeof(*indices), alignof(std::uint32_t), spans[1]) ||
        !makeSpan(vertexCount, 1, sizeof(*vertexCount), alignof(std::uint32_t), spans[2]) ||
        !makeSpan(indexCount, 1, sizeof(*indexCount), alignof(std::uint32_t), spans[3]) ||
        !makeSpan(frame, 1, sizeof(*frame), alignof(std::uint64_t), spans[4]))
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    for (auto first = std::size_t{}; first < spans.size(); ++first)
    {
        for (auto second = first + 1; second < spans.size(); ++second)
        {
            if (spans[first].begin < spans[second].end && spans[second].begin < spans[first].end)
            {
                return static_cast<std::int32_t>(Result::InvalidArgument);
            }
        }
    }
    try
    {
        auto consumer = std::shared_ptr<CpuRibbonCpuConsumer>{};
        auto system = std::array<std::uint8_t, 16>{};
        {
            auto lock = std::lock_guard<std::mutex>{fixtureMutex};
            const auto found = fixtureRecords.find(handle);
            if (found == fixtureRecords.end())
            {
                return static_cast<std::int32_t>(Result::InvalidHandle);
            }
            auto& record = found->second;
            if (record.thread != std::this_thread::get_id() || record.busy)
            {
                return static_cast<std::int32_t>(Result::Busy);
            }
            if (!record.admission || record.stopped || record.failed)
            {
                return static_cast<std::int32_t>(Result::NotReady);
            }
            if (reserved)
            {
                const auto reservedSlot = std::find_if(record.tickets.begin(), record.tickets.end(), [&](const auto& value) {
                    return value.id == reserved && value.state == FixtureRecord::TicketState::AdvanceReserved;
                });
                if (reservedSlot == record.tickets.end())
                {
                    return static_cast<std::int32_t>(Result::InvalidHandle);
                }
                if (std::any_of(record.tickets.begin(), record.tickets.end(), [](const auto& value) {
                    return value.state == FixtureRecord::TicketState::Issued ||
                        value.state == FixtureRecord::TicketState::Recording;
                }))
                {
                    return static_cast<std::int32_t>(Result::Busy);
                }
            }
            else if (std::any_of(record.tickets.begin(), record.tickets.end(), [](const auto& value) {
                return value.state == FixtureRecord::TicketState::AdvanceReserved;
            }))
            {
                return static_cast<std::int32_t>(Result::Busy);
            }
            if (record.frame == (std::numeric_limits<std::uint64_t>::max)())
            {
                record.admission = false;
                record.failed = true;
                return static_cast<std::int32_t>(Result::CounterOverflow);
            }
            record.busy = true;
            consumer = record.consumer;
            system = record.system;
        }
        auto status = consumer->advance(at, delta);
        auto streams = std::array<SpawnableCpuTopologyStream, 128>{};
        auto written = std::size_t{};
        auto required = std::size_t{};
        if (status == Result::Ok)
        {
            status = consumer->copyStreams(streams.data(), streams.size(), written, required);
        }
        auto root = streams.begin() + written;
        if (status == Result::Ok)
        {
            root = std::find_if(streams.begin(), streams.begin() + written, [&](const auto& stream) {
                return stream.target.scope.kind == SpawnableScopeKind::Effect &&
                    std::equal(system.begin(), system.end(), stream.systemId);
            });
            if (root == streams.begin() + written)
            {
                status = Result::NotReady;
            }
        }
        auto copy = FixtureCopy{};
        if (status == Result::Ok)
        {
            const auto plane = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
            status = consumer->update(*root, 1, plane, RibbonMode::Single);
        }
        if (status == Result::Ok)
        {
            auto draw = DrawCommand{};
            draw.material.value = 1;
            const auto delivery = consumer->consume(*root, draw, copyFixture, &copy);
            status = delivery.owner != Result::Ok ? delivery.owner :
                delivery.queue == RenderResult::Ok ? Result::Ok : Result::NotReady;
        }
        auto nextFrame = std::uint64_t{};
        {
            auto lock = std::lock_guard<std::mutex>{fixtureMutex};
            const auto found = fixtureRecords.find(handle);
            if (found == fixtureRecords.end())
            {
                return static_cast<std::int32_t>(Result::NotReady);
            }
            auto& record = found->second;
            record.busy = false;
            if (status != Result::Ok)
            {
                record.failed = true;
                record.admission = false;
                return static_cast<std::int32_t>(status);
            }
            nextFrame = ++record.frame;
            record.root = root->target.scope;
            if (reserved)
            {
                auto reservedSlot = std::find_if(record.tickets.begin(), record.tickets.end(), [&](const auto& value) {
                    return value.id == reserved && value.state == FixtureRecord::TicketState::AdvanceReserved;
                });
                if (reservedSlot == record.tickets.end())
                {
                    record.failed = true;
                    record.admission = false;
                    return static_cast<std::int32_t>(Result::NotReady);
                }
                reservedSlot->state = FixtureRecord::TicketState::Issued;
            }
        }
        std::copy_n(copy.vertices.data(), copy.vertexCount, vertices);
        std::copy_n(copy.indices.data(), copy.indexCount, indices);
        *vertexCount = static_cast<std::uint32_t>(copy.vertexCount);
        *indexCount = static_cast<std::uint32_t>(copy.indexCount);
        *frame = nextFrame;
        return static_cast<std::int32_t>(Result::Ok);
    }
    catch (...)
    {
        // A busy record remains pinned and rejects further work if an
        // unexpected exception interrupts an in-progress operation.
        return static_cast<std::int32_t>(Result::NotReady);
    }
}
}

auto liberafx::topology::cpuRibbonFixtureAdvanceCopy(std::uint64_t handle, double at, double delta,
    RenderVertex* vertices, std::uint32_t vertexCapacity, std::uint32_t* indices,
    std::uint32_t indexCapacity, std::uint32_t* vertexCount, std::uint32_t* indexCount,
    std::uint64_t* frame) noexcept -> std::int32_t
{
    return advanceFixtureCopy(handle, 0, at, delta, vertices, vertexCapacity, indices,
        indexCapacity, vertexCount, indexCount, frame);
}

auto liberafx::topology::cpuRibbonFixtureAdvanceReserved(std::uint64_t handle, std::uint64_t ticket,
    double at, double delta, RenderVertex* vertices, std::uint32_t vertexCapacity,
    std::uint32_t* indices, std::uint32_t indexCapacity, std::uint32_t* vertexCount,
    std::uint32_t* indexCount, std::uint64_t* frame) noexcept -> std::int32_t
{
    if (!ticket)
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    return advanceFixtureCopy(handle, ticket, at, delta, vertices, vertexCapacity, indices,
        indexCapacity, vertexCount, indexCount, frame);
}

namespace {
auto acquireFixtureTicket(std::uint64_t handle, std::uint64_t frame, bool reserveNext,
    std::uint64_t* ticket) noexcept -> std::int32_t
{
    if (!ticket || reinterpret_cast<std::uintptr_t>(ticket) % alignof(std::uint64_t))
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    try
    {
        auto lock = std::lock_guard<std::mutex>{fixtureMutex};
        const auto found = fixtureRecords.find(handle);
        if (found == fixtureRecords.end())
        {
            return static_cast<std::int32_t>(Result::InvalidHandle);
        }
        auto& record = found->second;
        if (record.thread != std::this_thread::get_id() || record.busy)
        {
            return static_cast<std::int32_t>(Result::Busy);
        }
        if (!record.admission || record.stopped || record.failed)
        {
            return static_cast<std::int32_t>(Result::NotReady);
        }
        if (frame && frame != record.frame)
        {
            return static_cast<std::int32_t>(Result::InvalidHandle);
        }
        if (std::any_of(record.tickets.begin(), record.tickets.end(), [](const auto& value) {
            return value.state == FixtureRecord::TicketState::AdvanceReserved;
        }))
        {
            return static_cast<std::int32_t>(Result::Busy);
        }
        auto slot = std::find_if(record.tickets.begin(), record.tickets.end(), [](const auto& value) {
            return value.state == FixtureRecord::TicketState::Empty;
        });
        if (slot == record.tickets.end())
        {
            return static_cast<std::int32_t>(Result::InsufficientWork);
        }
        if (record.nextTicket == (std::numeric_limits<std::uint64_t>::max)())
        {
            record.admission = false;
            record.failed = true;
            return static_cast<std::int32_t>(Result::CounterOverflow);
        }
        slot->id = ++record.nextTicket;
        slot->state = reserveNext ? FixtureRecord::TicketState::AdvanceReserved : FixtureRecord::TicketState::Issued;
        *ticket = slot->id;
        return static_cast<std::int32_t>(Result::Ok);
    }
    catch (...)
    {
        return static_cast<std::int32_t>(Result::NotReady);
    }
}
}

auto liberafx::topology::cpuRibbonFixtureAcquire(std::uint64_t handle, std::uint64_t* ticket) noexcept -> std::int32_t
{
    return acquireFixtureTicket(handle, 0, false, ticket);
}

auto liberafx::topology::cpuRibbonFixtureAcquireFrame(std::uint64_t handle, std::uint64_t frame,
    std::uint64_t* ticket) noexcept -> std::int32_t
{
    if (!frame)
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    return acquireFixtureTicket(handle, frame, false, ticket);
}

auto liberafx::topology::cpuRibbonFixtureReserveNext(std::uint64_t handle, std::uint64_t* ticket) noexcept -> std::int32_t
{
    return acquireFixtureTicket(handle, 0, true, ticket);
}

namespace {
enum class TicketOperation { Begin, Recorded, Abandon, Complete };
auto ticketOperation(std::uint64_t handle, std::uint64_t ticket, TicketOperation operation) noexcept -> std::int32_t
{
    try
    {
        auto lock = std::lock_guard<std::mutex>{fixtureMutex};
        const auto found = fixtureRecords.find(handle);
        if (found == fixtureRecords.end() || !ticket)
        {
            return static_cast<std::int32_t>(Result::InvalidHandle);
        }
        auto& record = found->second;
        auto slot = std::find_if(record.tickets.begin(), record.tickets.end(), [&](const auto& value) {
            return value.state != FixtureRecord::TicketState::Empty && value.id == ticket;
        });
        if (slot == record.tickets.end())
        {
            return static_cast<std::int32_t>(Result::InvalidHandle);
        }
        if (record.failed || record.busy)
        {
            return static_cast<std::int32_t>(Result::Busy);
        }
        switch (operation)
        {
        case TicketOperation::Begin:
            if (!record.admission || slot->state != FixtureRecord::TicketState::Issued)
            {
                return static_cast<std::int32_t>(Result::NotReady);
            }
            slot->state = FixtureRecord::TicketState::Recording;
            slot->thread = std::this_thread::get_id();
            break;
        case TicketOperation::Recorded:
            if (slot->state != FixtureRecord::TicketState::Recording || slot->thread != std::this_thread::get_id())
            {
                return static_cast<std::int32_t>(Result::NotReady);
            }
            slot->state = FixtureRecord::TicketState::Submitted;
            slot->thread = {};
            break;
        case TicketOperation::Abandon:
            if (record.thread != std::this_thread::get_id() ||
                (slot->state != FixtureRecord::TicketState::Issued &&
                    slot->state != FixtureRecord::TicketState::AdvanceReserved))
            {
                return static_cast<std::int32_t>(Result::NotReady);
            }
            *slot = {};
            break;
        case TicketOperation::Complete:
            if (record.thread != std::this_thread::get_id() || slot->state != FixtureRecord::TicketState::Submitted)
            {
                return static_cast<std::int32_t>(Result::NotReady);
            }
            *slot = {};
            break;
        }
        return static_cast<std::int32_t>(Result::Ok);
    }
    catch (...)
    {
        return static_cast<std::int32_t>(Result::NotReady);
    }
}

auto requestAction(std::uint64_t handle, FixtureRecord::Action requested) noexcept -> std::int32_t
{
    try
    {
        auto consumer = std::shared_ptr<CpuRibbonCpuConsumer>{};
        auto root = SpawnableScope{};
        auto action = FixtureRecord::Action::None;
        {
            auto lock = std::lock_guard<std::mutex>{fixtureMutex};
            const auto found = fixtureRecords.find(handle);
            if (found == fixtureRecords.end())
            {
                return static_cast<std::int32_t>(Result::InvalidHandle);
            }
            auto& record = found->second;
            if (record.thread != std::this_thread::get_id() || record.busy)
            {
                return static_cast<std::int32_t>(Result::Busy);
            }
            record.admission = false;
            if (record.failed)
            {
                return static_cast<std::int32_t>(Result::NotReady);
            }
            if (record.stopped)
            {
                return static_cast<std::int32_t>(
                    requested == FixtureRecord::Action::None || requested == record.completed
                        ? Result::Ok : Result::NotReady);
            }
            if (requested == FixtureRecord::Action::None)
            {
                requested = record.pending == FixtureRecord::Action::None ? FixtureRecord::Action::Stop : record.pending;
            }
            if (record.pending != FixtureRecord::Action::None && record.pending != requested)
            {
                return static_cast<std::int32_t>(Result::Busy);
            }
            record.pending = requested;
            if (std::any_of(record.tickets.begin(), record.tickets.end(), [](const auto& slot) {
                    return slot.state != FixtureRecord::TicketState::Empty;
                }))
            {
                return static_cast<std::int32_t>(Result::Busy);
            }
            record.busy = true;
            consumer = record.consumer;
            root = record.root;
            action = record.pending;
        }
        const auto status = action == FixtureRecord::Action::Force ? consumer->forceTerminate(root) : consumer->stop();
        {
            auto lock = std::lock_guard<std::mutex>{fixtureMutex};
            const auto found = fixtureRecords.find(handle);
            if (found == fixtureRecords.end())
            {
                return static_cast<std::int32_t>(Result::NotReady);
            }
            auto& record = found->second;
            record.busy = false;
            if (status == Result::Ok)
            {
                record.stopped = true;
                record.completed = action;
                record.pending = FixtureRecord::Action::None;
            }
            else
            {
                // An operation may have committed irreversibly. Never replay it.
                record.failed = true;
            }
        }
        return static_cast<std::int32_t>(status);
    }
    catch (...)
    {
        return static_cast<std::int32_t>(Result::NotReady);
    }
}
}

auto liberafx::topology::cpuRibbonFixtureBegin(std::uint64_t handle, std::uint64_t ticket) noexcept -> std::int32_t
{
    return ticketOperation(handle, ticket, TicketOperation::Begin);
}
auto liberafx::topology::cpuRibbonFixtureRecorded(std::uint64_t handle, std::uint64_t ticket) noexcept -> std::int32_t
{
    return ticketOperation(handle, ticket, TicketOperation::Recorded);
}
auto liberafx::topology::cpuRibbonFixtureAbandon(std::uint64_t handle, std::uint64_t ticket) noexcept -> std::int32_t
{
    return ticketOperation(handle, ticket, TicketOperation::Abandon);
}
auto liberafx::topology::cpuRibbonFixtureComplete(std::uint64_t handle, std::uint64_t ticket) noexcept -> std::int32_t
{
    return ticketOperation(handle, ticket, TicketOperation::Complete);
}
auto liberafx::topology::cpuRibbonFixtureClose(std::uint64_t handle) noexcept -> std::int32_t
{
    try
    {
        auto lock = std::lock_guard<std::mutex>{fixtureMutex};
        const auto found = fixtureRecords.find(handle);
        if (found == fixtureRecords.end())
        {
            return static_cast<std::int32_t>(Result::InvalidHandle);
        }
        auto& record = found->second;
        if (record.thread != std::this_thread::get_id() || record.busy)
        {
            return static_cast<std::int32_t>(Result::Busy);
        }
        record.admission = false;
        return static_cast<std::int32_t>(record.failed ? Result::NotReady : Result::Ok);
    }
    catch (...)
    {
        return static_cast<std::int32_t>(Result::NotReady);
    }
}
auto liberafx::topology::cpuRibbonFixtureStop(std::uint64_t handle) noexcept -> std::int32_t
{
    return requestAction(handle, FixtureRecord::Action::Stop);
}
auto liberafx::topology::cpuRibbonFixtureForce(std::uint64_t handle) noexcept -> std::int32_t
{
    return requestAction(handle, FixtureRecord::Action::Force);
}

auto liberafx::topology::cpuRibbonFixtureRestart(std::uint64_t oldHandle,
    const std::uint8_t* bytes, std::uint32_t byteCount,
    RenderVertex* vertices, std::uint32_t vertexCapacity, std::uint32_t* indices,
    std::uint32_t indexCapacity, std::uint32_t* vertexCount, std::uint32_t* indexCount,
    std::uint64_t* newHandle) noexcept -> std::int32_t
{
    const auto status = requestAction(oldHandle, FixtureRecord::Action::Stop);
    if (status != static_cast<std::int32_t>(Result::Ok) &&
        status != static_cast<std::int32_t>(Result::Busy))
    {
        return status;
    }
    try
    {
        auto lock = std::lock_guard<std::mutex>{fixtureMutex};
        const auto found = fixtureRecords.find(oldHandle);
        if (found == fixtureRecords.end())
        {
            return static_cast<std::int32_t>(Result::InvalidHandle);
        }
        auto& record = found->second;
        if (record.thread != std::this_thread::get_id() || record.busy || record.failed ||
            record.admission || (record.pending != FixtureRecord::Action::Stop &&
                (!record.stopped || record.completed != FixtureRecord::Action::Stop)))
        {
            return static_cast<std::int32_t>(Result::Busy);
        }
        if (record.replacementAttempted)
        {
            return static_cast<std::int32_t>(Result::NotReady);
        }
        record.replacementAttempted = true;
    }
    catch (...)
    {
        return static_cast<std::int32_t>(Result::NotReady);
    }
    return cpuRibbonFixtureCopy(bytes, byteCount, vertices, vertexCapacity, indices,
        indexCapacity, vertexCount, indexCount, newHandle);
}

auto liberafx::topology::cpuRibbonFixtureRelease(std::uint64_t handle) noexcept -> std::int32_t
{
    const auto stopped = requestAction(handle, FixtureRecord::Action::None);
    if (stopped != static_cast<std::int32_t>(Result::Ok))
    {
        return stopped;
    }
    try
    {
        auto consumer = std::shared_ptr<CpuRibbonCpuConsumer>{};
        {
            auto lock = std::lock_guard<std::mutex>{fixtureMutex};
            const auto found = fixtureRecords.find(handle);
            if (found == fixtureRecords.end())
            {
                return static_cast<std::int32_t>(Result::InvalidHandle);
            }
            auto& record = found->second;
            if (record.thread != std::this_thread::get_id() || record.busy)
            {
                return static_cast<std::int32_t>(Result::Busy);
            }
            record.busy = true;
            consumer = record.consumer;
        }
        const auto status = consumer->shutdown();
        {
            auto lock = std::lock_guard<std::mutex>{fixtureMutex};
            const auto found = fixtureRecords.find(handle);
            if (found == fixtureRecords.end())
            {
                return static_cast<std::int32_t>(Result::NotReady);
            }
            if (status == Result::Ok)
            {
                fixtureRecords.erase(found);
            }
            else
            {
                found->second.busy = false;
                found->second.failed = true;
            }
        }
        return static_cast<std::int32_t>(status);
    }
    catch (...)
    {
        return static_cast<std::int32_t>(Result::NotReady);
    }
}
