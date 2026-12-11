#pragma once

#include "liberafx/LbSpawnableHost.h"
#include "liberafx/LbFormatVersions.h"
#include "liberafx/gpu/LbGpuGenerationEpoch.h"
#include "liberafx/gpu/LbGpuVerificationEvents.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>
#include <new>
#include <utility>

namespace liberafx::gpu {

// Private, bounded verification transaction, NOT a replacement for advance().
// Rebuilds an isolated REAL Host/VM from a bounded deterministic command log.
// Audited parameter-only clock/lifetime roots and one EXACT canonical lifecycle
// VM-pool fixture are replayable. No custom callbacks, child CPU/GPU worlds,
// I/O ports, debug hooks or arbitrary host mutations can enter this facade.
// Never replay a general author package. createRootControl admits only the
// explicitly audited root bytecode subset, with no callbacks/children/IO.
// Caller serializes all ordinary operations on the Host owner thread. Final
// destruction of this whitelisted portable CPU-only state may follow resource
// retirement on another thread, only after all CPU operations relinquish it.
// A prepared frame alone grants neither commit authority nor event publication.
class VerificationHostFrame final {
public:
    using Frame = std::shared_ptr<const VerificationHostFrame>;
    using Stamp = VerificationHostStamp;
    using EventCursor = VerificationEventCursor;
    ~VerificationHostFrame() = default;
    VerificationHostFrame(const VerificationHostFrame&) = delete;
    auto operator=(const VerificationHostFrame&) -> VerificationHostFrame& = delete;

    // Explicit synthetic ROOT fixture, never a fallback for an authored graph.
    // Canonical v11 host Effect Time node, UUID ...49e6; output node UUID ...01.
    static auto clockFixture() -> SpawnablePackage
    {
        auto package = SpawnablePackage{};
        package.autoDestroyWhenIdle = false;
        auto& bytes = package.parentBytecode;
        bytes.resize(16 + 256 + 16 + 16 + 8 + 8, 0);
        const auto put = [&](std::size_t offset, std::uint32_t value)
        {
            for (auto index = 0u; index < 4; ++index)
            {
                bytes[offset + index] = std::uint8_t(value >> (index * 8));
            }
        };
        std::memcpy(bytes.data(), "LFXB", 4);
        bytes[4] = static_cast<std::uint8_t>(formatVersions::kLbVfxProgram); bytes[6] = 1; bytes[8] = 1; bytes[13] = 1;
        bytes[16 + 15] = 1; bytes[16 + 16] = 40; bytes[16 + 17] = 1; bytes[16 + 40] = 1;
        constexpr auto type = std::array<std::uint8_t, 16>{
            0xc9,0x82,0xe1,0xbe,0x8f,0x78,0x4d,0x28,0x9a,0x65,0x4f,0x4a,0xa4,0x52,0x49,0xe6};
        std::copy(type.begin(), type.end(), bytes.begin() + 16 + 24);
        put(16 + 44, UINT32_MAX);
        for (auto index = 0u; index < 4; ++index)
        {
            put(16 + 48 + index * 8, UINT32_MAX);
            put(16 + 208 + index * 4, UINT32_MAX);
        }
        std::memcpy(bytes.data() + 272, "LFEB", 4); bytes[276] = 1; put(284, 16);
        std::memcpy(bytes.data() + 288, "LFLE", 4); bytes[292] = 1; put(300, 16);
        std::memcpy(bytes.data() + 304, "LFTY", 4); bytes[308] = 1; bytes[310] = 8; bytes[312] = 1;
        return package;
    }

