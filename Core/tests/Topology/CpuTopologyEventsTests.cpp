#include "../../Source/Topology/LbCpuTopologyEvents.h"
#include "liberafx/engine/Topology/LbTopologyRibbon.h"
#include <array>
#include <limits>
#include <utility>
#include "../TestCheck.h"

namespace {
using namespace liberafx;
using namespace liberafx::topology;

auto birth(std::uint64_t id, double x) -> CpuParticleLifecycleEvent
{
    auto event = CpuParticleLifecycleEvent{};
    event.kind = CpuParticleLifecycleKind::Birth;
    event.particleId = id;
    event.position[0] = x;
    return event;
}

auto death(std::uint64_t id) -> CpuParticleLifecycleEvent
{
    auto event = CpuParticleLifecycleEvent{};
    event.kind = CpuParticleLifecycleKind::Death;
    event.particleId = id;
    return event;
}

auto snapshot(NodeRef domain, std::uint64_t id, double x) -> Node
{
    auto node = Node{};
    node.ref = domain;
    node.ref.particle = id;
    node.position[0] = x;
    node.order = static_cast<std::int64_t>(id);
    return node;
}

auto sameEvent(const SequentialEvent& a, const SequentialEvent& b) -> bool
{
    return a.kind == b.kind && compare(a.node.ref, b.node.ref) == 0 &&
        a.node.group == b.node.group && a.node.order == b.node.order &&
        a.node.position[0] == b.node.position[0] &&
        a.node.position[1] == b.node.position[1] &&
        a.node.position[2] == b.node.position[2];
}

struct SequentialBuffers {
    std::array<Node, 8> nodes{};
    std::array<Edge, 8> edges{};
    std::array<SequentialTail, 2> tails{};

    auto storage() -> SequentialStorage
    {
        return {nodes.data(), nodes.size(), edges.data(), edges.size(), tails.data(), tails.size()};
    }
};

void conversionBoundaries()
{
    auto domain = NodeRef{};
    domain.scope = 1;
    domain.generation = 2;
    domain.system[0] = 3;
    auto event = death(7);
    event.position[0] = (std::numeric_limits<double>::quiet_NaN)();
    event.position[1] = (std::numeric_limits<double>::quiet_NaN)();
    event.position[2] = (std::numeric_limits<double>::quiet_NaN)();
    auto output = SequentialEvent{};
    auto written = std::size_t{99};
    LIBERAFX_CHECK(convertCpuTopologyEvents(domain, &event, 1, &output, 1, written) == Result::Ok &&
        written == 1 && output.kind == SequentialEventKind::Death);
    auto expected = domain;
    expected.particle = 7;
    LIBERAFX_CHECK(compare(output.node.ref, expected) == 0 &&
        output.node.position[0] == 0 && output.node.position[1] == 0 && output.node.position[2] == 0);

    auto before = output;
    auto invalidDomain = domain;
    invalidDomain.scope = 0;
    written = 99;
    LIBERAFX_CHECK(convertCpuTopologyEvents(invalidDomain, &event, 1, &output, 1, written) ==
        Result::InvalidArgument && written == 0 && sameEvent(output, before));
    invalidDomain = domain;
    invalidDomain.generation = 0;
    written = 99;
    LIBERAFX_CHECK(convertCpuTopologyEvents(invalidDomain, &event, 1, &output, 1, written) ==
        Result::InvalidArgument && written == 0 && sameEvent(output, before));
    written = 99;
    LIBERAFX_CHECK(convertCpuTopologyEvents(domain, nullptr, 1, &output, 1, written) ==
        Result::InvalidArgument && written == 0 && sameEvent(output, before));
    written = 99;
    LIBERAFX_CHECK(convertCpuTopologyEvents(domain, nullptr, 0, nullptr, 0, written) ==
        Result::Ok && written == 0);
}

void failures()
{
    auto domain = NodeRef{};
    domain.scope = 1;
    domain.generation = 1;
    domain.system[0] = 3;
    auto events = std::array<CpuParticleLifecycleEvent, 2>{birth(1, 0), birth(2, 1)};
    auto output = std::array<SequentialEvent, 2>{};
    output[0].node.ref.particle = 77;
    output[1].node.ref.particle = 88;
    auto before = output;
    auto written = std::size_t{99};
    LIBERAFX_CHECK(convertCpuTopologyEvents(domain, events.data(), events.size(), output.data(), 1, written)
        == Result::InsufficientWork && written == 0);
    LIBERAFX_CHECK(sameEvent(output[0], before[0]) && sameEvent(output[1], before[1]));
    events[1].position[0] = (std::numeric_limits<double>::quiet_NaN)();
    LIBERAFX_CHECK(convertCpuTopologyEvents(domain, events.data(), events.size(), output.data(), output.size(), written)
        == Result::NonFinite && written == 0);
    LIBERAFX_CHECK(sameEvent(output[0], before[0]) && sameEvent(output[1], before[1]));
    events[1] = birth(0, 0);
    LIBERAFX_CHECK(convertCpuTopologyEvents(domain, events.data(), events.size(), output.data(), output.size(), written)
        == Result::InvalidHandle && written == 0);
    events[1] = birth((std::numeric_limits<std::uint64_t>::max)(), 0);
    LIBERAFX_CHECK(convertCpuTopologyEvents(domain, events.data(), events.size(), output.data(), output.size(), written)
        == Result::InvalidHandle && written == 0);
    events[1] = birth(2, 0);
    events[1].kind = static_cast<CpuParticleLifecycleKind>(99);
    LIBERAFX_CHECK(convertCpuTopologyEvents(domain, events.data(), events.size(), output.data(), output.size(), written)
        == Result::InvalidArgument && written == 0);
    LIBERAFX_CHECK(sameEvent(output[0], before[0]) && sameEvent(output[1], before[1]));
    domain.particle = 1;
    LIBERAFX_CHECK(convertCpuTopologyEvents(domain, nullptr, 0, nullptr, 0, written)
        == Result::InvalidArgument && written == 0);
}
}

int main()
{
    auto root = NodeRef{};
    root.scope = 12;
    root.generation = 1;
    root.system[0] = 9;
    auto child = root;
    child.owner[0] = 4;
    child.instance = 15;
    conversionBoundaries();
    failures();
}
