#pragma once
// Small packages whose root and groups live, end and answer in every way the host knows (ScopeRecordTests, StopTests).
#include "ScopedPackageFixture.h"
#include <algorithm>
#include <utility>

namespace scope_life_packages {
using namespace liberafx;
using namespace scoped_package_fixture;

constexpr auto kLbSmallCapacity = std::uint32_t{64};

struct Constant final { std::uint8_t node; double value; };
struct Signal final { std::uint8_t node; Id type; };

// A scope's program: its constants and Signals, and four values every scope reads: the effect time (90), the instance's
// real age (91), Time Since Finish (92) and the Progress of Finish (93).
inline auto program(const std::vector<Constant>& constants, const std::vector<Signal>& signals) -> std::vector<std::uint8_t>
{
    constexpr auto kLbTime = Id{0xc9, 0x82, 0xe1, 0xbe, 0x8f, 0x78, 0x4d, 0x28, 0x9a, 0x65, 0x4f, 0x4a, 0xa4, 0x52, 0x49, 0xe6};
    constexpr auto kLbRealAge = Id{0xc9, 0x82, 0xe1, 0xbe, 0x8f, 0x78, 0x4d, 0x28, 0x9a, 0x65, 0x4f, 0x4a, 0xa4, 0x52, 0x49, 0xe9};
    constexpr auto kLbFinishTime = Id{0x4a, 0x94, 0xe8, 0x82, 0x39, 0xe8, 0x4e, 0xfb, 0x92, 0xc7, 0x18, 0, 0, 0, 0, 0x54};
    constexpr auto kLbFinishProgress = Id{0x4a, 0x94, 0xe8, 0x82, 0x39, 0xe8, 0x4e, 0xfb, 0x92, 0xc7, 0x18, 0, 0, 0, 0, 0x55};
    const auto values = std::array<Id, 4>{kLbTime, kLbRealAge, kLbFinishTime, kLbFinishProgress};
    auto bytes = binary(constants.size() + signals.size() + values.size());
    auto index = std::size_t{};
    for (const auto& item : constants) constant(bytes, index++, id(item.node), item.value);
    for (const auto& item : signals) signal(bytes, index++, id(item.node), item.type);
    for (auto value = std::size_t{}; value < values.size(); ++value, ++index) {
        const auto offset = 16 + index * 256;
        const auto node = id(static_cast<std::uint8_t>(90 + value));
        std::copy(node.begin(), node.end(), bytes.begin() + static_cast<std::ptrdiff_t>(offset));
        bytes[offset + 16] = 40;
        bytes[offset + 17] = 1;
        std::copy(values[value].begin(), values[value].end(), bytes.begin() + static_cast<std::ptrdiff_t>(offset + 24));
        write32(bytes, offset + 40, 1);
        for (auto input = 0u; input < 4; ++input) write32(bytes, offset + 48 + input * 8, UINT32_MAX);
    }
    return runtime_test_fixture::promoteSimpleProgram(bytes);
}
inline auto particlesOf(std::uint32_t burst, double rate) -> std::vector<std::uint8_t>
{
    auto bytes = cpuParticlePayload();
    constexpr auto kLbCapacityOffset = std::size_t{24}, kLbRateOffset = std::size_t{36}, kLbBurstOffset = std::size_t{44};
    write32(bytes, kLbCapacityOffset, kLbSmallCapacity);
    write32(bytes, kLbBurstOffset, burst);
    std::memcpy(bytes.data() + kLbRateOffset, &rate, sizeof(rate));
    return bytes;
}
inline auto child(std::uint8_t container, std::uint8_t type, double life) -> SpawnablePackageTemplate
{
    auto stage = package().templates[0];
    stage.containerId = id(container);
    stage.signalTypeId = id(type);
    stage.bytecode = program({{1, life}}, {{2, kLbSignalPassthroughTypeId}});
    return stage;
}
// On Start spawns a child of 2 s (42).
inline auto single(bool delayedRoute = false) -> SpawnablePackage
{
    constexpr auto kLbDelay = 0.75;
    auto data = package(delayedRoute, kLbDelay);
    data.parentBytecode = program(delayedRoute ? std::vector<Constant>{{5, kLbDelay}} : std::vector<Constant>{}, {{42, id(77)}});
    data.templates[0] = child(42, 77, 2);
    return data;
}
// Particles in both scopes; the child answers Owner Destroy with a Signal, and On Destroy spawns another child.
inline auto listening(bool delayedRoute = false) -> SpawnablePackage
{
    auto data = single(delayedRoute);
    data.templates[0].lifecycle->ownerDestroyNodeId = id(2);
    data.templates[0].cpuPrograms = particlesOf(1, 5);
    data.cpuPrograms = particlesOf(2, 4);
    data.onDestroyNodeId = id(42);
    return data;
}
// A launch of 2 s whose Destroy starts a second stage of 1 s; ends by itself.
inline auto launch() -> SpawnablePackage
{
    auto data = single();
    data.autoDestroyWhenIdle = true;
    data.templates[0].cpuPrograms = particlesOf(1, 5);
    data.templates.push_back(child(43, 78, 1));
    data.parentBytecode = program({}, {{42, id(77)}, {43, id(78)}});
    auto route = SpawnablePackageDestroyRoute{};
    route.sourceContainerId = id(42);
    route.targetContainerId = id(43);
    data.destroyRoutes.push_back(route);
    return data;
}
// A group in a group: the outer one lives 2 s, its On Start spawns an inner one of 5 s (Owner Destroy: its Signal).
inline auto nested() -> SpawnablePackage
{
    auto data = listening();
    data.templates[0].bytecode = program({{1, 2}}, {{2, kLbSignalPassthroughTypeId}, {50, id(79)}});
    data.templates[0].lifecycle->onStartNodeId = id(50);
    auto inner = child(50, 79, 5);
    inner.parentContainerId = id(42);
    inner.lifecycle->ownerDestroyNodeId = id(2);
    inner.cpuPrograms = particlesOf(1, 3);
    data.templates.push_back(std::move(inner));
    return data;
}
// GPU particles the CPU only knows a bound of, ending by itself or not.
inline auto gpuParticles(bool automatic) -> SpawnablePackage
{
    auto data = single();
    data.autoDestroyWhenIdle = automatic;
    data.rootGpuLifetime = 2.5;
    data.rootGpuFinishLifetime = 1.25;
    data.rootGpu = data.rootGpuLifetimeKnown = data.rootGpuFinishLifetimeKnown = true;
    return data;
}
// An Effect node: an instance without a Life Time that ends once nothing in it is left.
inline auto effectNode() -> SpawnablePackage
{
    auto data = nested();
    data.templates[0].lifecycle->lifeNodeId.reset();
    data.templates[0].endWhenIdle = true;
    data.templates[0].cpuPrograms.clear();
    data.autoDestroyWhenIdle = true;
    data.onDestroyNodeId.reset();
    data.cpuPrograms.clear();
    return data;
}
// The same with GPU particles of at most 2.5 s: its Destroy (natural) waits for them, and here for the inner group.
inline auto effectNodeGpu() -> SpawnablePackage
{
    auto data = effectNode();
    data.templates[1].bytecode = child(50, 79, 1).bytecode;
    data.templates[1].cpuPrograms.clear();
    data.templates[0].gpuLifetime = SpawnablePackageGpuLifetime{2.5, true, 1.25, true};
    return data;
}
// A group of 2 s whose own On Destroy spawns an inner group of 1 s: its Destroy (natural) waits for that one.
inline auto groupOnDestroy() -> SpawnablePackage
{
    auto data = nested();
    data.templates[0].onDestroyNodeId = id(50);
    data.templates[0].lifecycle->onStartNodeId.reset();
    data.templates[1].bytecode = child(50, 79, 1).bytecode;
    return data;
}
// The same in an Effect node: On Destroy comes when the rest of it is over.
inline auto effectNodeOnDestroy() -> SpawnablePackage
{
    auto data = effectNodeGpu();
    data.templates[0].onDestroyNodeId = id(50);
    data.templates[0].lifecycle->onStartNodeId.reset();
    return data;
}
// An Effect node that holds a launch whose Destroy starts a second stage: it lasts until the second stage is over.
inline auto effectNodeLaunch() -> SpawnablePackage
{
    auto data = effectNode();
    data.templates[1] = child(50, 79, 2);
    data.templates[1].parentContainerId = id(42);
    data.templates.push_back(child(51, 80, 1));
    data.templates[2].parentContainerId = id(42);
    data.templates[0].bytecode = program({{1, 2}}, {{2, kLbSignalPassthroughTypeId}, {50, id(79)}, {51, id(80)}});
    auto route = SpawnablePackageDestroyRoute{};
    route.sourceContainerId = id(50);
    route.targetContainerId = id(51);
    data.destroyRoutes.push_back(route);
    return data;
}
} // namespace scope_life_packages