    // Explicit, fully owned lifecycle fixture. ONE audited constant-lifetime
    // VM pool, no child CPU/GPU programs, ports, captures, routes or callbacks.
    // This is NOT acceptance of general child packages.
    static auto eventFixture() -> SpawnablePackage
    {
        auto package = clockFixture();
        package.packageVersion = formatVersions::kLbSpawnablePackage;
        auto& root = package.parentBytecode;
        root.insert(root.begin() + 272, 256, 0);
        root[8] = 2;
        const auto put = [](auto& bytes, std::size_t offset, std::uint32_t value)
        {
            for (auto index = 0u; index < 4; ++index)
            {
                bytes[offset + index] = std::uint8_t(value >> (index * 8));
            }
        };
        const auto offset = std::size_t{272};
        root[offset + 15] = 42;
        root[offset + 16] = 41;
        root[offset + 19] = 1;
        root[offset + 39] = 77;
        put(root, offset + 40, 1);
        put(root, offset + 44, UINT32_MAX);
        for (auto index = 0u; index < 4; ++index)
        {
            put(root, offset + 48 + index * 8, UINT32_MAX);
            put(root, offset + 208 + index * 4, UINT32_MAX);
        }
        root.resize(root.size() + 8, 0); // LFTY signal output/input types are empty.
        auto child = SpawnablePackageTemplate{};
        child.containerId[15] = 42;
        child.signalTypeId[15] = 77;
        child.bytecode = clockFixture().parentBytecode;
        auto& bytes = child.bytecode;
        std::fill(bytes.begin() + 16, bytes.begin() + 272, 0);
        bytes[31] = 1;
        bytes[32] = 1; bytes[33] = 1; // Constant scalar.
        put(bytes, 16 + 24, UINT32_MAX);
        put(bytes, 16 + 28, UINT32_MAX);
        put(bytes, 16 + 112, UINT32_MAX);
        // IEEE binary64 0.25, serialized little endian on every host.
        const auto lifetime = std::uint64_t{0x3fd0000000000000};
        for (auto index = 0u; index < 8; ++index)
        {
            bytes[16 + 32 + index] = std::uint8_t(lifetime >> (index * 8));
        }
        bytes[312] = 1; bytes[313] = 1; bytes[314] = 1;
        auto lifecycle = SpawnablePackageLifecycle{};
        lifecycle.lifeNodeId = std::array<std::uint8_t, 16>{};
        (*lifecycle.lifeNodeId)[15] = 1;
        child.lifecycle = lifecycle;
        package.templates.push_back(std::move(child));
        return package;
    }

    static auto create(SpawnablePackage package, double time, double delta, Frame& output,
        std::uint64_t inputRevision = 1, bool rootControl = false) -> Result
    {
        if (inputRevision == 0 || inputRevision > INT64_MAX)
        {
            return Result::NotReady;
        }
        try
        {
            if (!supported(package) || (rootControl &&
                (!package.templates.empty() || package.autoDestroyWhenIdle || package.dynamicEmissionKeepAlive)))
            {
                return Result::NotReady;
            }
            auto context = std::make_shared<Context>();
            if (context->generation == 0)
            {
                return Result::NotReady;
            }
            context->package = std::move(package);
            context->rootControl = rootControl;
            return evaluate(context, {{Operation::Advance, time, delta}}, {}, 1, inputRevision, 0, output);
        }
        catch (const std::bad_alloc&)
        {
            return Result::InsufficientWork;
        }
    }

    // Supplied authored root bytecode is copied; no ordinary live Host is
    // borrowed/rewound. GPU simulation remains owned by the adapter cohort.
    static auto createRootControl(const std::uint8_t* bytes, std::size_t count,
        Frame& output, std::uint64_t revision) -> Result
    {
        if (!bytes || count == 0 || count > 1024 * 1024)
        {
            return Result::InvalidArgument;
        }
        try
        {
            auto package = SpawnablePackage{};
            package.packageVersion = formatVersions::kLbSpawnablePackage;
            package.autoDestroyWhenIdle = false; // Explicit root-control ABI contract.
            package.parentBytecode.assign(bytes, bytes + count);
            auto candidate = Frame{};
            const auto result = create(std::move(package), 0, 0, candidate, revision, true);
            if (result != Result::Ok)
            {
                return result;
            }
            if (!candidate->rootControlEventsReady())
            {
                return Result::NotReady;
            }
            output = std::move(candidate);
            return Result::Ok;
        }
        catch (const std::bad_alloc&)
        {
            return Result::InsufficientWork;
        }
    }

