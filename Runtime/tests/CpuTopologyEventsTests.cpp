#include "liberafx/LbCpuTopologyEvents.h"
#include "liberafx/LbCpuRibbonStyles.h"
#include "liberafx/LbTopologyRibbon.h"
#include <array>
#include <limits>
#include <utility>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>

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

void journalToRibbon(NodeRef domain)
{
    auto initial = SequentialState{};
    assert(resetSequential(domain, 7, initial) == Result::Ok);
    auto journal = std::array<CpuParticleLifecycleEvent, 3>{birth(1, 0), birth(2, 1), birth(3, 2)};
    auto converted = std::array<SequentialEvent, 8>{};
    auto written = std::size_t{};
    assert(convertCpuTopologyEvents(domain, journal.data(), journal.size(), converted.data(),
        converted.size(), written) == Result::Ok && written == 3);
    auto nodes = std::array<Node, 3>{snapshot(domain, 1, 0), snapshot(domain, 2, 1), snapshot(domain, 3, 2)};
    auto firstStorage = SequentialBuffers{};
    auto first = SequentialState{};
    assert(updateSequential(initial, converted.data(), written, nodes.data(), nodes.size(),
        firstStorage.storage(), first) == Result::Ok && first.view.edgeCount == 2);

    // Transient 4 dies before the snapshot, so 5 cannot connect back to 3.
    // The later 5->6 edge must still render as its own strip.
    auto nextJournal = std::array<CpuParticleLifecycleEvent, 5>{
        death(2), birth(4, 3), death(4), birth(5, 4), birth(6, 5)};
    assert(convertCpuTopologyEvents(domain, nextJournal.data(), nextJournal.size(), converted.data(),
        converted.size(), written) == Result::Ok && written == 5);
    auto finalNodes = std::array<Node, 4>{
        snapshot(domain, 1, 0), snapshot(domain, 3, 2), snapshot(domain, 5, 8), snapshot(domain, 6, 9)};
    assert(converted[3].node.position[0] == 4 && converted[4].node.position[0] == 5);
    auto limitedStorage = SequentialBuffers{};
    auto limited = limitedStorage.storage();
    limited.nodeCapacity = 3;
    auto failed = SequentialState{};
    assert(updateSequential(first, converted.data(), written, finalNodes.data(), finalNodes.size(),
        limited, failed) == Result::InsufficientWork);
    assert(first.view.nodeCount == 3 && first.view.edgeCount == 2);
    auto secondStorage = SequentialBuffers{};
    auto second = SequentialState{};
    // Retry with the same retained events and matching snapshot after capacity failure.
    assert(updateSequential(first, converted.data(), written, finalNodes.data(), finalNodes.size(),
        secondStorage.storage(), second) == Result::Ok);
    assert(second.view.edgeCount == 1 && second.view.edges[0].sourceRef.particle == 5 &&
        second.view.edges[0].targetRef.particle == 6 && first.view.edgeCount == 2);
    assert(second.view.nodeCount == 4 && second.view.nodes[2].ref.particle == 5 &&
        second.view.nodes[2].position[0] == 8 && second.view.nodes[3].ref.particle == 6 &&
        second.view.nodes[3].position[0] == 9);

    // The active particle storage order need not match sorted topology order.
    auto particles = std::array<CpuParticleSnapshot, 4>{};
    auto particleScratch = std::array<std::size_t, 4>{};
    for (auto i = std::size_t{}; i < particles.size(); ++i)
    {
        const auto nodeIndex = particles.size() - i - 1;
        particles[i].id = finalNodes[nodeIndex].ref.particle;
        particles[i].position[0] = finalNodes[nodeIndex].position[0];
        particles[i].size[0] = static_cast<double>(particles[i].id);
        particles[i].color[0] = static_cast<double>(particles[i].id) / 10;
    }
    auto styles = std::array<RibbonStyle, 4>{};
    assert(alignCpuRibbonStyles(domain, second.view.nodes, second.view.nodeCount,
        particles.data(), particles.size(), 0.5, particleScratch.data(), particleScratch.size(),
        styles.data(), styles.size(), written) == Result::Ok && written == 4 &&
        styles[2].ref.particle == 5 && styles[2].width == 2.5 && styles[2].color[0] == 0.5 &&
        styles[3].ref.particle == 6 && styles[3].width == 3 && styles[3].color[0] == 0.6);
    auto nodesWork = std::array<PathNodeWork, 4>{};
    auto edgeWork = std::array<std::size_t, 1>{};
    auto queue = std::array<std::size_t, 4>{};
    auto paths = std::array<Path, 1>{};
    auto pathIndices = std::array<std::size_t, 2>{};
    auto points = std::array<LibraFlexiblePoint, 2>{};
    auto ranges = std::array<RibbonPath, 1>{};
    auto vertices = std::array<LibraSpriteVertex, 4>{};
    auto indices = std::array<std::uint32_t, 6>{};
    auto work = RibbonWork{nodesWork.data(), nodesWork.size(), edgeWork.data(), edgeWork.size(),
        queue.data(), queue.size(), paths.data(), paths.size(), pathIndices.data(), pathIndices.size(),
        points.data(), points.size()};
    auto output = RibbonOutput{ranges.data(), ranges.size(), vertices.data(), vertices.size(),
        indices.data(), indices.size()};
    auto counts = RibbonCounts{};
    auto diagnostic = RibbonDiagnostic{};
    auto pathDiagnostic = PathDiagnostic{};
    auto options = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    assert(buildRibbon(second.view, 7, styles.data(), styles.size(), options, work, output,
        counts, diagnostic, pathDiagnostic) == Result::Ok);
    assert(counts.paths == 1 && counts.vertices == 4 && counts.indices == 6 &&
        vertices[0].x == 8 && vertices[2].x == 9 &&
        vertices[0].r == 0.5f && vertices[2].r == 0.6f);
    auto otherStyles = styles;
    for (auto& style : otherStyles)
    {
        style.width = 2;
    }
    auto otherRanges = std::array<RibbonPath, 1>{};
    auto otherVertices = std::array<LibraSpriteVertex, 4>{};
    auto otherIndices = std::array<std::uint32_t, 6>{};
    auto otherOutput = RibbonOutput{otherRanges.data(), otherRanges.size(), otherVertices.data(),
        otherVertices.size(), otherIndices.data(), otherIndices.size()};
    assert(buildRibbon(second.view, 7, otherStyles.data(), otherStyles.size(), options, work,
        otherOutput, counts, diagnostic, pathDiagnostic) == Result::Ok);
    assert(otherVertices[0].z != vertices[0].z && vertices[0].x == 8 &&
        second.view.edgeCount == 1);
}

