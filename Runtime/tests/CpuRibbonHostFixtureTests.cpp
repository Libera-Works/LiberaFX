#include "liberafx/LbCpuRibbonOwner.h"
#include "liberafx/internal/LbCpuSpriteTopologyFrameInternal.h"
#include "liberafx/internal/LbCpuRibbonOffscreenFixture.h"
#include "../Core/LbCpuRibbonPlaybackInternal.h"
#include "../Core/LbCpuRibbonCpuConsumerInternal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
using namespace liberafx;
using namespace liberafx::topology;

void require(bool condition, const char* message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

Result countPacket(void* context, const CpuRibbonPacket& packet) noexcept
{
    auto& calls = *static_cast<std::size_t*>(context);
    ++calls;
    return packet.pathCount && packet.vertexCount >= 4 && packet.indexCount >= 6
        ? Result::Ok : Result::InvalidBinary;
}

struct HostChainSeen final {
    std::uint64_t epoch = 0;
    std::size_t count = 0, calls = 0;
};

Result readHostChainAlpha(void* context, const CpuTopologyChainFrame& frame) noexcept
{
    auto& seen = *static_cast<HostChainSeen*>(context);
    auto styles = std::array<RibbonStyle, 256>{};
    auto alignment = std::array<std::size_t, 256>{};
    auto input = std::array<double, 256>{};
    auto output = std::array<double, 256>{};
    auto neighbors = std::array<std::size_t, 256>{};
    auto count = std::size_t{};
    auto result = alignCpuRibbonStyles(frame.domain, frame.chain.nodes, frame.chain.nodeCount,
        frame.particles, frame.particleCount, 1, alignment.data(), alignment.size(),
        styles.data(), styles.size(), count);
    if (result != Result::Ok)
    {
        return result;
    }
    for (auto index = std::size_t{}; index < count; ++index)
    {
        input[index] = styles[index].color[3];
    }
    auto written = std::size_t{};
    result = propagateNeighbors(frame.chain, input.data(), count, Direction::Either, true, 7,
        Aggregate::Average, false, EmptyNeighbors::KeepInput, 256 * 257,
        neighbors.data(), neighbors.size(), output.data(), output.size(), written);
    if (result != Result::Ok)
    {
        return result;
    }
    seen.epoch = frame.epoch;
    seen.count = written;
    ++seen.calls;
    return Result::Ok;
}

struct SharedHostSeen final {
    CpuRibbonPlayback* playback = nullptr;
    std::array<std::uint8_t, 16> system{};
    std::size_t count = 0, calls = 0;
    Result reentrant = Result::Ok;
};

Result readSharedHost(void* context, const SpawnableHost& host, const CpuTopologyChainFrame& frame) noexcept
{
    auto& seen = *static_cast<SharedHostSeen*>(context);
    if (host.timeSnapshot().effectTime != frame.effectTime)
    {
        return Result::InvalidHandle;
    }
    auto count = std::size_t{};
    auto result = host.cpuParticleCount(seen.system.data(), count);
    if (result != Result::Ok || count != frame.particleCount || count > 256)
    {
        return Result::InvalidHandle;
    }
    if (count)
    {
        auto particles = std::array<CpuParticleSnapshot, 256>{};
        auto timings = std::array<CpuParticleTiming, 256>{};
        auto written = std::size_t{};
        result = host.cpuParticleRead({}, seen.system.data(), 0, particles.data(), timings.data(),
            particles.size(), written);
        if (result != Result::Ok || written != count)
        {
            return Result::InvalidHandle;
        }
        for (auto index = std::size_t{}; index < count; ++index)
        {
            const auto& source = particles[index];
            const auto& retained = frame.particles[index];
            if (source.id != retained.id ||
                !std::equal(std::begin(source.position), std::end(source.position), retained.position) ||
                !std::equal(std::begin(source.color), std::end(source.color), retained.color) ||
                !std::equal(std::begin(source.size), std::end(source.size), retained.size))
            {
                return Result::InvalidHandle;
            }
        }
    }
    seen.reentrant = seen.playback->synchronize();
    seen.count = count;
    ++seen.calls;
    return Result::Ok;
}

Result verifySpriteAlpha(void* context, const SpawnableHost&, const CpuTopologyChainFrame& frame) noexcept
{
    const auto& captured = *static_cast<const internal::CpuSpriteTopologyFrame*>(context);
    if (!captured.valid || captured.epoch != frame.epoch || captured.count != frame.particleCount)
    {
        return Result::InvalidHandle;
    }
    for (auto index = std::size_t{}; index < captured.count; ++index)
    {
        const auto id = captured.hostParticles[index].id;
        auto expected = captured.hostParticles[index].color[3];
        for (auto edge = std::size_t{}; edge < frame.chain.edgeCount; ++edge)
        {
            const auto& value = frame.chain.edges[edge];
            if (value.relation != 1 || frame.chain.nodes[value.source].ref.particle != id)
            {
                continue;
            }
            const auto target = frame.chain.nodes[value.target].ref.particle;
            auto found = false;
            for (auto candidate = std::size_t{}; candidate < captured.count; ++candidate)
            {
                if (captured.hostParticles[candidate].id == target)
                {
                    expected = captured.hostParticles[candidate].color[3];
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                return Result::InvalidHandle;
            }
        }
        if (captured.particles[index].color[3] != expected)
        {
            return Result::InvalidHandle;
        }
    }
    return Result::Ok;
}

struct GeometrySeen final {
    std::uint64_t epoch = 0, revision = 0;
    double effectTime = 0, width = 0;
    std::size_t vertices = 0, indices = 0;
    RibbonMode mode = RibbonMode::Single;
    std::array<double, 3> start{}, end{};
};

Result recordGeometry(void* context, const CpuRibbonPacket& packet) noexcept
{
    if (packet.vertexCount < 4)
    {
        return Result::InvalidBinary;
    }
    auto& seen = *static_cast<GeometrySeen*>(context);
    seen.epoch = packet.epoch;
    seen.revision = packet.geometryRevision;
    seen.effectTime = packet.effectTime;
    seen.vertices = packet.vertexCount;
    seen.indices = packet.indexCount;
    seen.mode = packet.mode;
    const auto& left = packet.vertices[0];
    const auto& right = packet.vertices[1];
    const auto& lastLeft = packet.vertices[packet.vertexCount - 2];
    const auto& lastRight = packet.vertices[packet.vertexCount - 1];
    seen.start = {(left.x + right.x) / 2.0, (left.y + right.y) / 2.0, (left.z + right.z) / 2.0};
    seen.end = {(lastLeft.x + lastRight.x) / 2.0, (lastLeft.y + lastRight.y) / 2.0,
        (lastLeft.z + lastRight.z) / 2.0};
    const auto dx = static_cast<double>(right.x) - left.x;
    const auto dy = static_cast<double>(right.y) - left.y;
    const auto dz = static_cast<double>(right.z) - left.z;
    seen.width = std::sqrt(dx * dx + dy * dy + dz * dz);
    return Result::Ok;
}

struct PlaybackReentry final {
    CpuRibbonPlayback* playback = nullptr;
    Result nested = Result::Ok;
    Result nestedStop = Result::Ok;
    Result nestedForce = Result::Ok;
};

Result reenterDuringPlayback(void* context, const CpuRibbonPacket&) noexcept
{
    auto& state = *static_cast<PlaybackReentry*>(context);
    state.nested = state.playback->synchronize();
    state.nestedStop = state.playback->stop();
    state.nestedForce = state.playback->forceTerminate({});
    return Result::Ok;
}
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::cout << "SKIP: pass a compiler-produced root CPU fixture with at least two distinct live positions.\n";
        return 77;
    }
    try
    {
        auto file = std::ifstream(argv[1], std::ios::binary);
        require(file.good(), "Cannot read root CPU fixture.");
        const auto bytes = std::vector<std::uint8_t>{
            std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        auto package = SpawnablePackage{};
        require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok &&
                package.cpuPrograms.size() > 24, "Fixture has no root CPU system.");
        auto system = std::array<std::uint8_t, 16>{};
        std::copy_n(package.cpuPrograms.data() + 8, system.size(), system.data());
        package.autoDestroyWhenIdle = false;
        auto options = SpawnableHostOptions{};
        options.cpuTopologyJournal = true;
        options.cpuTopologyJournalCapacityPerSystem = 1024;
        options.cpuTopologyRequireCoordinator = true;
        auto descriptorCount = std::size_t{};
        const auto descriptors = cpuEmitterNodes(descriptorCount);
        auto rawHost = std::unique_ptr<SpawnableHost>{};
        auto legacyOptions = options;
        legacyOptions.cpuTopologyRequireCoordinator = false;
        require(SpawnableHost::create(package, legacyOptions, descriptors, descriptorCount, rawHost) == Result::Ok,
            "Cannot create legacy host.");
        auto host = std::shared_ptr<SpawnableHost>{std::move(rawHost)};
        auto target = SpawnableDebugTarget{};
        auto owner = std::unique_ptr<CpuRibbonOwner>{};
        auto limits = CpuRibbonLimits{1024, 256, 256, 8, 256, 512, 256, 1024, 3072};
        auto streamCount = std::size_t{};
        auto requiredStreams = std::size_t{};
        require(host->cpuTopologyStreams(nullptr, 0, streamCount, requiredStreams) == Result::NotReady,
            "Legacy host unexpectedly exposed strict topology streams.");
        require(host->debugTarget({}, target) == Result::Ok &&
                CpuRibbonOwner::createForHost(host, target, system.data(), 7, limits, owner) == Result::NotReady &&
                !owner && host->advance(0, 0) == Result::Ok,
            "Legacy host was accepted or damaged by strict owner creation.");
        host.reset();
        require(SpawnableHost::create(package, options, descriptors, descriptorCount, rawHost) == Result::Ok,
            "Cannot create journal host.");
        host = std::shared_ptr<SpawnableHost>{std::move(rawHost)};
        require(host->debugTarget({}, target) == Result::Ok && host->advance(0, 0) == Result::Ok,
            "Cannot start root CPU fixture.");
        require(host->cpuTopologyStreams(nullptr, 0, streamCount, requiredStreams) ==
                    Result::InsufficientWork && streamCount == 0 && requiredStreams > 0,
            "Topology stream sizing did not report all root systems.");
        auto streams = std::vector<SpawnableCpuTopologyStream>(requiredStreams);
        auto sentinel = SpawnableCpuTopologyStream{};
        sentinel.target.hostGeneration = 17;
        require(host->cpuTopologyStreams(&sentinel, 0, streamCount, requiredStreams) ==
                    Result::InsufficientWork && sentinel.target.hostGeneration == 17 &&
                streamCount == 0 && requiredStreams == streams.size() &&
                host->cpuTopologyStreams(streams.data(), streams.size(), streamCount, requiredStreams) ==
                    Result::Ok && streamCount == streams.size() && streamCount == requiredStreams,
            "Topology stream listing modified output on failure or was incomplete.");
        require(std::any_of(streams.begin(), streams.end(), [&](const auto& stream) {
                    return stream.target.hostGeneration == target.hostGeneration &&
                        stream.target.scope.kind == SpawnableScopeKind::Effect &&
                        std::equal(system.begin(), system.end(), stream.systemId);
                }),
            "Root CPU system identity was absent from topology stream listing.");
        require(host->cpuTopologyStreams(nullptr, 1, streamCount, requiredStreams) == Result::InvalidArgument &&
                host->cpuTopologyStreams(nullptr, 0, streamCount, streamCount) == Result::InvalidArgument,
            "Topology listing accepted invalid or overlapping count arguments.");
        auto captureHost = std::unique_ptr<SpawnableHost>{};
        auto captureTarget = SpawnableDebugTarget{};
        auto coordinator = CpuTopologyCoordinator{};
        require(SpawnableHost::create(package, options, descriptors, descriptorCount, captureHost) == Result::Ok &&
                captureHost->debugTarget({}, captureTarget) == Result::Ok &&
                captureHost->advance(0, 0) == Result::Ok &&
                captureHost->claimCpuTopologyCoordinator(captureTarget, system.data(), coordinator) == Result::Ok,
            "Cannot prepare outstanding capture listing test.");
        auto capturedEvents = std::vector<CpuParticleLifecycleEvent>(1024);
        auto capturedNodes = std::vector<Node>(256);
        auto eventCount = std::size_t{};
        auto nodeCount = std::size_t{};
        auto capturedEpoch = std::uint64_t{};
        auto token = std::uint64_t{};
        require(captureHost->captureCpuTopologyJournal(captureTarget, system.data(), coordinator,
                    capturedEvents.data(), capturedEvents.size(), eventCount, capturedNodes.data(),
                    capturedNodes.size(), nodeCount, capturedEpoch, token) == Result::Ok &&
                captureHost->cpuTopologyStreams(streams.data(), streams.size(), streamCount, requiredStreams) ==
                    Result::Busy && streamCount == 0 && requiredStreams == 0 &&
                captureHost->abortCpuTopologyJournal(captureTarget, system.data(), coordinator, token) == Result::Ok,
            "Outstanding capture did not block topology listing.");
        auto impossible = limits;
        impossible.events = (std::numeric_limits<std::size_t>::max)();
        require(CpuRibbonOwner::createForHost(host, target, system.data(), 7, impossible, owner) ==
                    Result::InsufficientWork && !owner &&
                CpuRibbonOwner::createForHost(host, target, system.data(), 7, limits, owner) == Result::Ok,
            "Failed owner construction leaked a reservation.");
        owner.reset();
        auto duplicate = std::unique_ptr<CpuRibbonOwner>{};
        require(CpuRibbonOwner::createForHost(host, target, system.data(), 7, limits, owner) == Result::Ok &&
                CpuRibbonOwner::createForHost(host, target, system.data(), 7, limits, duplicate) ==
                    Result::InvalidHandle && !duplicate,
            "Unused teardown did not release, or duplicate owner was accepted.");
        const auto plane = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
        require(owner->update(1, plane) == Result::Ok,
            "Fixture must have valid styles and at least two non-coincident live positions.");
        require(CpuRibbonOwner::createForHost(host, target, system.data(), 7, limits, duplicate) ==
                    Result::InvalidHandle && !duplicate,
            "A second owner was accepted after capture.");
        auto calls = std::size_t{};
        require(owner->visit(countPacket, &calls) == Result::Ok &&
                owner->visit(countPacket, &calls) == Result::Ok && calls == 2,
            "Two Draws could not use the same host capture.");
        auto chainSeen = HostChainSeen{};
        require(owner->visitChain(readHostChainAlpha, &chainSeen) == Result::Ok &&
                chainSeen.count >= 2 && chainSeen.epoch != 0 &&
                owner->visitChain(readHostChainAlpha, &chainSeen) == Result::Ok && chainSeen.calls == 2,
            "Shared Chain and same-capture particle alpha could not be read twice.");
        auto original = GeometrySeen{};
        auto wider = GeometrySeen{};
        require(owner->visit(recordGeometry, &original) == Result::Ok &&
                owner->update(2, plane) == Result::Ok &&
                owner->visit(recordGeometry, &wider) == Result::Ok &&
                wider.epoch == original.epoch && wider.revision > original.revision &&
                wider.effectTime == host->timeSnapshot().effectTime &&
                std::abs(wider.width - original.width * 2) < 1e-4 &&
                std::abs(wider.start[0] - original.start[0]) < 1e-4 &&
                std::abs(wider.start[1] - original.start[1]) < 1e-4 &&
                std::abs(wider.start[2] - original.start[2]) < 1e-4 &&
                std::abs(wider.end[0] - original.end[0]) < 1e-4 &&
                std::abs(wider.end[1] - original.end[1]) < 1e-4 &&
                std::abs(wider.end[2] - original.end[2]) < 1e-4,
            "Same-epoch width rebuild changed centers or did not publish a new geometry revision.");
        auto cross = GeometrySeen{};
        auto singleAgain = GeometrySeen{};
        require(owner->update(2, plane, RibbonMode::Cross) == Result::Ok &&
                owner->visit(recordGeometry, &cross) == Result::Ok &&
                cross.mode == RibbonMode::Cross && cross.epoch == wider.epoch &&
                cross.revision > wider.revision && cross.effectTime == wider.effectTime &&
                cross.vertices == wider.vertices * 2 && cross.indices == wider.indices * 2 &&
                owner->update(2, plane) == Result::Ok &&
                owner->visit(recordGeometry, &singleAgain) == Result::Ok &&
                singleAgain.mode == RibbonMode::Single && singleAgain.epoch == wider.epoch &&
                singleAgain.revision > cross.revision &&
                singleAgain.vertices == wider.vertices && singleAgain.indices == wider.indices,
            "Same-epoch Single/Cross rebuild did not share the strict capture.");
        auto profileLimits = limits;
        profileLimits.profileKeys = 2;
        profileLimits.preparedPoints = 1024;
        auto profileKeys = std::array<RibbonProfileKey, 2>{};
        profileKeys[0].value = 0.5;
        profileKeys[1].distance = 1;
        profileKeys[1].value = 1;
        const auto profile = RibbonProfile{profileKeys.data(), profileKeys.size()};
        const auto sampling = RibbonProfileSampling{1, 1, 0};
        auto profiled = GeometrySeen{};
        require(owner->grow(profileLimits) == Result::Ok &&
                owner->update(2, plane, RibbonMode::Single, profile, sampling) == Result::Ok &&
                owner->visit(recordGeometry, &profiled) == Result::Ok &&
                profiled.epoch == singleAgain.epoch && profiled.revision > singleAgain.revision &&
                std::abs(profiled.width - singleAgain.width * 0.5) < 1e-4,
            "Same-epoch static profile did not preserve the shared host capture.");
        auto waved = GeometrySeen{};
        const auto wave = RibbonWidthWave{1, 1, 1, .25};
        const auto ignoredCallerTime = RibbonProfileSampling{1, 1, 99};
        require(owner->update(2, plane, RibbonMode::Single, profile, ignoredCallerTime, wave) == Result::Ok &&
                owner->visit(recordGeometry, &waved) == Result::Ok &&
                waved.epoch == profiled.epoch && waved.revision > profiled.revision &&
                waved.effectTime == profiled.effectTime &&
                std::abs(waved.width - profiled.width * 2) < 1e-4 &&
                std::abs(waved.start[0] - profiled.start[0]) < 1e-4 &&
                std::abs(waved.start[1] - profiled.start[1]) < 1e-4 &&
                std::abs(waved.start[2] - profiled.start[2]) < 1e-4,
            "Wave did not use captured scope time or moved the particle center.");
        auto frozen = GeometrySeen{};
        require(owner->update(2, plane, RibbonMode::Single, profile, ignoredCallerTime, wave) == Result::Ok &&
                owner->visit(recordGeometry, &frozen) == Result::Ok &&
                frozen.revision == waved.revision && frozen.width == waved.width,
            "Same captured scope time changed the wave.");
        require(host->stop() == Result::Ok &&
                owner->visit(countPacket, &calls) == Result::InvalidHandle && calls == 2 &&
                owner->visitChain(readHostChainAlpha, &chainSeen) == Result::InvalidHandle &&
                chainSeen.calls == 2,
            "Stopped scope allowed old Ribbon geometry.");
        require(host->cpuTopologyStreams(streams.data(), streams.size(), streamCount, requiredStreams) ==
                   Result::Ok && streamCount == 0 && requiredStreams == 0,
            "Stopped root appeared as a live topology stream.");
        require(owner->retire() == Result::InvalidHandle, "Stopped owner retained a live coordinator.");

        auto noStreams = options;
        noStreams.cpuTopologyMaxStreamsPerEpoch = 0;
        require(SpawnableHost::create(package, noStreams, descriptors, descriptorCount, rawHost) == Result::Ok,
            "Cannot create stream-table fixture.");
        auto streamHost = std::shared_ptr<SpawnableHost>{std::move(rawHost)};
        auto streamLifetime = std::shared_ptr<CpuRibbonLifetime>{};
        require(streamHost->debugTarget({}, target) == Result::Ok &&
                streamHost->advance(0, 0) == Result::Ok &&
                CpuRibbonLifetime::createForHost(streamHost, target, system.data(), 7, limits, streamLifetime) ==
                    Result::Ok &&
                streamLifetime->update(1, plane, RibbonMode::Single) == Result::InsufficientWork,
            "Full stream table was not reported.");
        const auto streamDiagnostic = streamLifetime->capacityDiagnostic();
        require(streamDiagnostic.cause == CpuRibbonCapacityCause::HostStreamTableFull &&
                streamDiagnostic.stage == CpuRibbonCapacityStage::Inspect &&
                streamDiagnostic.countsValid && streamDiagnostic.streamCountsValid &&
                streamDiagnostic.streamsUsed == 0 && streamDiagnostic.streamCapacity == 0 &&
                streamDiagnostic.streamsRequired == 1 && streamDiagnostic.liveNodes >= 2 &&
                streamDiagnostic.pendingEvents >= 2 && !streamDiagnostic.growRetrySafe &&
                streamLifetime->update(1, plane, RibbonMode::Single) == Result::InsufficientWork &&
                streamHost->stop() == Result::Ok,
            "Stream exhaustion was mistaken for a growable owner shortage.");
        streamLifetime.reset();

        auto noJournalRoom = options;
        noJournalRoom.cpuTopologyJournalCapacityPerSystem = 0;
        require(SpawnableHost::create(package, noJournalRoom, descriptors, descriptorCount, rawHost) == Result::Ok,
            "Cannot create journal-overflow fixture.");
        auto failedHost = std::shared_ptr<SpawnableHost>{std::move(rawHost)};
        auto failedLifetime = std::shared_ptr<CpuRibbonLifetime>{};
        require(failedHost->debugTarget({}, target) == Result::Ok &&
                CpuRibbonLifetime::createForHost(failedHost, target, system.data(), 7, limits, failedLifetime) ==
                    Result::Ok && failedHost->advance(0, 0) == Result::InsufficientWork &&
                failedLifetime->update(1, plane, RibbonMode::Single) == Result::InsufficientWork,
            "Cannot reproduce the latched journal overflow.");
        const auto failedDiagnostic = failedLifetime->capacityDiagnostic();
        require(failedDiagnostic.cause == CpuRibbonCapacityCause::Unknown && !failedDiagnostic.countsValid &&
                !failedDiagnostic.streamCountsValid && !failedDiagnostic.growRetrySafe,
            "Latched journal overflow was mistaken for a full stream table or growable owner.");
        failedLifetime.reset();

        require(SpawnableHost::create(package, options, descriptors, descriptorCount, rawHost) == Result::Ok,
            "Cannot create shared lifetime fixture.");
        auto sharedHost = std::shared_ptr<SpawnableHost>{std::move(rawHost)};
        auto shared = std::shared_ptr<CpuRibbonLifetime>{};
        auto duplicateShared = std::shared_ptr<CpuRibbonLifetime>{};
        auto smallLimits = limits;
        smallLimits.edges = 0;
        require(sharedHost->debugTarget({}, target) == Result::Ok && sharedHost->advance(0, 0) == Result::Ok &&
                CpuRibbonLifetime::createForHost(sharedHost, target, system.data(), 7, smallLimits, shared) == Result::Ok &&
                CpuRibbonLifetime::createForHost(sharedHost, target, system.data(), 7, limits, duplicateShared) ==
                    Result::InvalidHandle && !duplicateShared &&
                shared->update(1, plane, RibbonMode::Single) == Result::InsufficientWork &&
                shared->grow(limits) == Result::Ok &&
                shared->update(1, plane, RibbonMode::Single) == Result::Ok,
            "Shared owner did not recover preflight capacity without losing the journal.");
        auto attached = shared->attach();
        auto beforeDetach = GeometrySeen{};
        require(attached.visit(recordGeometry, &beforeDetach) == Result::Ok,
            "Could not visit shared lifetime geometry.");
        attached.detach();
        auto afterDetach = shared->attach();
        auto sharedAgain = GeometrySeen{};
        require(attached.visit(recordGeometry, &sharedAgain) == Result::InvalidHandle &&
                afterDetach.visit(recordGeometry, &sharedAgain) == Result::Ok &&
                sharedAgain.revision == beforeDetach.revision && sharedAgain.epoch == beforeDetach.epoch &&
                sharedHost->stop() == Result::Ok &&
                afterDetach.visit(recordGeometry, &sharedAgain) == Result::InvalidHandle,
            "Renderer detach or scope stop mishandled the shared lifetime.");
        shared.reset();
        require(afterDetach.visit(recordGeometry, &sharedAgain) == Result::InvalidHandle,
            "Expired attachment retained the scope owner.");

        require(SpawnableHost::create(package, options, descriptors, descriptorCount, rawHost) == Result::Ok,
            "Cannot create maintenance fixture.");
        auto maintenanceHost = std::shared_ptr<SpawnableHost>{std::move(rawHost)};
        auto maintenance = std::shared_ptr<CpuRibbonLifetime>{};
        auto topologyLimits = limits;
        topologyLimits.paths = topologyLimits.pathIndices = topologyLimits.points = 0;
        topologyLimits.vertices = topologyLimits.indices = 0;
        require(maintenanceHost->debugTarget({}, target) == Result::Ok &&
                maintenanceHost->advance(0, 0) == Result::Ok &&
                CpuRibbonLifetime::createForHost(maintenanceHost, target, system.data(), 7, topologyLimits,
                    maintenance) == Result::Ok && maintenance->maintain() == Result::Ok,
            "Cannot maintain topology without geometry buffers.");
        auto detachedForMaintenance = maintenance->attach();
        detachedForMaintenance.detach();
        require(maintenanceHost->advance(0, 0) == Result::Ok && maintenance->maintain() == Result::Ok &&
                maintenanceHost->advance(0, 0) == Result::Ok && maintenance->maintain() == Result::Ok,
            "Maintenance failed while renderer was detached.");
        auto maintained = GeometrySeen{};
        require(maintenance->visit(recordGeometry, &maintained) == Result::NotReady &&
                maintenance->grow(limits) == Result::Ok &&
                maintenance->update(1, plane, RibbonMode::Single) == Result::Ok &&
                maintenance->visit(recordGeometry, &maintained) == Result::Ok,
            "Could not build geometry from the maintained same-epoch history.");
        require(maintenanceHost->stop() == Result::Ok &&
                maintenance->maintain() == Result::InvalidHandle,
            "Maintenance accepted a stopped scope.");
        maintenance.reset();

        require(SpawnableHost::create(package, options, descriptors, descriptorCount, rawHost) == Result::Ok,
            "Cannot create shared abandonment fixture.");
        auto sharedAbandonedHost = std::shared_ptr<SpawnableHost>{std::move(rawHost)};
        require(sharedAbandonedHost->debugTarget({}, target) == Result::Ok &&
                sharedAbandonedHost->advance(0, 0) == Result::Ok &&
                CpuRibbonLifetime::createForHost(sharedAbandonedHost, target, system.data(), 7, limits, shared) ==
                    Result::Ok && shared->update(1, plane, RibbonMode::Single) == Result::Ok,
            "Cannot prepare shared abandonment fixture.");
        auto abandonedAttachment = shared->attach();
        abandonedAttachment.detach();
        shared.reset();
        require(sharedAbandonedHost->advance(0, 0) == Result::NotReady,
            "Destroying the true used lifetime did not fail the live host closed.");

        require(SpawnableHost::create(package, options, descriptors, descriptorCount, rawHost) == Result::Ok,
            "Cannot create lifetime fixture.");
        auto lifetimeHost = std::shared_ptr<SpawnableHost>{std::move(rawHost)};
        auto weakHost = std::weak_ptr<SpawnableHost>{lifetimeHost};
        require(lifetimeHost->debugTarget({}, target) == Result::Ok &&
                CpuRibbonOwner::createForHost(lifetimeHost, target, system.data(), 7, limits, owner) == Result::Ok,
            "Cannot create lifetime owner.");
        lifetimeHost.reset();
        require(!weakHost.expired(), "Owner did not retain its host.");
        owner.reset();
        require(weakHost.expired(), "Released owner unexpectedly retained its host.");

        require(SpawnableHost::create(package, options, descriptors, descriptorCount, rawHost) == Result::Ok,
            "Cannot create abandonment fixture.");
        auto abandonedHost = std::shared_ptr<SpawnableHost>{std::move(rawHost)};
        require(abandonedHost->debugTarget({}, target) == Result::Ok &&
                abandonedHost->advance(0, 0) == Result::Ok &&
                CpuRibbonOwner::createForHost(abandonedHost, target, system.data(), 7, limits, owner) == Result::Ok &&
                owner->update(1, plane) == Result::Ok,
            "Cannot prepare used owner.");
        owner.reset();
        require(abandonedHost->advance(0.5, 0.5) == Result::NotReady,
            "Destroying a used owner did not fail the live host closed.");

        require(SpawnableHost::create(package, options, descriptors, descriptorCount, rawHost) == Result::Ok,
            "Cannot create explicit retirement fixture.");
        auto retiringHost = std::shared_ptr<SpawnableHost>{std::move(rawHost)};
        require(retiringHost->debugTarget({}, target) == Result::Ok &&
                retiringHost->advance(0, 0) == Result::Ok &&
                CpuRibbonOwner::createForHost(retiringHost, target, system.data(), 7, limits, owner) == Result::Ok &&
                owner->update(1, plane) == Result::Ok && owner->retire() == Result::Ok &&
                retiringHost->advance(0.5, 0.5) == Result::NotReady &&
                owner->visit(countPacket, &calls) == Result::InvalidHandle,
            "Explicit retirement did not fail the live host closed.");
        owner.reset();

        auto poolOptions = SpawnableHostPoolOptions{};
        poolOptions.capacity = 1;
        poolOptions.host = options;
        poolOptions.registry = descriptors;
        poolOptions.registryCount = descriptorCount;
        auto rawPool = std::unique_ptr<SpawnableHostPool>{};
        require(SpawnableHostPool::create(package, poolOptions, rawPool) == Result::Ok,
            "Cannot create strict Ribbon pool.");
        auto pool = std::shared_ptr<SpawnableHostPool>{std::move(rawPool)};
        auto lease = SpawnableHostLease{};
        auto pooled = static_cast<SpawnableHost*>(nullptr);
        require(pool->acquire(lease, pooled) == Result::Ok && pooled &&
                pooled->debugTarget({}, target) == Result::Ok && pooled->advance(0, 0) == Result::Ok &&
                CpuRibbonOwner::createForPool(pool, lease, target, system.data(), 7, limits, owner) == Result::Ok &&
                owner->update(1, plane) == Result::Ok && pool->release(lease) == Result::Ok &&
                owner->visit(countPacket, &calls) == Result::InvalidHandle,
            "Pool release did not invalidate the old owner.");
        auto oldOwner = std::move(owner);
        require(pool->acquire(lease, pooled) == Result::Ok && pooled &&
                pooled->debugTarget({}, target) == Result::Ok && pooled->advance(0, 0) == Result::Ok &&
                CpuRibbonOwner::createForPool(pool, lease, target, system.data(), 7, limits, owner) == Result::Ok,
            "Could not create owner for reused pool slot.");
        oldOwner.reset();
        require(owner->update(1, plane) == Result::Ok && owner->visit(countPacket, &calls) == Result::Ok &&
                pool->release(lease) == Result::Ok,
            "Stale owner teardown corrupted the new pool lease.");
        owner.reset();
        auto pooledLifetime = std::shared_ptr<CpuRibbonLifetime>{};
        require(pool->acquire(lease, pooled) == Result::Ok && pooled &&
                pooled->debugTarget({}, target) == Result::Ok && pooled->advance(0, 0) == Result::Ok &&
                CpuRibbonLifetime::createForPool(pool, lease, target, system.data(), 7, limits, pooledLifetime) ==
                    Result::Ok &&
                pooledLifetime->maintain() == Result::Ok &&
                pooledLifetime->update(1, plane, RibbonMode::Single) == Result::Ok,
            "Cannot create shared pooled lifetime.");
        auto pooledAttachment = pooledLifetime->attach();
        require(pool->release(lease) == Result::Ok &&
                pooledAttachment.visit(countPacket, &calls) == Result::InvalidHandle &&
                pooledLifetime->maintain() == Result::InvalidHandle &&
                pooledLifetime->grow(limits) == Result::InvalidHandle,
            "Released lease allowed an old renderer attachment.");
        auto oldLifetime = std::move(pooledLifetime);
        require(pool->acquire(lease, pooled) == Result::Ok && pooled &&
                pooled->debugTarget({}, target) == Result::Ok && pooled->advance(0, 0) == Result::Ok &&
                CpuRibbonLifetime::createForPool(pool, lease, target, system.data(), 7, limits, pooledLifetime) ==
                    Result::Ok,
            "Cannot create replacement pooled lifetime.");
        oldLifetime.reset();
        require(pooledLifetime->maintain() == Result::Ok &&
                pooledLifetime->update(1, plane, RibbonMode::Single) == Result::Ok &&
                pooledLifetime->visit(countPacket, &calls) == Result::Ok && pool->release(lease) == Result::Ok,
            "Stale lifetime teardown corrupted the replacement lease.");
        pooledLifetime.reset();

        auto playbackHostRaw = std::unique_ptr<SpawnableHost>{};
        require(SpawnableHost::create(package, options, descriptors, descriptorCount, playbackHostRaw) == Result::Ok,
            "Cannot create playback host.");
        auto playbackHost = std::shared_ptr<SpawnableHost>{std::move(playbackHostRaw)};
        auto playback = std::unique_ptr<CpuRibbonPlayback>{};
        require(CpuRibbonPlayback::createForHost(playbackHost, 7, limits, 0, playback) == Result::Ok &&
                playback->synchronize() == Result::InsufficientWork,
            "Playback did not expose a bounded stream listing shortage.");
        const auto playbackShortage = playback->diagnostic();
        require(playbackShortage.streamCapacityKnown && playbackShortage.requiredStreams > 0 &&
                !playbackShortage.terminal &&
                playback->growStreams(playbackShortage.requiredStreams) == Result::Ok &&
                playback->synchronize() == Result::Ok,
            "Playback could not grow and recover stream listing without losing history.");
        auto playbackCount = std::size_t{};
        auto playbackRequired = std::size_t{};
        require(playback->copyStreams(nullptr, 0, playbackCount, playbackRequired) == Result::InsufficientWork &&
                playbackCount == 0 && playbackRequired == playbackShortage.requiredStreams,
            "Playback listing did not report required output capacity.");
        auto playbackStreams = std::vector<SpawnableCpuTopologyStream>(playbackRequired);
        require(playback->copyStreams(playbackStreams.data(), playbackStreams.size(),
                    playbackCount, playbackRequired) == Result::Ok,
            "Cannot copy playback stream identities.");
        const auto rootStream = std::find_if(playbackStreams.begin(), playbackStreams.end(), [&](const auto& stream) {
            return stream.target.scope.kind == SpawnableScopeKind::Effect &&
                std::equal(system.begin(), system.end(), stream.systemId);
        });
        require(rootStream != playbackStreams.end(), "Playback omitted the root CPU system.");
        const auto rootIdentity = *rootStream;
        auto reentry = PlaybackReentry{playback.get()};
        require(playback->advance(0, 0) == Result::Ok && playback->advance(0, 0) == Result::Ok &&
                playback->update(rootIdentity, 1, plane, RibbonMode::Single) == Result::Ok,
            "Playback failed Draw-free maintenance.");
        require(playback->visit(rootIdentity, reenterDuringPlayback, &reentry) == Result::Ok &&
                reentry.nested == Result::Busy && reentry.nestedStop == Result::Busy &&
                reentry.nestedForce == Result::Busy, "Playback visitor reentrancy was not gated.");
        auto playbackCalls = std::size_t{};
        require(playback->visit(rootIdentity, countPacket, &playbackCalls) == Result::Ok && playbackCalls == 1,
            "Playback could not draw retained topology.");
        auto playbackChain = HostChainSeen{};
        require(playback->visitChain(rootIdentity, readHostChainAlpha, &playbackChain) == Result::Ok &&
                playbackChain.count >= 2 && playbackChain.calls == 1,
            "Playback did not share its host Chain and particle capture.");
        auto sharedHostSeen = SharedHostSeen{};
        sharedHostSeen.playback = playback.get();
        sharedHostSeen.system = system;
        require(playback->visitSharedFrame(rootIdentity, readSharedHost, &sharedHostSeen) == Result::Ok &&
                sharedHostSeen.count == playbackChain.count && sharedHostSeen.calls == 1 &&
                sharedHostSeen.reentrant == Result::Busy,
            "Playback did not serialize same-host CPU timing and Chain reads.");
        require(playback->stop() == Result::Ok &&
                playback->copyStreams(nullptr, 0, playbackCount, playbackRequired) == Result::Ok &&
                playbackCount == 0 && playbackRequired == 0 &&
                playback->visit(rootIdentity, countPacket, &playbackCalls) == Result::InvalidHandle &&
                playback->visitChain(rootIdentity, readHostChainAlpha, &playbackChain) == Result::InvalidHandle &&
                playback->visitSharedFrame(rootIdentity, readSharedHost, &sharedHost) == Result::InvalidHandle &&
                playbackCalls == 1,
            "Stopped playback retained a live scope or old packet.");
        playback.reset();

        auto spriteHostRaw = std::unique_ptr<SpawnableHost>{};
        require(SpawnableHost::create(package, options, descriptors, descriptorCount, spriteHostRaw) == Result::Ok,
            "Cannot create shared Sprite fixture host.");
        auto spriteHost = std::shared_ptr<SpawnableHost>{std::move(spriteHostRaw)};
        auto spritePlayback = std::unique_ptr<CpuRibbonPlayback>{};
        require(CpuRibbonPlayback::createForHost(spriteHost, 1, limits, 1, spritePlayback) == Result::Ok &&
                spritePlayback->advance(0, 0) == Result::Ok,
            "Cannot advance shared Sprite fixture host.");
        auto spriteStream = SpawnableCpuTopologyStream{};
        auto spriteWritten = std::size_t{};
        auto spriteRequired = std::size_t{};
        require(spritePlayback->copyStreams(&spriteStream, 1, spriteWritten, spriteRequired) == Result::Ok &&
                spriteWritten == 1 && spriteRequired == 1 &&
                spriteStream.target.scope.kind == SpawnableScopeKind::Effect &&
                std::equal(system.begin(), system.end(), spriteStream.systemId),
            "Shared Sprite fixture is not a single root system.");
        auto operation = CpuTopologyAlphaOperation{};
        operation.source = CpuTopologyScalarSource::ParticleAlpha;
        operation.destination = CpuTopologyScalarDestination::SpriteAlpha;
        operation.relation = 1;
        operation.direction = Direction::Outgoing;
        operation.aggregate = Aggregate::Average;
        operation.empty = EmptyNeighbors::KeepInput;
        operation.self = CpuTopologySelf::Exclude;
        operation.budget = cpuTopologyAlphaMaxBudget;
        auto spriteFrame = std::make_unique<internal::CpuSpriteTopologyFrame>();
        require(internal::captureCpuSpriteTopologyFrame(*spritePlayback, spriteStream, operation, *spriteFrame) ==
                    Result::Ok &&
                spriteFrame->valid && spriteFrame->count >= 2 && spriteFrame->epoch != 0,
            "Shared Sprite alpha frame capture failed.");
        for (auto index = std::size_t{}; index < spriteFrame->count; ++index)
        {
            const auto& original = spriteFrame->hostParticles[index];
            const auto& evaluated = spriteFrame->particles[index];
            require(evaluated.id == original.id && evaluated.color[0] == original.color[0] &&
                    evaluated.position[0] == original.position[0] &&
                    evaluated.size[0] == original.size[0] &&
                    spriteFrame->timings[index].age == spriteFrame->hostTimings[index].age &&
                    spriteFrame->timings[index].life == spriteFrame->hostTimings[index].life,
                "Shared Sprite output did not preserve source fields and same-host timing.");
        }
        require(spritePlayback->visitSharedFrame(spriteStream, verifySpriteAlpha, spriteFrame.get()) == Result::Ok,
            "Shared Sprite alpha did not match the same captured Chain.");
        operation.budget = 0;
        require(internal::captureCpuSpriteTopologyFrame(*spritePlayback, spriteStream, operation, *spriteFrame) ==
                    Result::InvalidArgument && !spriteFrame->valid,
            "Invalid Sprite operation left a publishable old frame.");
        operation.budget = cpuTopologyAlphaMaxBudget;
        require(internal::captureCpuSpriteTopologyFrame(*spritePlayback, spriteStream, operation, *spriteFrame) ==
                    Result::Ok && spriteFrame->valid,
            "Shared Sprite capture could not recover before another host operation.");
        auto wrongStream = spriteStream;
        ++wrongStream.target.hostGeneration;
        require(internal::captureCpuSpriteTopologyFrame(*spritePlayback, wrongStream, operation, *spriteFrame) ==
                    Result::InvalidHandle && !spriteFrame->valid,
            "Stale Sprite stream left a publishable frame.");
        require(spritePlayback->stop() == Result::Ok &&
                internal::captureCpuSpriteTopologyFrame(*spritePlayback, spriteStream, operation, *spriteFrame) ==
                    Result::InvalidHandle && !spriteFrame->valid,
            "Stopped Sprite host retained a publishable frame.");
        spritePlayback.reset();

        require(pool->acquire(lease, pooled) == Result::Ok && pooled &&
                CpuRibbonPlayback::createForPool(pool, lease, 7, limits, 16, playback) == Result::Ok &&
                playback->advance(0, 0) == Result::Ok,
            "Cannot create pooled playback.");
        // Fault injection: an external release violates exclusive playback
        // ownership, but stale leases must still fail closed at the boundary.
        require(pool->release(lease) == Result::Ok && playback->synchronize() == Result::InvalidHandle &&
                playback->diagnostic().terminal &&
                playback->visit(rootIdentity, countPacket, &playbackCalls) == Result::InvalidHandle,
            "Released pooled playback did not fail closed.");
        playback.reset();

        require(pool->acquire(lease, pooled) == Result::Ok && pooled, "Cannot acquire prepared playback lease.");
        const auto preparedLease = lease;
        auto prepared = liberafx::host::PlaybackHost{pooled, liberafx::host::PreparedHostDeleter{pool, lease}};
        require(CpuRibbonPlayback::createForPreparedHost(prepared, 7, limits,
                    (std::numeric_limits<std::size_t>::max)(), playback) == Result::InsufficientWork &&
                prepared.get() == pooled && !playback,
            "Failed prepared playback creation consumed the lease.");
        require(CpuRibbonPlayback::createForPreparedHost(prepared, 7, limits, 128, playback) == Result::Ok &&
                !prepared && playback->advance(0, 0) == Result::Ok &&
                playback->stop() == Result::Ok,
            "Prepared playback ownership transfer or serialized stop failed.");
        playback.reset();
        pooled = nullptr;
        require(pool->lookup(preparedLease, pooled) == Result::InvalidHandle &&
                pool->acquire(lease, pooled) == Result::Ok && pool->release(lease) == Result::Ok,
            "Prepared playback did not release its lease after retiring owners.");

        require(SpawnableHost::create(package, options, descriptors, descriptorCount, playbackHostRaw) == Result::Ok,
            "Cannot create bounded owner playback.");
        playbackHost = std::shared_ptr<SpawnableHost>{std::move(playbackHostRaw)};
        auto shortLimits = limits;
        shortLimits.events = 0;
        require(CpuRibbonPlayback::createForHost(playbackHost, 7, shortLimits, 128, playback) == Result::Ok &&
                playback->synchronize() == Result::Ok &&
                playback->copyStreams(playbackStreams.data(), playbackStreams.size(),
                    playbackCount, playbackRequired) == Result::Ok,
            "Cannot synchronize empty bounded playback.");
        const auto initialRoot = std::find_if(playbackStreams.begin(), playbackStreams.begin() + playbackCount,
            [&](const auto& stream) {
                return stream.target.scope.kind == SpawnableScopeKind::Effect &&
                    std::equal(system.begin(), system.end(), stream.systemId);
            });
        require(initialRoot != playbackStreams.begin() + playbackCount, "Missing bounded playback root.");
        const auto boundedRoot = *initialRoot;
        require(playback->advance(0, 0) == Result::InsufficientWork, "Owner shortage was not gated.");
        const auto ownerShortage = playback->diagnostic();
        require(!ownerShortage.terminal && ownerShortage.hasStream &&
                ownerShortage.owner.cause == CpuRibbonCapacityCause::OwnerCapacity &&
                ownerShortage.owner.growRetrySafe &&
                playback->visit(boundedRoot, countPacket, &playbackCalls) == Result::NotReady &&
                playback->growOwner(ownerShortage.stream, limits) == Result::Ok &&
                playback->synchronize() == Result::Ok &&
                playback->update(boundedRoot, 1, plane, RibbonMode::Single) == Result::Ok &&
                playback->visit(boundedRoot, countPacket, &playbackCalls) == Result::Ok,
            "Owner shortage did not recover without another host advance.");
        require(playback->stop() == Result::Ok, "Cannot stop bounded playback.");
        playback.reset();

        require(SpawnableHost::create(package, options, descriptors, descriptorCount, playbackHostRaw) == Result::Ok,
            "Cannot create callback rejection playback.");
        playbackHost = std::shared_ptr<SpawnableHost>{std::move(playbackHostRaw)};
        auto callbackRan = false;
        require(CpuRibbonPlayback::createForHost(playbackHost, 7, limits, 128, playback) == Result::Ok &&
                playback->transact([](void* context, SpawnableHost&) -> Result {
                    *static_cast<bool*>(context) = true;
                    throw std::runtime_error("injected operation failure");
                }, &callbackRan) == Result::NotReady && !callbackRan && !playback->diagnostic().terminal &&
                playback->synchronize() == Result::Ok,
            "Playback invoked or latched a rejected callback.");
        require(playback->shutdown() == Result::Ok, "Cannot stop callback rejection playback host.");
        playback.reset();

        // Exercise a non-empty compiler-produced packet through the private
        // owned Host, its CPU copy, and a synchronous RenderQueue consumer.
        auto cpuConsumer = std::shared_ptr<CpuRibbonCpuConsumer>{};
        auto consumerProfileLimits = limits;
        consumerProfileLimits.profileKeys = 32;
        consumerProfileLimits.preparedPoints = 512;
        require(CpuRibbonCpuConsumer::create(package, options, 7, consumerProfileLimits, 128, 1024, 3072,
                cpuConsumer) == Result::Ok &&
                cpuConsumer->advance(0, 0) == Result::Ok &&
                cpuConsumer->advance(0, 0) == Result::Ok,
            "Cannot advance isolated CPU consumer.");
        auto cpuStreams = std::array<SpawnableCpuTopologyStream, 128>{};
        auto cpuWritten = std::size_t{};
        auto cpuRequired = std::size_t{};
        require(cpuConsumer->copyStreams(cpuStreams.data(), cpuStreams.size(), cpuWritten,
                cpuRequired) == Result::Ok, "Cannot enumerate isolated CPU streams.");
        auto cpuRoot = std::find_if(cpuStreams.begin(), cpuStreams.begin() + cpuWritten,
            [&](const auto& stream) {
                return stream.target.scope.kind == SpawnableScopeKind::Effect &&
                    std::equal(system.begin(), system.end(), stream.systemId);
            });
        require(cpuRoot != cpuStreams.begin() + cpuWritten &&
                cpuConsumer->update(*cpuRoot, 1, plane, RibbonMode::Single) == Result::Ok,
            "Cannot build isolated CPU geometry.");
        struct CopySink final {
            std::array<RenderVertex, 1024> vertices{};
            std::array<std::uint32_t, 3072> indices{};
            std::size_t calls = 0, vertexCount = 0, indexCount = 0;
            CpuRibbonCpuStamp stamp{};
        };
        auto sink = CopySink{};
        auto copy = [](void* context, const CpuRibbonCpuStamp& stamp, RenderBatch batch) noexcept -> bool {
            auto& current = *static_cast<CopySink*>(context);
            if (!stamp.epoch || !stamp.geometryRevision || !stamp.copySerial ||
                batch.count != 1 || batch.commands[0].vertexCount > current.vertices.size() ||
                batch.commands[0].indexCount > current.indices.size())
            {
                return false;
            }
            ++current.calls;
            current.vertexCount = batch.commands[0].vertexCount;
            current.indexCount = batch.commands[0].indexCount;
            std::copy_n(batch.commands[0].vertices, current.vertexCount, current.vertices.begin());
            std::copy_n(batch.commands[0].indices, current.indexCount, current.indices.begin());
            return true;
        };
        auto draw = DrawCommand{};
        draw.material.value = 1;
        auto cpuSubmitted = cpuConsumer->consume(*cpuRoot, draw, copy, &sink);
        require(cpuSubmitted.owner == Result::Ok && cpuSubmitted.queue == RenderResult::Ok &&
                sink.calls == 1 && sink.vertexCount >= 4 && sink.indexCount >= 6,
            "The CPU consumer did not copy a non-empty batch.");
        const auto unprofiled = sink;
        auto consumerKeys = std::array<RibbonProfileKey, 2>{};
        consumerKeys[0].distance = 0;
        consumerKeys[0].value = 2;
        consumerKeys[1].distance = 1;
        consumerKeys[1].value = 1;
        require(cpuConsumer->update(*cpuRoot, 2, plane, RibbonMode::Single,
                    {consumerKeys.data(), consumerKeys.size()}, {1, 1, 0}) == Result::Ok,
            "CPU consumer rejected a valid distance profile.");
        const auto profiledSubmission = cpuConsumer->consume(*cpuRoot, draw, copy, &sink);
        require(profiledSubmission.owner == Result::Ok && profiledSubmission.queue == RenderResult::Ok &&
                sink.vertexCount == unprofiled.vertexCount,
            "CPU consumer did not apply the explicit distance profile.");
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto before = unprofiled.vertices[1].position[axis] - unprofiled.vertices[0].position[axis];
            const auto after = sink.vertices[1].position[axis] - sink.vertices[0].position[axis];
            require(std::abs(after - 4 * before) < 1e-4 * (1 + std::abs(after)),
                "Particle width scale and distance profile were not multiplied.");
        }
        require(cpuConsumer->update(*cpuRoot, 1, plane, RibbonMode::Single,
                    {nullptr, 0}, {1, 1, 0}) != Result::Ok,
            "An empty explicit profile silently became a constant.");
        sink = unprofiled;
        // All three private engine fixtures use this same portable input path.
        auto fixtureVertices = std::array<RenderVertex, 1024>{};
        auto fixtureIndices = std::array<std::uint32_t, 3072>{};
        auto fixtureVertexCount = std::uint32_t{};
        auto fixtureIndexCount = std::uint32_t{};
        auto fixtureHandle = std::uint64_t{};
        require(bytes.size() <= 128u * 1024u * 1024u &&
                cpuRibbonFixtureCopy(bytes.data(), static_cast<std::uint32_t>(bytes.size()),
                    fixtureVertices.data(), fixtureVertices.size(), fixtureIndices.data(), fixtureIndices.size(),
                    &fixtureVertexCount, &fixtureIndexCount, &fixtureHandle) == 0 &&
                fixtureHandle && fixtureVertexCount >= 4 && fixtureVertexCount <= fixtureVertices.size() &&
                fixtureIndexCount >= 6 && fixtureIndexCount <= fixtureIndices.size() &&
                fixtureIndexCount % 3 == 0,
            "The shared engine fixture did not capture bounded CPU Ribbon geometry.");
        require(std::all_of(fixtureIndices.begin(), fixtureIndices.begin() + fixtureIndexCount,
                    [&](const auto index) { return index < fixtureVertexCount; }),
            "The shared engine fixture captured an invalid index.");
        auto wrongThread = std::int32_t{};
        auto worker = std::thread([&] { wrongThread = cpuRibbonFixtureRelease(fixtureHandle); });
        worker.join();
        require(wrongThread != 0 && cpuRibbonFixtureRelease(fixtureHandle) == 0 &&
                cpuRibbonFixtureRelease(fixtureHandle) != 0,
            "The shared engine fixture did not enforce owner-thread, one-time release.");
        const auto savedVertex = sink.vertices[0].position[0];
        const auto savedIndex = sink.indices[0];
        require(cpuConsumer->stop() == Result::Ok &&
                cpuConsumer->consume(*cpuRoot, draw, copy, &sink).owner == Result::InvalidHandle &&
                sink.calls == 1 && sink.vertices[0].position[0] == savedVertex &&
                sink.indices[0] == savedIndex && cpuConsumer->shutdown() == Result::Ok,
            "Stop did not reject future copies or altered an accepted copy.");
        cpuConsumer.reset();
        require(CpuRibbonCpuConsumer::create(package, options, 7, limits, 128, 0, 0,
                cpuConsumer) == Result::Ok &&
                cpuConsumer->advance(0, 0) == Result::Ok &&
                cpuConsumer->advance(0, 0) == Result::Ok &&
                cpuConsumer->copyStreams(cpuStreams.data(), cpuStreams.size(), cpuWritten,
                    cpuRequired) == Result::Ok,
            "Cannot create bounded CPU consumer.");
        cpuRoot = std::find_if(cpuStreams.begin(), cpuStreams.begin() + cpuWritten,
            [&](const auto& stream) {
                return stream.target.scope.kind == SpawnableScopeKind::Effect &&
                    std::equal(system.begin(), system.end(), stream.systemId);
            });
        require(cpuRoot != cpuStreams.begin() + cpuWritten &&
                cpuConsumer->update(*cpuRoot, 1, plane, RibbonMode::Single) == Result::Ok &&
                cpuConsumer->consume(*cpuRoot, draw, copy, &sink).owner == Result::InsufficientWork &&
                sink.calls == 1 && cpuConsumer->shutdown() == Result::Ok,
            "Short CPU copy storage reached a consumer or damaged cleanup.");
        cpuConsumer.reset();

        // The private input path owns its Host, publishes a frame only after
        // ordered inputs, and leases each output until explicitly acknowledged.
        if (package.templates.empty() && package.destroyRoutes.empty() &&
            package.signalRoutes.empty() && !package.hasChildDeferredSignals &&
            std::all_of(package.gameIoPorts.begin(), package.gameIoPorts.end(),
                [](const auto& port) { return port.name.size() < 128; }))
        {
        const auto singleCpuSystem = package.cpuPrograms[4] == 1 && package.cpuPrograms[5] == 0 &&
            package.cpuPrograms[6] == 0 && package.cpuPrograms[7] == 0;
        if (singleCpuSystem)
        {
        auto trailHostRaw = std::unique_ptr<SpawnableHost>{};
        require(SpawnableHost::create(package, options, descriptors, descriptorCount, trailHostRaw) == Result::Ok,
            "Cannot create Trail root fixture host.");
        auto trailHost = std::shared_ptr<SpawnableHost>{std::move(trailHostRaw)};
        auto trailPlayback = std::unique_ptr<CpuRibbonPlayback>{};
        require(CpuRibbonPlayback::createForHost(trailHost, 7, limits, 1, trailPlayback) == Result::Ok &&
                trailPlayback->configureTrail(64, 8, .1) == Result::Ok &&
                trailPlayback->advance(0, 0) == Result::Ok &&
                trailPlayback->configureTrail(64, 8, .1) == Result::NotReady &&
                trailPlayback->growStreams(2) == Result::UnsupportedBinary,
            "Trail playback requires at most 64 initial live particles and remains bounded.");
        auto trailStreams = std::array<SpawnableCpuTopologyStream, 1>{};
        auto trailWritten = std::size_t{}, trailRequired = std::size_t{};
        require(trailPlayback->copyStreams(trailStreams.data(), trailStreams.size(),
                trailWritten, trailRequired) == Result::Ok && trailWritten == 1 &&
                trailPlayback->update(trailStreams[0], 1, plane, RibbonMode::Cross) == Result::Ok,
            "Cannot update captured Trail root stream.");
        const auto emptyTrail = [](void*, const CpuRibbonPacket& packet) noexcept -> Result {
            return packet.pathCount == 0 && packet.vertexCount == 0 && packet.indexCount == 0
                ? Result::Ok : Result::InvalidBinary;
        };
        require(trailPlayback->visit(trailStreams[0], emptyTrail, nullptr) == Result::Ok &&
                trailPlayback->stop() == Result::Ok &&
                trailPlayback->visit(trailStreams[0], emptyTrail, nullptr) == Result::InvalidHandle &&
                trailPlayback->shutdown() == Result::Ok,
            "A first capture must not connect different particles; stop must retire the stream.");
        trailPlayback.reset();
        trailHost.reset();
        }
        require(CpuRibbonCpuConsumer::create(package, options, 7, consumerProfileLimits, 128, 1024, 3072,
                cpuConsumer) == Result::Ok, "Cannot create private input playback.");
        auto inputs = CpuRibbonFrameInputs{};
        inputs.hasTimeScale = true;
        inputs.timeScale = 1;
        inputs.hasQuality = true;
        inputs.quality.availability = HostQualityAvailability::Known;
        inputs.quality.tier = HostQualityTier::High;
        inputs.quality.source = HostQualitySource::EngineEffects;
        inputs.quality.frameSerial = 1;
        auto firstFrame = std::uint64_t{};
        auto nextFrame = std::uint64_t{};
        auto overflowFrame = std::uint64_t{91};
        auto unpublishedEvent = SpawnableHostEvent{};
        auto unpublishedSerial = std::uint64_t{13};
        auto unpublishedAvailable = false;
        auto privateSinks = std::array<CopySink, 2>{};
        const auto copyPrivate = [](void* context, const CpuRibbonCpuStamp& stamp, RenderBatch batch) noexcept -> bool {
            if (!stamp.epoch || !stamp.geometryRevision || !stamp.copySerial || batch.count > 1 ||
                (batch.count && !batch.commands))
            {
                return false;
            }
            auto& target = *static_cast<CopySink*>(context);
            target.stamp = stamp;
            if (batch.count)
            {
                const auto& command = batch.commands[0];
                if (command.vertexCount > target.vertices.size() || command.indexCount > target.indices.size() ||
                    (command.vertexCount && !command.vertices) || (command.indexCount && !command.indices))
                {
                    return false;
                }
                target.vertexCount = command.vertexCount;
                target.indexCount = command.indexCount;
                std::copy_n(command.vertices, target.vertexCount, target.vertices.begin());
                std::copy_n(command.indices, target.indexCount, target.indices.begin());
            }
            ++target.calls;
            return true;
        };
        auto rawParticles = std::array<CpuParticleSnapshot, 256>{};
        auto rawWritten = std::size_t{};
        auto rawRequired = std::size_t{};
        auto rawStamp = CpuRibbonCpuStamp{};
        auto rawTime = EffectTimeSnapshot{};
        rawTime.effectTime = -1;
        require(cpuConsumer->reserveFrame(0, firstFrame) == Result::Ok && firstFrame &&
                cpuConsumer->reserveFrame(1, nextFrame) == Result::Ok && nextFrame &&
                cpuConsumer->copyPreparedParticles(firstFrame, rawParticles.data(), rawParticles.size(),
                    rawWritten, rawRequired, rawStamp) == Result::InvalidHandle &&
                cpuConsumer->advanceReserved(firstFrame, 0, 0, inputs) == Result::Ok &&
                cpuConsumer->copyPreparedParticles(firstFrame, rawParticles.data(), rawParticles.size(),
                    rawWritten, rawRequired, rawStamp) == Result::InvalidHandle &&
                cpuConsumer->beginFrame(firstFrame) == Result::InvalidHandle &&
                cpuConsumer->prepareFrame(firstFrame, system.data(), 1, plane, RibbonMode::Single,
                    {consumerKeys.data(), consumerKeys.size()}, {1, 1, 0}, RibbonWidthWave{1, 1, 1, 0},
                    draw, copyPrivate, &privateSinks[0]) == Result::Ok && privateSinks[0].calls == 1,
            "Cannot prepare the private frame for shared particle copying.");
        rawParticles[0].id = 987654;
        rawStamp.copySerial = 123;
        require(cpuConsumer->copyPreparedParticles(firstFrame, rawParticles.data(), 0,
                    rawWritten, rawRequired, rawStamp, &rawTime) == Result::InsufficientWork &&
                rawWritten == 0 && rawRequired >= 2 && rawParticles[0].id == 987654 &&
                rawStamp.copySerial == 123 && rawTime.effectTime == -1 &&
                cpuConsumer->copyPreparedParticles(firstFrame, nullptr, 1,
                    rawWritten, rawRequired, rawStamp) == Result::InvalidArgument &&
                rawWritten == 0 && rawRequired >= 2 && rawStamp.copySerial == 123 &&
                cpuConsumer->copyPreparedParticles(firstFrame, rawParticles.data(), rawParticles.size(),
                    rawWritten, rawWritten, rawStamp) == Result::InvalidArgument &&
                rawWritten == 0 && rawStamp.copySerial == 123 &&
                cpuConsumer->copyPreparedParticles(firstFrame, rawParticles.data(),
                    (std::numeric_limits<std::size_t>::max)(), rawWritten, rawRequired,
                    rawStamp) == Result::InvalidArgument &&
                rawWritten == 0 && rawRequired >= 2 && rawStamp.copySerial == 123 &&
                cpuConsumer->copyPreparedParticles(firstFrame, rawParticles.data(), rawParticles.size(),
                    rawWritten, rawRequired, rawStamp, &rawTime) == Result::Ok &&
                rawWritten == rawRequired && rawWritten >= 2 &&
                std::isfinite(rawTime.effectTime) && std::isfinite(rawTime.realTime) &&
                rawStamp.epoch == privateSinks[0].stamp.epoch &&
                rawStamp.geometryRevision == privateSinks[0].stamp.geometryRevision &&
                rawStamp.copySerial == privateSinks[0].stamp.copySerial &&
                rawStamp.stream.target.hostGeneration == privateSinks[0].stamp.stream.target.hostGeneration &&
                std::equal(system.begin(), system.end(), rawStamp.stream.systemId),
            "Shared particle copy lost its ticket stamp or capacity contract.");
        auto rawRepeat = std::array<CpuParticleSnapshot, 256>{};
        const auto firstRaw = rawParticles[0];
        rawParticles[0].id = 42;
        auto repeatStamp = CpuRibbonCpuStamp{};
        auto repeatWritten = std::size_t{};
        auto repeatRequired = std::size_t{};
        require(cpuConsumer->copyPreparedParticles(firstFrame, rawRepeat.data(), rawRepeat.size(),
                    repeatWritten, repeatRequired, repeatStamp) == Result::Ok &&
                repeatWritten == rawWritten && repeatRequired == rawRequired &&
                repeatStamp.epoch == rawStamp.epoch && repeatStamp.copySerial == rawStamp.copySerial &&
                rawRepeat[0].id == firstRaw.id &&
                std::equal(std::begin(firstRaw.position), std::end(firstRaw.position), rawRepeat[0].position) &&
                std::equal(std::begin(firstRaw.color), std::end(firstRaw.color), rawRepeat[0].color) &&
                std::equal(std::begin(firstRaw.size), std::end(firstRaw.size), rawRepeat[0].size),
            "Caller-owned raw particles changed the retained owner snapshot.");
        auto otherThreadResult = Result::Ok;
        auto otherThread = std::thread([&]() {
            auto count = std::size_t{};
            auto needed = std::size_t{};
            auto threadStamp = CpuRibbonCpuStamp{};
            otherThreadResult = cpuConsumer->copyPreparedParticles(firstFrame, nullptr, 0,
                count, needed, threadStamp);
        });
        otherThread.join();
        require(otherThreadResult == Result::Busy &&
                cpuConsumer->copyPreparedParticles(nextFrame, nullptr, 0,
                    rawWritten, rawRequired, rawStamp) == Result::InvalidHandle &&
                cpuConsumer->peekHostEvent(unpublishedEvent, unpublishedSerial, unpublishedAvailable) == Result::Busy &&
                unpublishedSerial == 13 && !unpublishedAvailable &&
                cpuConsumer->advanceReserved(nextFrame, 0, 0, inputs) == Result::Busy &&
                cpuConsumer->beginFrame(firstFrame) == Result::Ok &&
                cpuConsumer->copyPreparedParticles(firstFrame, nullptr, 0,
                    rawWritten, rawRequired, rawStamp) == Result::InvalidHandle &&
                cpuConsumer->recordedFrame(firstFrame) == Result::Ok &&
                cpuConsumer->reserveFrame(1, overflowFrame) == Result::Busy && overflowFrame == 91,
            "Undrained private outputs did not block the next frame.");
        const auto drainPrivateEvents = [&]() {
            for (auto count = std::size_t{}; count < 16384; ++count)
            {
                auto event = SpawnableHostEvent{};
                auto serial = std::uint64_t{};
                auto available = false;
                require(cpuConsumer->peekHostEvent(event, serial, available) == Result::Ok,
                    "Cannot read private Host event.");
                if (!available)
                {
                    break;
                }
                auto repeat = SpawnableHostEvent{};
                auto repeatSerial = std::uint64_t{};
                auto repeatAvailable = false;
                auto blockedTicket = std::uint64_t{71};
                require(cpuConsumer->peekHostEvent(repeat, repeatSerial, repeatAvailable) == Result::Ok &&
                        repeatAvailable && repeatSerial == serial && repeat.kind == event.kind &&
                        cpuConsumer->acknowledgeHostEvent(0) == Result::InvalidHandle &&
                        cpuConsumer->reserveFrame(1, blockedTicket) == Result::Busy && blockedTicket == 71 &&
                        cpuConsumer->acknowledgeHostEvent(serial) == Result::Ok &&
                        cpuConsumer->acknowledgeHostEvent(serial) == Result::InvalidHandle,
                    "Host event lease was lost, replayed or bypassed.");
                require(count + 1 < 16384, "Host event drain exceeded the test bound.");
            }
            for (auto count = std::size_t{}; count < 16384; ++count)
            {
                auto event = NamedIoEvent{};
                auto serial = std::uint64_t{};
                auto available = false;
                require(cpuConsumer->peekGameIoEvent(event, serial, available) == Result::Ok,
                    "Cannot read private Game IO event.");
                if (!available)
                {
                    break;
                }
                auto repeat = NamedIoEvent{};
                auto repeatSerial = std::uint64_t{};
                auto repeatAvailable = false;
                auto blockedTicket = std::uint64_t{71};
                auto name = std::array<char, 128>{};
                require(cpuConsumer->peekGameIoEvent(repeat, repeatSerial, repeatAvailable) == Result::Ok &&
                        repeatAvailable && repeatSerial == serial && repeat.portIndex == event.portIndex &&
                        cpuConsumer->gameIoPortName(event.portIndex, name) == Result::Ok &&
                        name.data() == package.gameIoPorts[event.portIndex].name &&
                        cpuConsumer->acknowledgeGameIoEvent(0) == Result::InvalidHandle &&
                        cpuConsumer->reserveFrame(1, blockedTicket) == Result::Busy && blockedTicket == 71 &&
                        cpuConsumer->acknowledgeGameIoEvent(serial) == Result::Ok &&
                        cpuConsumer->acknowledgeGameIoEvent(serial) == Result::InvalidHandle,
                    "Game IO event lease was lost, replayed or bypassed.");
                require(count + 1 < 16384, "Game IO event drain exceeded the test bound.");
            }
        };
        drainPrivateEvents();
        require(cpuConsumer->reserveFrame(0, overflowFrame) == Result::InsufficientWork && overflowFrame == 91 &&
                cpuConsumer->advanceReserved(nextFrame, 0, 0, inputs) == Result::Ok &&
                cpuConsumer->prepareFrame(nextFrame, system.data(), 1, plane, RibbonMode::Single,
                    draw, copyPrivate, &privateSinks[1]) == Result::Ok && privateSinks[1].calls == 1 &&
                cpuConsumer->copyPreparedParticles(firstFrame, nullptr, 0,
                    rawWritten, rawRequired, rawStamp) == Result::InvalidHandle &&
                cpuConsumer->copyPreparedParticles(nextFrame, rawParticles.data(), rawParticles.size(),
                    rawWritten, rawRequired, rawStamp) == Result::Ok &&
                rawStamp.copySerial == privateSinks[1].stamp.copySerial &&
                rawStamp.epoch == privateSinks[1].stamp.epoch &&
                rawStamp.copySerial != repeatStamp.copySerial &&
                cpuConsumer->beginFrame(nextFrame) == Result::Ok &&
                cpuConsumer->recordedFrame(nextFrame) == Result::Ok,
            "The bounded private frame barrier or slot reuse failed.");
        drainPrivateEvents();
        for (auto index = 0u; index < 32; ++index)
        {
            auto& currentTicket = index % 2 == 0 ? firstFrame : nextFrame;
            const auto previousTicket = currentTicket;
            currentTicket = 0;
            const auto time = static_cast<double>(index + 1) / 60.0;
            inputs.quality.frameSerial = index + 2;
            require(cpuConsumer->completeFrame(previousTicket) == Result::Ok &&
                    cpuConsumer->beginFrame(previousTicket) == Result::InvalidHandle &&
                    cpuConsumer->reserveFrame(index % 2, currentTicket) == Result::Ok &&
                    currentTicket != previousTicket &&
                    cpuConsumer->advanceReserved(currentTicket, time, 1.0 / 60.0, inputs) == Result::Ok &&
                    cpuConsumer->prepareFrame(currentTicket, system.data(), 1, plane, RibbonMode::Single,
                        draw, copyPrivate, &privateSinks[index % 2]) == Result::Ok &&
                    cpuConsumer->beginFrame(currentTicket) == Result::Ok &&
                    cpuConsumer->recordedFrame(currentTicket) == Result::Ok,
                "Repeated private playback did not advance and recycle bounded slots.");
            drainPrivateEvents();
        }
        auto retainedPlayer = std::weak_ptr<CpuRibbonCpuConsumer>{cpuConsumer};
        cpuConsumer.reset();
        cpuConsumer = retainedPlayer.lock();
        require(cpuConsumer != nullptr,
            "Submitted private frames did not retain their originating Host.");
        auto unsupportedScope = SpawnableScope{};
        unsupportedScope.kind = SpawnableScopeKind::Instance;
        unsupportedScope.instanceId = 1;
        require(cpuConsumer->forceTerminate(unsupportedScope) == Result::UnsupportedBinary,
            "Private root playback accepted a scoped force.");
        require(cpuConsumer->forceTerminate({}) == Result::Busy &&
                cpuConsumer->forceTerminate(unsupportedScope) == Result::UnsupportedBinary &&
                cpuConsumer->stop() == Result::Busy &&
                cpuConsumer->completeFrame(firstFrame) == Result::Ok &&
                cpuConsumer->completeFrame(nextFrame) == Result::Ok,
            "Force did not close admission and retain submitted frames.");
        require(cpuConsumer->forceTerminate({}) == Result::Ok,
            "Private root force failed after event drain.");
        auto forceEvent = SpawnableHostEvent{};
        auto forceSerial = std::uint64_t{};
        auto hasForce = false;
        require(cpuConsumer->peekHostEvent(forceEvent, forceSerial, hasForce) == Result::Ok &&
                hasForce && forceEvent.kind == SpawnableHostEventKind::ForceTerminated &&
                cpuConsumer->forceTerminate({}) == Result::Busy,
            "Private force event was not retained until acknowledgement.");
        drainPrivateEvents();
        require(cpuConsumer->forceTerminate({}) == Result::Ok &&
                cpuConsumer->peekHostEvent(forceEvent, forceSerial, hasForce) == Result::Ok &&
                !hasForce,
            "A completed private force was applied more than once.");
        require(cpuConsumer->shutdown() == Result::Ok, "Private input playback shutdown failed.");
        drainPrivateEvents();
        cpuConsumer.reset();

        require(CpuRibbonCpuConsumer::create(package, options, 7, limits, 128, 1024, 3072,
                cpuConsumer) == Result::Ok, "Cannot create pre-frame teardown fixture.");
        auto preFrameShutdown = Result::CounterOverflow;
        auto preFrameWeak = std::weak_ptr<CpuRibbonCpuConsumer>{cpuConsumer};
        require(cpuConsumer->discardDetachedForTeardown(preFrameShutdown) == Result::Ok &&
                preFrameShutdown != Result::CounterOverflow,
            "A failure before the first reservation could not retire its private Host.");
        cpuConsumer.reset();
        require(preFrameWeak.expired(), "Pre-frame consumer retained itself after teardown.");

        auto badBasis = CoordinateBasis::unreal();
        badBasis.axes[0] = 0;
        require(CpuRibbonCpuConsumer::createWithCoordinateBasis(package, options, badBasis,
                7, limits, 128, 1024, 3072, cpuConsumer) == Result::InvalidArgument &&
                !cpuConsumer, "Invalid private host coordinate basis was accepted.");
        require(CpuRibbonCpuConsumer::createWithCoordinateBasis(package, options, CoordinateBasis::unreal(),
                7, limits, 128, 1024, 3072,
                cpuConsumer) == Result::Ok, "Cannot create detached-copy playback.");
        auto detachedTicket = std::uint64_t{};
        require(cpuConsumer->reserveDetachedCopy(0, detachedTicket) == Result::Ok &&
                cpuConsumer->advanceReserved(detachedTicket, 0, 0, inputs) == Result::Ok &&
                cpuConsumer->prepareFrame(detachedTicket, system.data(), 1, plane, RibbonMode::Single,
                    draw, copyPrivate, &privateSinks[0]) == Result::Ok &&
                cpuConsumer->copyPreparedParticles(detachedTicket, rawParticles.data(), rawParticles.size(),
                    rawWritten, rawRequired, rawStamp) == Result::Ok &&
                rawStamp.copySerial == privateSinks[0].stamp.copySerial &&
                cpuConsumer->beginFrame(detachedTicket) == Result::InvalidHandle &&
                cpuConsumer->completeFrame(detachedTicket) == Result::NotReady &&
                cpuConsumer->publishDetachedCopy(detachedTicket) == Result::Ok &&
                cpuConsumer->copyPreparedParticles(detachedTicket, nullptr, 0,
                    rawWritten, rawRequired, rawStamp) == Result::InvalidHandle &&
                cpuConsumer->publishDetachedCopy(detachedTicket) == Result::NotReady,
            "Detached copy was confused with a GPU-completion ticket.");
        drainPrivateEvents();
        auto gpuTicket = std::uint64_t{};
        require(cpuConsumer->reserveFrame(0, gpuTicket) == Result::Ok &&
                cpuConsumer->advanceReserved(gpuTicket, 0, 0, inputs) == Result::Ok &&
                cpuConsumer->prepareFrame(gpuTicket, system.data(), 1, plane, RibbonMode::Single,
                    draw, copyPrivate, &privateSinks[0]) == Result::Ok &&
                cpuConsumer->publishDetachedCopy(gpuTicket) == Result::NotReady &&
                cpuConsumer->beginFrame(gpuTicket) == Result::Ok &&
                cpuConsumer->recordedFrame(gpuTicket) == Result::Ok &&
                cpuConsumer->completeFrame(gpuTicket) == Result::Ok,
            "GPU ticket was incorrectly accepted as an engine-owned copy.");
        drainPrivateEvents();
        auto retiringCopy = std::uint64_t{};
        require(cpuConsumer->reserveDetachedCopy(0, retiringCopy) == Result::Ok &&
                cpuConsumer->advanceReserved(retiringCopy, 0, 0, inputs) == Result::Ok &&
                cpuConsumer->prepareFrame(retiringCopy, system.data(), 1, plane, RibbonMode::Single,
                    draw, copyPrivate, &privateSinks[0]) == Result::Ok &&
                cpuConsumer->stop() == Result::Busy &&
                cpuConsumer->copyPreparedParticles(retiringCopy, nullptr, 0,
                    rawWritten, rawRequired, rawStamp) == Result::NotReady &&
                cpuConsumer->publishDetachedCopy(retiringCopy) == Result::Ok,
            "An accepted detached copy could not retire after stop closed admission.");
        drainPrivateEvents();
        require(cpuConsumer->stop() == Result::Ok, "Detached-copy stop did not finish.");
        drainPrivateEvents();
        require(cpuConsumer->shutdown() == Result::Ok, "Detached-copy playback shutdown failed.");
        drainPrivateEvents();
        cpuConsumer.reset();
        require(CpuRibbonCpuConsumer::create(package, options, 7, limits, 128, 1024, 3072,
                cpuConsumer) == Result::Ok, "Cannot create terminal-frame fixture.");
        auto invalidInput = CpuRibbonGameProperty{};
        const auto missingPort = std::string{"__liberafx_missing_private_input__"};
        std::copy(missingPort.begin(), missingPort.end(), invalidInput.name.begin());
        invalidInput.width = 1;
        auto invalidInputs = CpuRibbonFrameInputs{};
        invalidInputs.properties = &invalidInput;
        invalidInputs.propertyCount = 1;
        invalidInputs.hasTimeScale = true;
        invalidInputs.timeScale = 0.5;
        auto failedFrame = std::uint64_t{};
        auto deniedFrame = std::uint64_t{37};
        require(cpuConsumer->reserveFrame(0, failedFrame) == Result::Ok &&
                cpuConsumer->advanceReserved(failedFrame, 0, 0, invalidInputs) != Result::Ok &&
                cpuConsumer->copyPreparedParticles(failedFrame, nullptr, 0,
                    rawWritten, rawRequired, rawStamp) == Result::NotReady &&
                cpuConsumer->reserveFrame(1, deniedFrame) == Result::NotReady && deniedFrame == 37 &&
                cpuConsumer->abandonFrame(failedFrame) == Result::NotReady &&
                cpuConsumer->shutdown() == Result::NotReady,
            "A failed private frame did not isolate its reservation.");
        auto shutdownStatus = Result::CounterOverflow;
        require(cpuConsumer->discardDetachedForTeardown(shutdownStatus) == Result::Busy &&
                shutdownStatus == Result::CounterOverflow,
            "Detached teardown incorrectly accepted an outstanding GPU ticket.");
        // No real GPU work was submitted by this test; a real adapter must
        // retain a quarantined consumer and all engine resources.
        cpuConsumer.reset();

        require(CpuRibbonCpuConsumer::create(package, options, 7, limits, 128, 1024, 3072,
                cpuConsumer) == Result::Ok, "Cannot create failed detached-frame fixture.");
        auto failedDetached = std::uint64_t{};
        require(cpuConsumer->reserveDetachedCopy(0, failedDetached) == Result::Ok &&
                cpuConsumer->advanceReserved(failedDetached, 0, 0, invalidInputs) != Result::Ok &&
                cpuConsumer->reserveDetachedCopy(1, deniedFrame) == Result::NotReady,
            "Failed detached frame did not quarantine its Host.");
        auto weakFailed = std::weak_ptr<CpuRibbonCpuConsumer>{cpuConsumer};
        shutdownStatus = static_cast<Result>(255);
        require(cpuConsumer->discardDetachedForTeardown(shutdownStatus) == Result::Ok &&
                shutdownStatus != static_cast<Result>(255) &&
                cpuConsumer->advance(0, 0) != Result::Ok,
            "Failed detached consumer was not destructively retired.");
        cpuConsumer.reset();
        require(weakFailed.expired(), "Failed detached consumer retained itself after teardown.");

        require(CpuRibbonCpuConsumer::create(package, options, 7, limits, 128, 1024, 3072,
                cpuConsumer) == Result::Ok, "Cannot create rejecting-copy fixture.");
        auto copyReentry = std::pair<CpuRibbonCpuConsumer*, Result>{cpuConsumer.get(), Result::Ok};
        const auto rejectCopy = [](void* context, const CpuRibbonCpuStamp&, RenderBatch) noexcept -> bool {
            auto& state = *static_cast<std::pair<CpuRibbonCpuConsumer*, Result>*>(context);
            auto cleanupStatus = Result::Ok;
            state.second = state.first->discardDetachedForTeardown(cleanupStatus);
            return false;
        };
        auto rejectedTicket = std::uint64_t{};
        require(cpuConsumer->reserveDetachedCopy(0, rejectedTicket) == Result::Ok &&
                cpuConsumer->advanceReserved(rejectedTicket, 0, 0, inputs) == Result::Ok &&
                cpuConsumer->prepareFrame(rejectedTicket, system.data(), 1, plane, RibbonMode::Single,
                    draw, rejectCopy, &copyReentry) != Result::Ok && copyReentry.second == Result::Busy,
            "Copy rejection or reentrant teardown did not fail safely.");
        auto weakRejected = std::weak_ptr<CpuRibbonCpuConsumer>{cpuConsumer};
        require(cpuConsumer->discardDetachedForTeardown(shutdownStatus) == Result::Ok,
            "Rejected detached copy could not be retired.");
        cpuConsumer.reset();
        require(weakRejected.expired(), "Rejected detached copy retained its Host.");
        }
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