    static auto prepare(const Frame& expected, double time, double delta, double scale,
        bool naturalEnd, Frame& output, std::uint64_t inputRevision = 1, bool forceRoot = false,
        bool lifecyclePulse = false) -> Result
    {
        if (!expected || !expected->isCurrent() || expected->terminal_)
        {
            return Result::NotReady;
        }
        if (expected->rootControl() && (scale != 1 || naturalEnd || lifecyclePulse))
        {
            return Result::NotReady;
        }
        if (lifecyclePulse && (forceRoot || naturalEnd || !expected->eventScenario()))
        {
            return Result::NotReady;
        }
        if (forceRoot && (naturalEnd || delta != 0 || time != expected->clock().realTime ||
                scale != 1 || expected->clock().timeScale != 1 || !expected->emissionOpen()))
        {
            return Result::NotReady; // Only a zero-time terminal control frame.
        }
        if (expected->pendingEvents() != 0 || expected->events_.inFlight())
        {
            return Result::Busy;
        }
        if (inputRevision == 0 || inputRevision > INT64_MAX ||
            inputRevision < expected->stamp_.inputRevision || expected->stamp_.revision == INT64_MAX)
        {
            return Result::NotReady;
        }
        try
        {
            const auto extra = std::size_t{1} + (scale != expected->clock().timeScale ? 1 : 0) +
                (naturalEnd ? 1 : 0) + (forceRoot ? 1 : 0) + (lifecyclePulse ? 1 : 0);
            if (expected->commands_.size() > 256 - extra)
            {
                return Result::InsufficientWork;
            }
            auto commands = expected->commands_;
            commands.reserve(256);
            if (scale != expected->clock().timeScale)
            {
                commands.push_back({Operation::Scale, scale, 0});
            }
            commands.push_back({Operation::Advance, time, delta});
            if (lifecyclePulse)
            {
                commands.push_back({Operation::LifecyclePulse, 0, 0});
            }
            if (naturalEnd)
            {
                commands.push_back({Operation::NaturalEnd, 0, 0});
            }
            if (forceRoot)
            {
                commands.push_back({Operation::ForceRoot, 0, 0});
            }
            return evaluate(expected->context_, std::move(commands), expected->identity_,
                expected->stamp_.revision + 1, inputRevision, expected->commands_.size(), output);
        }
        catch (const std::bad_alloc&)
        {
            return Result::InsufficientWork;
        }
    }

    auto isCurrent() const noexcept -> bool { return scope_.isCurrent(); }
    auto terminal() const noexcept -> bool { return terminal_; }
    auto rootControl() const noexcept -> bool { return context_->rootControl; }
    auto rootControlEventsReady() const noexcept -> bool
    {
        return rootControl() && (terminal_ ? auditedTerminalEvent() :
            (emissionOpen() && events().empty() && pendingEvents() == 0 && !events_.inFlight()));
    }
    auto eventScenario() const noexcept -> bool { return context_->package.templates.size() == 1; }
    auto isPreparedFrom(const Frame& expected) const noexcept -> bool
    {
        return isCurrent() && expected && expected->isCurrent() && context_ == expected->context_ &&
            expectedIdentity_ == expected->identity_;
    }
    // Logical cancellation only. Physical source-frame retirement MUST NOT call this.
    void cancelScope() const noexcept { context_->scope->close(); }
    auto clock() const noexcept -> EffectTimeSnapshot { return host_->timeSnapshot(); }
    auto emissionOpen() const -> bool
    {
        auto end = double{};
        return isCurrent() && !terminal_ && host_->scopeEmissionEnd({}, end) == Result::Ok && end > clock().effectTime;
    }
    auto rootValue(const std::uint8_t id[16], double values[4], std::uint8_t& width) const -> Result
    {
        return isCurrent() && !terminal_ ? host_->rootValue(id, values, width) : Result::NotReady;
    }
    auto events() const noexcept -> const std::vector<SpawnableHostEvent>& { return events_.data(); }
    auto stamp() const noexcept -> Stamp { return stamp_; }
    auto pendingEvents() const noexcept -> std::size_t { return events_.pending(); }