void styleBoundaries()
{
    auto domain = NodeRef{};
    domain.scope = 1;
    domain.generation = 1;
    domain.system[0] = 3;
    auto nodes = std::array<Node, 2>{snapshot(domain, 1, 0), snapshot(domain, 2, 1)};
    auto particles = std::array<CpuParticleSnapshot, 2>{};
    particles[0].id = 2;
    particles[0].position[0] = 1;
    particles[1].id = 1;
    auto scratch = std::array<std::size_t, 2>{};
    auto styles = std::array<RibbonStyle, 2>{};
    styles[0].width = 77;
    styles[1].width = 88;
    auto written = std::size_t{99};
    auto align = [&](double scale, std::size_t nodeCount, std::size_t particleCount,
                     std::size_t scratchCapacity, std::size_t outputCapacity) {
        return alignCpuRibbonStyles(domain, nodes.data(), nodeCount, particles.data(), particleCount,
            scale, scratch.data(), scratchCapacity, styles.data(), outputCapacity, written);
    };
    assert(align(1, 2, 2, 1, 2) == Result::InsufficientWork && written == 0);
    assert(align(1, 2, 2, 2, 1) == Result::InsufficientWork && written == 0);
    assert(align(-1, 2, 2, 2, 2) == Result::InvalidArgument && written == 0);
    assert(align((std::numeric_limits<double>::quiet_NaN)(), 2, 2, 2, 2) ==
        Result::NonFinite && written == 0);
    assert(align(1, 2, 1, 2, 2) == Result::InvalidHandle && written == 0);
    particles[0].id = 1;
    assert(align(1, 2, 2, 2, 2) == Result::InvalidHandle && written == 0);
    particles[0].id = 2;
    particles[0].position[0] = 2;
    assert(align(1, 2, 2, 2, 2) == Result::InvalidHandle && written == 0);
    particles[0].position[0] = (std::numeric_limits<double>::quiet_NaN)();
    assert(align(1, 2, 2, 2, 2) == Result::NonFinite && written == 0);
    particles[0].position[0] = 1;
    particles[0].color[1] = (std::numeric_limits<double>::quiet_NaN)();
    assert(align(1, 2, 2, 2, 2) == Result::NonFinite && written == 0);
    particles[0].color[1] = 1;
    particles[0].size[0] = -1;
    assert(align(1, 2, 2, 2, 2) == Result::InvalidArgument && written == 0);
    particles[0].size[0] = (std::numeric_limits<double>::infinity)();
    assert(align(1, 2, 2, 2, 2) == Result::NonFinite && written == 0);
    particles[0].size[0] = (std::numeric_limits<double>::max)();
    assert(align(2, 2, 2, 2, 2) == Result::ArithmeticOverflow && written == 0);
    assert(styles[0].width == 77 && styles[1].width == 88);
    particles[0].size[0] = 1;
    auto staleDomain = domain;
    ++staleDomain.scope;
    assert(alignCpuRibbonStyles(staleDomain, nodes.data(), nodes.size(), particles.data(), particles.size(),
        1, scratch.data(), scratch.size(), styles.data(), styles.size(), written) == Result::InvalidHandle &&
        written == 0 && styles[0].width == 77);
    auto invalidDomain = domain;
    invalidDomain.particle = 1;
    assert(alignCpuRibbonStyles(invalidDomain, nodes.data(), nodes.size(), particles.data(), particles.size(),
        1, scratch.data(), scratch.size(), styles.data(), styles.size(), written) == Result::InvalidArgument &&
        written == 0);
    auto secondNode = nodes[1];
    nodes[1] = nodes[0];
    assert(align(1, 2, 2, 2, 2) == Result::InvalidHandle && written == 0);
    nodes[1] = secondNode;
    assert(styles[0].width == 77 && styles[1].width == 88);
    assert(align(0, 2, 2, 2, 2) == Result::Ok && written == 2 &&
        styles[0].width == 0 && styles[1].width == 0);
    particles[0].size[0] = 3;
    particles[1].size[0] = 2;
    assert(align(1, 2, 2, 2, 2) == Result::Ok);
    const auto unsortedStyles = styles;
    std::swap(particles[0], particles[1]);
    assert(align(1, 2, 2, 2, 2) == Result::Ok && written == 2 &&
        compare(styles[0].ref, unsortedStyles[0].ref) == 0 &&
        compare(styles[1].ref, unsortedStyles[1].ref) == 0 &&
        styles[0].width == unsortedStyles[0].width &&
        styles[1].width == unsortedStyles[1].width);
    particles[1].id = particles[0].id;
    assert(align(1, 2, 2, 2, 2) == Result::InvalidHandle && written == 0);
    assert(alignCpuRibbonStyles(domain, nullptr, 0, nullptr, 0, 1,
        nullptr, 0, nullptr, 0, written) == Result::Ok && written == 0);
}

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
    assert(convertCpuTopologyEvents(domain, &event, 1, &output, 1, written) == Result::Ok &&
        written == 1 && output.kind == SequentialEventKind::Death);
    auto expected = domain;
    expected.particle = 7;
    assert(compare(output.node.ref, expected) == 0 &&
        output.node.position[0] == 0 && output.node.position[1] == 0 && output.node.position[2] == 0);

    auto before = output;
    auto invalidDomain = domain;
    invalidDomain.scope = 0;
    written = 99;
    assert(convertCpuTopologyEvents(invalidDomain, &event, 1, &output, 1, written) ==
        Result::InvalidArgument && written == 0 && sameEvent(output, before));
    invalidDomain = domain;
    invalidDomain.generation = 0;
    written = 99;
    assert(convertCpuTopologyEvents(invalidDomain, &event, 1, &output, 1, written) ==
        Result::InvalidArgument && written == 0 && sameEvent(output, before));
    written = 99;
    assert(convertCpuTopologyEvents(domain, nullptr, 1, &output, 1, written) ==
        Result::InvalidArgument && written == 0 && sameEvent(output, before));
    written = 99;
    assert(convertCpuTopologyEvents(domain, nullptr, 0, nullptr, 0, written) ==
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
    assert(convertCpuTopologyEvents(domain, events.data(), events.size(), output.data(), 1, written)
        == Result::InsufficientWork && written == 0);
    assert(sameEvent(output[0], before[0]) && sameEvent(output[1], before[1]));
    events[1].position[0] = (std::numeric_limits<double>::quiet_NaN)();
    assert(convertCpuTopologyEvents(domain, events.data(), events.size(), output.data(), output.size(), written)
        == Result::NonFinite && written == 0);
    assert(sameEvent(output[0], before[0]) && sameEvent(output[1], before[1]));
    events[1] = birth(0, 0);
    assert(convertCpuTopologyEvents(domain, events.data(), events.size(), output.data(), output.size(), written)
        == Result::InvalidHandle && written == 0);
    events[1] = birth((std::numeric_limits<std::uint64_t>::max)(), 0);
    assert(convertCpuTopologyEvents(domain, events.data(), events.size(), output.data(), output.size(), written)
        == Result::InvalidHandle && written == 0);
    events[1] = birth(2, 0);
    events[1].kind = static_cast<CpuParticleLifecycleKind>(99);
    assert(convertCpuTopologyEvents(domain, events.data(), events.size(), output.data(), output.size(), written)
        == Result::InvalidArgument && written == 0);
    assert(sameEvent(output[0], before[0]) && sameEvent(output[1], before[1]));
    domain.particle = 1;
    assert(convertCpuTopologyEvents(domain, nullptr, 0, nullptr, 0, written)
        == Result::InvalidArgument && written == 0);
}
}

int main()
{
    auto root = NodeRef{};
    root.scope = 12;
    root.generation = 1;
    root.system[0] = 9;
    journalToRibbon(root);
    auto child = root;
    child.owner[0] = 4;
    child.instance = 15;
    journalToRibbon(child);
    conversionBoundaries();
    styleBoundaries();
    failures();
}