    // Pull-only, owner-thread API. The adapter MUST pass its current selected
    // Host, never an unpublished proposal or independently sampled old frame.
    // No application callback executes here. One claim must be ACKed before
    // another claim/prepare. Ambiguous delivery must cancelScope(), not retry.
    auto claimEvent(EventCursor& cursor, SpawnableHostEvent& event) const noexcept -> Result
    {
        return events_.claim(cursor, event);
    }
    auto acknowledgeEvent(const EventCursor& cursor) const noexcept -> Result
    {
        return events_.acknowledge(cursor);
    }

    // CPU-side FINAL preflight, not GPU completion proof. The adapter must
    // already have read the REAL receipt/selector after its actual GPU fence,
    // and derived expectedReceipt from source particles, scope and nonce.
    auto validatePublication(const Frame& expected, std::uint64_t currentInputRevision,
        std::uint32_t sourceSelector, const std::array<std::uint32_t, 9>& actualReceipt,
        const std::array<std::uint32_t, 9>& expectedReceipt, std::uint32_t targetSelector) const noexcept -> Result
    {
        // Zero is the empty adapter bootstrap; its GPU source descriptor is 2.
        const auto recordedSource = sourceSelector == 0 ? 2u : sourceSelector;
        const auto scope = std::uint64_t(actualReceipt[1]) | (std::uint64_t(actualReceipt[2]) << 32);
        const auto nonce = std::uint64_t(actualReceipt[7]) | (std::uint64_t(actualReceipt[8]) << 32);
        if (rootControl() || !isPreparedFrom(expected) || expected->terminal_ ||
            (terminal_ ? !auditedTerminalEvent() : (!emissionOpen() || !auditedProgressEvents())) ||
            expected->pendingEvents() != 0 || expected->events_.inFlight() ||
            stamp_.revision != expected->stamp_.revision + 1 ||
            currentInputRevision != stamp_.inputRevision || currentInputRevision == 0 ||
            actualReceipt != expectedReceipt || actualReceipt[0] != 1 ||
            (terminal_ && actualReceipt[5] != 0) ||
            scope == 0 || scope > INT64_MAX || nonce == 0 || nonce > INT64_MAX ||
            (actualReceipt[4] & 0x80000000u) != 0 || actualReceipt[6] != recordedSource ||
            (recordedSource >> 1u) == 0 ||
            (recordedSource >> 1u) == 0x7fffffffu ||
            targetSelector != ((((recordedSource >> 1u) + 1u) << 1u) | ((recordedSource & 1u) ^ 1u)))
        {
            return Result::NotReady;
        }
        return Result::Ok;
    }

private:
    VerificationHostFrame() = default;
    enum class Operation { Advance, Scale, NaturalEnd, ForceRoot, LifecyclePulse };
    struct Command { Operation kind; double first, second; };
    struct Context {
        SpawnablePackage package;
        bool rootControl = false;
        const std::uint64_t generation = allocateRecordedNonce();
        std::shared_ptr<GenerationEpoch> scope = std::make_shared<GenerationEpoch>();
    };
    std::shared_ptr<Context> context_;
    GenerationTicket scope_;
    std::unique_ptr<SpawnableHost> host_;
    std::vector<Command> commands_;
    VerificationEventBatch events_;
    Stamp stamp_;
    bool terminal_ = false;
    // Opaque identity does not retain previous Host/VMs or their frame chain.
    std::shared_ptr<const std::uint8_t> identity_ = std::make_shared<const std::uint8_t>(0);
    std::shared_ptr<const std::uint8_t> expectedIdentity_;

    auto auditedTerminalEvent() const noexcept -> bool
    {
        if (events().size() != 1 || pendingEvents() != 1 || events_.inFlight() ||
            clock().realDelta != 0 || clock().effectDelta != 0 || clock().timeScale != 1)
        {
            return false;
        }
        const auto& event = events()[0];
        return event.kind == SpawnableHostEventKind::ForceTerminated && event.instanceId == 0 &&
            event.seed == 0 && event.time == clock().effectTime &&
            std::all_of(std::begin(event.containerId), std::end(event.containerId), [](auto value) { return value == 0; }) &&
            std::all_of(std::begin(event.signalNodeId), std::end(event.signalNodeId), [](auto value) { return value == 0; });
    }

    auto auditedProgressEvents() const noexcept -> bool
    {
        if (events_.inFlight() || pendingEvents() != events().size())
        {
            return false; // No candidate claim/ACK before publication.
        }
        if (!eventScenario())
        {
            return events().empty();
        }
        for (const auto& event : events())
        {
            auto container = std::array<std::uint8_t, 16>{};
            container[15] = 42;
            if ((event.kind != SpawnableHostEventKind::Spawn && event.kind != SpawnableHostEventKind::Stop &&
                    event.kind != SpawnableHostEventKind::Destroy) || event.instanceId == 0 ||
                !std::isfinite(event.time) || event.time < 0 || event.time > clock().effectTime ||
                std::memcmp(event.containerId, container.data(), 16) != 0 ||
                !std::all_of(std::begin(event.signalNodeId), std::end(event.signalNodeId), [](auto value) { return value == 0; }))
            {
                return false;
            }
        }
        return true;
    }

    static auto supported(const SpawnablePackage& package) -> bool
    {
        if (!package.cpuPrograms.empty() || !package.gameIoPorts.empty() ||
            !package.destroyRoutes.empty() || !package.signalRoutes.empty() || package.onStartNodeId ||
            package.onDestroyNodeId || package.hasDeferredSignals || package.hasChildDeferredSignals ||
            !package.rootRenderConfiguration.empty() || !package.rootGpuContainersJson.empty() ||
            !package.rootGpuProgramsJson.empty())
        {
            return false;
        }
        if (!package.templates.empty())
        {
            if (package.templates.size() != 1 || package.packageVersion != formatVersions::kLbSpawnablePackage ||
                package.autoDestroyWhenIdle || package.dynamicEmissionKeepAlive)
            {
                return false;
            }
            const auto canonical = eventFixture();
            const auto& child = package.templates[0];
            const auto& known = canonical.templates[0];
            return package.parentBytecode == canonical.parentBytecode &&
                child.containerId == known.containerId && child.signalTypeId == known.signalTypeId &&
                !child.parentContainerId && child.bytecode == known.bytecode &&
                child.renderConfiguration.empty() && child.gpuContainersJson.empty() && child.gpuProgramsJson.empty() &&
                child.cpuPrograms.empty() && !child.dynamicEmissionKeepAlive && child.inputs.empty() &&
                !child.outputs && !child.liveInputs && !child.capturedInputs && !child.signalInputs &&
                !child.signalOutputs && child.lifecycle && child.lifecycle->lifeNodeId == known.lifecycle->lifeNodeId &&
                !child.lifecycle->onStartNodeId && !child.lifecycle->ownerDestroyNodeId;
        }
        const auto& bytes = package.parentBytecode;
        if (bytes.size() < 16 || bytes.size() > 1024 * 1024 || std::memcmp(bytes.data(), "LFXB", 4) != 0 ||
            bytes[4] != formatVersions::kLbVfxProgram || bytes[5] != 0 || bytes[6] != 1 || bytes[7] != 0 ||
            bytes[12] != 0 || bytes[13] != 1 || bytes[14] != 0 || bytes[15] != 0)
        {
            return false;
        }
        auto count = std::uint32_t{};
        for (auto index = 0u; index < 4; ++index)
        {
            count |= std::uint32_t(bytes[8 + index]) << (index * 8);
        }
        if (count > 1024 || count > (bytes.size() - 16) / 256)
        {
            return false;
        }
        constexpr auto clockPrefix = std::array<std::uint8_t, 15>{
            0xc9,0x82,0xe1,0xbe,0x8f,0x78,0x4d,0x28,0x9a,0x65,0x4f,0x4a,0xa4,0x52,0x49};
        constexpr auto lifetimePrefix = std::array<std::uint8_t, 15>{
            0x4a,0x94,0xe8,0x82,0x39,0xe8,0x4e,0xfb,0x92,0xc7,0x18,0,0,0,0};
        for (auto index = 0u; index < count; ++index)
        {
            const auto* record = bytes.data() + 16 + index * 256;
            const auto* type = record + 24;
            const auto clock = std::memcmp(type, clockPrefix.data(), 15) == 0 && type[15] >= 0xe6 && type[15] <= 0xea;
            const auto lifetime = std::memcmp(type, lifetimePrefix.data(), 15) == 0 && type[15] >= 1 && type[15] <= 2;
            if (record[16] != 40 || (!clock && !lifetime))
            {
                return false;
            }
        }
        // Full malformed-bytecode/type validation remains in the real Host loader.
        return true;
    }

    static auto evaluate(const std::shared_ptr<Context>& context, std::vector<Command> commands,
        std::shared_ptr<const std::uint8_t> expectedIdentity, std::uint64_t revision,
        std::uint64_t inputRevision, std::size_t replayedCommands, Frame& output) -> Result
    {
        if (commands.size() > 256)
        {
            return Result::InsufficientWork;
        }
        auto candidate = std::shared_ptr<VerificationHostFrame>(new VerificationHostFrame);
        candidate->context_ = context;
        candidate->expectedIdentity_ = std::move(expectedIdentity);
        candidate->scope_ = captureGeneration(context->scope);
        candidate->stamp_ = {context->generation, revision, inputRevision, candidate->scope_.revision};
        if (!candidate->scope_.isCurrent())
        {
            return Result::NotReady;
        }
        // All event storage is reserved BEFORE evaluating the isolated Host.
        candidate->events_ = VerificationEventBatch(candidate->stamp_, candidate->scope_);
        auto options = SpawnableHostOptions{};
        options.eventCapacity = 256;
        options.maxActivePerTemplate = 4; // Whole candidate owns its bounded pool.
        auto result = SpawnableHost::create(context->package, options, candidate->host_);
        if (result != Result::Ok)
        {
            return result;
        }
        auto commandIndex = std::size_t{};
        for (const auto& command : commands)
        {
            switch (command.kind)
            {
            case Operation::Advance: result = candidate->host_->advance(command.first, command.second); break;
            case Operation::Scale: result = candidate->host_->setTimeScale(command.first); break;
            case Operation::NaturalEnd: result = candidate->host_->requestNaturalEnd(); break;
            case Operation::ForceRoot:
                result = candidate->host_->forceTerminate({});
                candidate->terminal_ = result == Result::Ok;
                break;
            case Operation::LifecyclePulse:
            {
                auto id = std::array<std::uint8_t, 16>{};
                id[15] = 42;
                result = candidate->host_->dispatchSignal(id.data());
                break;
            }
            }
            if (result != Result::Ok)
            {
                return result; // Discard isolated Host; never repair or rewind the source.
            }
            auto event = SpawnableHostEvent{};
            while (candidate->host_->popEvent(event))
            {
                if (commandIndex < replayedCommands)
                {
                    continue; // Replay history never redelivers previously published events.
                }
                const auto appended = candidate->events_.append(event);
                if (appended != Result::Ok)
                {
                    return appended;
                }
            }
            ++commandIndex;
        }
        if (!candidate->isCurrent())
        {
            return Result::NotReady;
        }
        candidate->commands_ = std::move(commands);
        candidate->events_.seal();
        if (candidate->terminal_ && !candidate->auditedTerminalEvent())
        {
            return Result::NotReady;
        }
        output = std::move(candidate); // Prepared only; adapter's cohort exchange is the commit.
        return Result::Ok;
    }
};
} // namespace liberafx::gpu
