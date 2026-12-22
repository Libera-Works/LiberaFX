#include "liberafx/engine/Topology/LbTopologySequential.h"
#include "../../Source/Topology/LbTopologySequentialScratchInternal.h"
#include <algorithm>
#include <array>
#include <limits>
#include "../TestCheck.h"

namespace {
using namespace liberafx;
using namespace liberafx::topology;

auto makeNode(std::uint64_t id, std::uint64_t group, std::int64_t order) -> Node
{
    auto node = Node{};
    node.ref.scope = 7;
    node.ref.generation = 3;
    node.ref.system[0] = 9;
    node.ref.particle = id;
    node.group = group;
    node.order = order;
    node.position[0] = static_cast<double>(id);
    return node;
}

auto spawn(Node node) -> SequentialEvent
{
    return {SequentialEventKind::Spawn, node};
}

auto death(Node node) -> SequentialEvent
{
    return {SequentialEventKind::Death, node};
}

struct Buffer {
    std::array<Node, 16> nodes{};
    std::array<Edge, 16> edges{};
    std::array<SequentialTail, 16> tails{};

    auto storage() -> SequentialStorage
    {
        return {nodes.data(), nodes.size(), edges.data(), edges.size(), tails.data(), tails.size()};
    }
};

auto hasEdge(View view, std::uint64_t source, std::uint64_t target) -> bool
{
    for (auto i = std::size_t{}; i < view.edgeCount; ++i)
    {
        if (view.edges[i].sourceRef.particle == source && view.edges[i].targetRef.particle == target)
        {
            return true;
        }
    }
    return false;
}

auto sameNode(const Node& a, const Node& b) -> bool
{
    return compare(a.ref, b.ref) == 0 && a.group == b.group && a.order == b.order &&
        a.position[0] == b.position[0] && a.position[1] == b.position[1] &&
        a.position[2] == b.position[2];
}

auto sameEdge(const Edge& a, const Edge& b) -> bool
{
    return a.source == b.source && a.target == b.target && a.relation == b.relation &&
        a.weight == b.weight && a.directed == b.directed &&
        compare(a.sourceRef, b.sourceRef) == 0 && compare(a.targetRef, b.targetRef) == 0;
}

auto sameTail(const SequentialTail& a, const SequentialTail& b) -> bool
{
    return a.group == b.group && a.order == b.order && compare(a.ref, b.ref) == 0;
}

void assertEmpty(const SequentialState& state)
{
    auto empty = SequentialState{};
    LIBERAFX_CHECK(compare(state.domain, empty.domain) == 0 && state.relation == 0 &&
        state.lastParticle == 0 && state.view.nodes == nullptr && state.view.nodeCount == 0 &&
        state.view.edges == nullptr && state.view.edgeCount == 0 &&
        state.tails == nullptr && state.tailCount == 0);
}

struct GuardedBuffer {
    std::array<Node, 8> nodes{};
    std::array<Edge, 8> edges{};
    std::array<SequentialTail, 6> tails{};

    void initialize()
    {
        for (auto i = std::size_t{}; i < nodes.size(); ++i)
        {
            nodes[i] = makeNode(1000 + i, 100 + i, static_cast<std::int64_t>(i));
        }
        for (auto i = std::size_t{}; i < edges.size(); ++i)
        {
            edges[i] = {i + 11, i + 21, 100, 2, false, nodes[i].ref, nodes[i].ref};
        }
        for (auto i = std::size_t{}; i < tails.size(); ++i)
        {
            tails[i] = {200 + i, static_cast<std::int64_t>(i), nodes[i].ref};
        }
    }

    auto storage(std::size_t nodeCapacity = 6, std::size_t edgeCapacity = 6,
        std::size_t tailCapacity = 4) -> SequentialStorage
    {
        return {nodes.data() + 1, nodeCapacity, edges.data() + 1, edgeCapacity,
            tails.data() + 1, tailCapacity};
    }
};

void assertSameBuffer(const GuardedBuffer& a, const GuardedBuffer& b)
{
    for (auto i = std::size_t{}; i < a.nodes.size(); ++i)
    {
        LIBERAFX_CHECK(sameNode(a.nodes[i], b.nodes[i]));
    }
    for (auto i = std::size_t{}; i < a.edges.size(); ++i)
    {
        LIBERAFX_CHECK(sameEdge(a.edges[i], b.edges[i]));
    }
    for (auto i = std::size_t{}; i < a.tails.size(); ++i)
    {
        LIBERAFX_CHECK(sameTail(a.tails[i], b.tails[i]));
    }
}

void intermediateFailurePreservesPrevious()
{
    auto one = makeNode(1, 0, 1);
    auto two = makeNode(2, 0, 2);
    auto three = makeNode(3, 0, 3);
    auto four = makeNode(4, 0, 4);
    auto five = makeNode(5, 0, 5);
    auto domain = one.ref;
    domain.particle = 0;
    auto empty = SequentialState{};
    LIBERAFX_CHECK(resetSequential(domain, 19, empty) == Result::Ok);
    auto births = std::array<SequentialEvent, 3>{spawn(one), spawn(two), spawn(three)};
    auto initial = std::array<Node, 3>{one, two, three};
    auto oldStorage = GuardedBuffer{};
    oldStorage.initialize();
    auto old = SequentialState{};
    LIBERAFX_CHECK(updateSequential(empty, births.data(), births.size(), initial.data(), initial.size(),
        oldStorage.storage(), old) == Result::Ok);
    auto savedStorage = oldStorage;
    auto savedState = old;

    // The logical sequence contains a death and a successful-size spawn
    // before another spawn would exceed the peak node capacity.
    auto events = std::array<SequentialEvent, 3>{death(two), spawn(four), spawn(five)};
    auto finalNodes = std::array<Node, 4>{one, three, four, five};
    auto output = GuardedBuffer{};
    output.initialize();
    auto outputBefore = output;
    auto failed = old;
    LIBERAFX_CHECK(updateSequential(old, events.data(), events.size(), finalNodes.data(), finalNodes.size(),
        output.storage(3, 6, 4), failed) == Result::InsufficientWork);
    assertEmpty(failed);
    assertSameBuffer(oldStorage, savedStorage);
    LIBERAFX_CHECK(compare(old.domain, savedState.domain) == 0 && old.relation == savedState.relation &&
        old.lastParticle == savedState.lastParticle && old.view.nodes == savedState.view.nodes &&
        old.view.nodeCount == savedState.view.nodeCount && old.view.edges == savedState.view.edges &&
        old.view.edgeCount == savedState.view.edgeCount && old.tails == savedState.tails &&
        old.tailCount == savedState.tailCount);
    LIBERAFX_CHECK(sameNode(output.nodes[0], outputBefore.nodes[0]) &&
        sameNode(output.nodes[4], outputBefore.nodes[4]));
    LIBERAFX_CHECK(sameEdge(output.edges[0], outputBefore.edges[0]) &&
        sameEdge(output.edges[7], outputBefore.edges[7]));
    LIBERAFX_CHECK(sameTail(output.tails[0], outputBefore.tails[0]) &&
        sameTail(output.tails[5], outputBefore.tails[5]));
}

void identityIsolation()
{
    for (auto child = 0u; child < 2; ++child)
    {
        auto one = makeNode(1, 0, 1);
        if (child != 0)
        {
            one.ref.owner[0] = 12;
            one.ref.instance = 34;
        }
        auto domain = one.ref;
        domain.particle = 0;
        auto empty = SequentialState{};
        LIBERAFX_CHECK(resetSequential(domain, 19, empty) == Result::Ok);
        auto initialStorage = GuardedBuffer{};
        initialStorage.initialize();
        auto initial = SequentialState{};
        auto firstBirth = spawn(one);
        LIBERAFX_CHECK(updateSequential(empty, &firstBirth, 1, &one, 1,
            initialStorage.storage(), initial) == Result::Ok);
        auto savedStorage = initialStorage;
        auto savedState = initial;
        auto two = one;
        two.ref.particle = 2;
        two.order = 2;
        auto finalNodes = std::array<Node, 2>{one, two};
        auto output = Buffer{};
        for (auto field = 0u; field < 5; ++field)
        {
            auto altered = one;
            switch (field)
            {
            case 0:
                altered.ref.scope ^= 1;
                break;
            case 1:
                altered.ref.owner[0] ^= 1;
                break;
            case 2:
                altered.ref.instance ^= 1;
                break;
            case 3:
                altered.ref.system[0] ^= 1;
                break;
            default:
                ++altered.ref.generation;
                break;
            }
            auto invalidBirthNode = altered;
            invalidBirthNode.ref.particle = 2;
            invalidBirthNode.order = 2;
            auto invalidBirth = spawn(invalidBirthNode);
            auto invalidDeath = death(altered);
            auto failed = initial;
            LIBERAFX_CHECK(updateSequential(initial, &invalidBirth, 1, finalNodes.data(), finalNodes.size(),
                output.storage(), failed) == Result::InvalidHandle);
            assertEmpty(failed);
            LIBERAFX_CHECK(updateSequential(initial, &invalidDeath, 1, &one, 1,
                output.storage(), failed) == Result::InvalidHandle);
            assertEmpty(failed);
            LIBERAFX_CHECK(updateSequential(initial, nullptr, 0, &altered, 1,
                output.storage(), failed) == Result::InvalidHandle);
            assertEmpty(failed);
            assertSameBuffer(initialStorage, savedStorage);
            LIBERAFX_CHECK(compare(initial.domain, savedState.domain) == 0 &&
                initial.relation == savedState.relation && initial.lastParticle == savedState.lastParticle &&
                initial.view.nodes == savedState.view.nodes && initial.view.nodeCount == savedState.view.nodeCount &&
                initial.view.edges == savedState.view.edges && initial.view.edgeCount == savedState.view.edgeCount &&
                initial.tails == savedState.tails && initial.tailCount == savedState.tailCount);
        }
    }
}

void transientPeakCapacity()
{
    auto one = makeNode(1, 0, 1);
    auto two = makeNode(2, 0, 2);
    auto domain = one.ref;
    domain.particle = 0;
    auto empty = SequentialState{};
    LIBERAFX_CHECK(resetSequential(domain, 19, empty) == Result::Ok);
    auto events = std::array<SequentialEvent, 3>{spawn(one), spawn(two), death(two)};
    auto output = Buffer{};
    auto failed = SequentialState{};
    auto limited = output.storage();
    limited.nodeCapacity = 1;
    LIBERAFX_CHECK(updateSequential(empty, events.data(), events.size(), &one, 1, limited, failed)
        == Result::InsufficientWork);
    assertEmpty(failed);
    limited = output.storage();
    limited.nodeCapacity = 2;
    limited.edgeCapacity = 0;
    LIBERAFX_CHECK(updateSequential(empty, events.data(), events.size(), &one, 1, limited, failed)
        == Result::InsufficientWork);
    assertEmpty(failed);
    limited.edgeCapacity = 1;
    LIBERAFX_CHECK(updateSequential(empty, events.data(), events.size(), &one, 1, limited, failed)
        == Result::Ok);
    LIBERAFX_CHECK(failed.view.nodeCount == 1 && failed.view.edgeCount == 0 &&
        failed.tailCount == 1 && failed.tails[0].ref.particle == 2 && failed.lastParticle == 2);
    LIBERAFX_CHECK(empty.view.nodeCount == 0 && empty.lastParticle == 0);
}

void deadTailWatermarkAndReset()
{
    auto one = makeNode(1, 4, 10);
    auto two = makeNode(2, 4, 20);
    auto domain = one.ref;
    domain.particle = 0;
    auto empty = SequentialState{};
    LIBERAFX_CHECK(resetSequential(domain, 19, empty) == Result::Ok);
    auto initialNodes = std::array<Node, 2>{one, two};
    auto births = std::array<SequentialEvent, 2>{spawn(one), spawn(two)};
    auto initialStorage = Buffer{};
    auto initial = SequentialState{};
    LIBERAFX_CHECK(updateSequential(empty, births.data(), births.size(), initialNodes.data(), initialNodes.size(),
        initialStorage.storage(), initial) == Result::Ok);
    auto died = death(two);
    auto afterStorage = Buffer{};
    auto after = SequentialState{};
    LIBERAFX_CHECK(updateSequential(initial, &died, 1, &one, 1, afterStorage.storage(), after) == Result::Ok);
    LIBERAFX_CHECK(after.view.edgeCount == 0 && after.tailCount == 1 &&
        after.tails[0].order == 20 && compare(after.tails[0].ref, two.ref) == 0);

    auto tooEarly = makeNode(3, 4, 19);
    auto rejectedEvent = spawn(tooEarly);
    auto rejectedNodes = std::array<Node, 2>{one, tooEarly};
    auto nextStorage = Buffer{};
    auto next = SequentialState{};
    LIBERAFX_CHECK(updateSequential(after, &rejectedEvent, 1, rejectedNodes.data(), rejectedNodes.size(),
        nextStorage.storage(), next) == Result::InvalidArgument);
    assertEmpty(next);
    LIBERAFX_CHECK(after.tailCount == 1 && compare(after.tails[0].ref, two.ref) == 0);
    auto tie = makeNode(3, 4, 20);
    auto tieEvent = spawn(tie);
    auto tieNodes = std::array<Node, 2>{one, tie};
    LIBERAFX_CHECK(updateSequential(after, &tieEvent, 1, tieNodes.data(), tieNodes.size(),
        nextStorage.storage(), next) == Result::Ok);
    LIBERAFX_CHECK(next.view.edgeCount == 0 && next.tails[0].ref.particle == 3);

    auto newDomain = domain;
    ++newDomain.generation;
    auto reset = next;
    LIBERAFX_CHECK(resetSequential(newDomain, 19, reset) == Result::Ok);
    LIBERAFX_CHECK(reset.view.nodeCount == 0 && reset.tailCount == 0 && reset.lastParticle == 0);
    auto resetStorage = Buffer{};
    auto fresh = SequentialState{};
    LIBERAFX_CHECK(updateSequential(reset, &tieEvent, 1, &tie, 1, resetStorage.storage(), fresh)
        == Result::InvalidHandle);
    assertEmpty(fresh);
    auto freshOne = one;
    freshOne.ref.generation = newDomain.generation;
    auto freshBirth = spawn(freshOne);
    LIBERAFX_CHECK(updateSequential(reset, &freshBirth, 1, &freshOne, 1, resetStorage.storage(), fresh)
        == Result::Ok);
    LIBERAFX_CHECK(fresh.view.nodeCount == 1 && fresh.view.edgeCount == 0 && fresh.lastParticle == 1);
    LIBERAFX_CHECK(next.view.nodeCount == 2 && next.tailCount == 1 && next.tails[0].ref.particle == 3);
}

void transitionsAndFailures()
{
    auto one = makeNode(1, 2, 10);
    auto two = makeNode(2, 1, 20);
    auto three = makeNode(3, 2, 10);
    auto four = makeNode(4, 1, 21);
    auto five = makeNode(5, 2, 10);
    auto six = makeNode(6, 1, 22);
    auto seven = makeNode(7, 1, 23);
    auto eight = makeNode(8, 1, 24);
    auto domain = one.ref;
    domain.particle = 0;
    auto empty = SequentialState{};
    LIBERAFX_CHECK(resetSequential(domain, 19, empty) == Result::Ok);
    auto initialNodes = std::array<Node, 4>{one, two, three, four};
    auto births = std::array<SequentialEvent, 4>{spawn(one), spawn(two), spawn(three), spawn(four)};
    auto firstStorage = Buffer{};
    auto first = SequentialState{};
    LIBERAFX_CHECK(updateSequential(empty, births.data(), births.size(), initialNodes.data(), initialNodes.size(),
        firstStorage.storage(), first) == Result::Ok);
    LIBERAFX_CHECK(first.tailCount == 2 && first.tails[0].group == 1 && first.tails[1].group == 2);
    LIBERAFX_CHECK(first.view.edgeCount == 2 && hasEdge(first.view, 1, 3) && hasEdge(first.view, 2, 4));

    // Both old and newly spawned tails die in this batch. The transient
    // particle must still cause a break even though it is absent in finalNodes.
    auto events = std::array<SequentialEvent, 6>{
        death(one), spawn(five), death(four), spawn(six), spawn(seven), death(seven)};
    auto after = std::array<Node, 4>{two, three, five, six};
    auto secondStorage = Buffer{};
    auto second = SequentialState{};
    LIBERAFX_CHECK(updateSequential(first, events.data(), events.size(), after.data(), after.size(),
        secondStorage.storage(), second) == Result::Ok);
    LIBERAFX_CHECK(second.view.edgeCount == 1 && hasEdge(second.view, 3, 5));
    LIBERAFX_CHECK(first.view.edgeCount == 2 && hasEdge(first.view, 1, 3));
    auto later = std::array<Node, 5>{two, three, five, six, eight};
    auto lastBirth = spawn(eight);
    auto thirdStorage = Buffer{};
    auto third = SequentialState{};
    LIBERAFX_CHECK(updateSequential(second, &lastBirth, 1, later.data(), later.size(),
        thirdStorage.storage(), third) == Result::Ok);
    LIBERAFX_CHECK(third.view.edgeCount == 1 && !hasEdge(third.view, 6, 8));
    LIBERAFX_CHECK(third.lastParticle == 8);

    auto nextNode = makeNode(9, 1, 25);
    auto nextEvent = spawn(nextNode);
    auto nextNodes = std::array<Node, 6>{two, three, five, six, eight, nextNode};
    auto output = firstStorage.storage();
    auto failed = SequentialState{};
    output.nodeCapacity = third.view.nodeCount;
    LIBERAFX_CHECK(updateSequential(third, &nextEvent, 1, nextNodes.data(), nextNodes.size(), output, failed)
        == Result::InsufficientWork);
    LIBERAFX_CHECK(failed.domain.scope == 0 && failed.view.nodeCount == 0 && failed.tailCount == 0);
    output = firstStorage.storage();
    output.edgeCapacity = third.view.edgeCount;
    LIBERAFX_CHECK(updateSequential(third, &nextEvent, 1, nextNodes.data(), nextNodes.size(), output, failed)
        == Result::InsufficientWork);
    LIBERAFX_CHECK(failed.domain.scope == 0 && third.view.edgeCount == 1 && hasEdge(third.view, 3, 5));
    auto otherGroup = makeNode(9, 3, 1);
    auto otherEvent = spawn(otherGroup);
    auto otherNodes = std::array<Node, 6>{two, three, five, six, eight, otherGroup};
    output = firstStorage.storage();
    output.tailCapacity = third.tailCount;
    LIBERAFX_CHECK(updateSequential(third, &otherEvent, 1, otherNodes.data(), otherNodes.size(), output, failed)
        == Result::InsufficientWork);
    LIBERAFX_CHECK(failed.domain.scope == 0 && third.tailCount == 2);

    auto invalidOrder = makeNode(9, 1, 23);
    auto invalidEvent = spawn(invalidOrder);
    auto invalidNodes = std::array<Node, 6>{two, three, five, six, eight, invalidOrder};
    LIBERAFX_CHECK(updateSequential(third, &invalidEvent, 1, invalidNodes.data(), invalidNodes.size(),
        firstStorage.storage(), failed) == Result::InvalidArgument);
    auto reused = makeNode(7, 1, 26);
    auto reusedEvent = spawn(reused);
    LIBERAFX_CHECK(updateSequential(third, &reusedEvent, 1, later.data(), later.size(),
        firstStorage.storage(), failed) == Result::InvalidHandle);
    auto stale = nextNode;
    ++stale.ref.generation;
    auto staleEvent = spawn(stale);
    LIBERAFX_CHECK(updateSequential(third, &staleEvent, 1, nextNodes.data(), nextNodes.size(),
        firstStorage.storage(), failed) == Result::InvalidHandle);
    LIBERAFX_CHECK(updateSequential(third, nullptr, 0, nextNodes.data(), nextNodes.size(),
        firstStorage.storage(), failed) == Result::InvalidHandle);
    auto changed = later;
    changed[0].group = 9;
    LIBERAFX_CHECK(updateSequential(third, nullptr, 0, changed.data(), changed.size(),
        firstStorage.storage(), failed) == Result::InvalidHandle);
    LIBERAFX_CHECK(updateSequential(third, nullptr, 0, later.data(), later.size(),
        firstStorage.storage(), third) == Result::InvalidArgument);
    LIBERAFX_CHECK(third.view.nodeCount == 5 && third.lastParticle == 8);

    // Two consumers may read the same old snapshot while a distinct output
    // is produced, as long as neither reader's storage is reused.
    auto moved = later;
    moved[0].position[1] = 42;
    auto fourth = SequentialState{};
    LIBERAFX_CHECK(updateSequential(third, nullptr, 0, moved.data(), moved.size(),
        firstStorage.storage(), fourth) == Result::Ok);
    auto readerA = third.view;
    auto readerB = third.view;
    LIBERAFX_CHECK(readerA.nodes[0].position[1] == 0 && readerB.nodes[0].position[1] == 0);
    LIBERAFX_CHECK(fourth.view.nodes[0].position[1] == 42 &&
        readerA.edgeCount == 1 && readerB.edgeCount == 1);

    auto freshDomain = domain;
    ++freshDomain.generation;
    auto fresh = SequentialState{};
    LIBERAFX_CHECK(resetSequential(freshDomain, 19, fresh) == Result::Ok);
    LIBERAFX_CHECK(fresh.view.nodeCount == 0 && fresh.tailCount == 0 && fresh.lastParticle == 0);
    LIBERAFX_CHECK(updateSequential(fresh, &lastBirth, 1, &eight, 1, firstStorage.storage(), failed)
        == Result::InvalidHandle);
    auto freshNode = makeNode(1, 2, 10);
    freshNode.ref.generation = freshDomain.generation;
    auto freshBirth = spawn(freshNode);
    LIBERAFX_CHECK(updateSequential(fresh, &freshBirth, 1, &freshNode, 1, firstStorage.storage(), failed)
        == Result::Ok);
    LIBERAFX_CHECK(failed.view.nodeCount == 1 && failed.view.edgeCount == 0);

    auto maximum = makeNode((std::numeric_limits<std::uint64_t>::max)(), 1, 0);
    auto maxEvent = spawn(maximum);
    auto maxState = SequentialState{};
    auto maxStorage = Buffer{};
    LIBERAFX_CHECK(updateSequential(empty, &maxEvent, 1, &maximum, 1, maxStorage.storage(), maxState)
        == Result::Ok);
    auto wrapped = spawn(one);
    auto maxAndOne = std::array<Node, 2>{one, maximum};
    LIBERAFX_CHECK(updateSequential(maxState, &wrapped, 1, maxAndOne.data(), maxAndOne.size(),
        firstStorage.storage(), failed) == Result::InvalidHandle);
    LIBERAFX_CHECK(failed.domain.scope == 0 && maxState.lastParticle == maximum.ref.particle);
}

void orderedDeathRunsMatchReference()
{
    auto one = makeNode(1, 0, 1);
    auto two = makeNode(2, 0, 2);
    auto three = makeNode(3, 0, 3);
    auto four = makeNode(4, 1, 4);
    auto five = makeNode(5, 1, 5);
    auto six = makeNode(6, 1, 6);
    auto seven = makeNode(7, 0, 7);
    auto eight = makeNode(8, 0, 8);
    auto domain = one.ref;
    domain.particle = 0;
    auto empty = SequentialState{};
    LIBERAFX_CHECK(resetSequential(domain, 19, empty) == Result::Ok);
    const auto initial = std::array<Node, 5>{one, two, three, four, five};
    const auto births = std::array<SequentialEvent, 5>{
        spawn(one), spawn(two), spawn(three), spawn(four), spawn(five)};
    auto oldStorage = Buffer{};
    auto previous = SequentialState{};
    LIBERAFX_CHECK(updateSequential(empty, births.data(), births.size(), initial.data(), initial.size(),
        oldStorage.storage(), previous) == Result::Ok);
    const auto events = std::array<SequentialEvent, 9>{
        death(one), death(four), death(five), spawn(six), death(six),
        death(two), spawn(seven), death(three), spawn(eight)};
    const auto finalNodes = std::array<Node, 2>{seven, eight};
    const auto compareRun = [&](const SequentialEvent* journal, std::size_t count,
        const Node* final, std::size_t finalCount, std::size_t nodeCapacity,
        std::size_t edgeCapacity, std::size_t tailCapacity) {
        auto referenceBuffer = Buffer{};
        auto optimizedBuffer = Buffer{};
        auto referenceStorage = referenceBuffer.storage();
        auto optimizedStorage = optimizedBuffer.storage();
        referenceStorage.nodeCapacity = optimizedStorage.nodeCapacity = nodeCapacity;
        referenceStorage.edgeCapacity = optimizedStorage.edgeCapacity = edgeCapacity;
        referenceStorage.tailCapacity = optimizedStorage.tailCapacity = tailCapacity;
        auto reference = SequentialState{};
        auto optimized = SequentialState{};
        auto scratch = std::array<std::size_t, 16>{};
        const auto expected = updateSequential(previous, journal, count, final, finalCount,
            referenceStorage, reference);
        const auto actual = internal::updateSequentialWithScratch(previous, journal, count,
            final, finalCount, optimizedStorage, scratch.data(), scratch.size(), optimized);
        LIBERAFX_CHECK(actual == expected);
        if (actual != Result::Ok)
        {
            assertEmpty(reference);
            assertEmpty(optimized);
            return actual;
        }
        LIBERAFX_CHECK(reference.lastParticle == optimized.lastParticle &&
            reference.tailCount == optimized.tailCount &&
            reference.view.nodeCount == optimized.view.nodeCount &&
            reference.view.edgeCount == optimized.view.edgeCount);
        for (auto index = std::size_t{}; index < reference.view.nodeCount; ++index)
        {
            LIBERAFX_CHECK(sameNode(reference.view.nodes[index], optimized.view.nodes[index]));
        }
        for (auto index = std::size_t{}; index < reference.view.edgeCount; ++index)
        {
            LIBERAFX_CHECK(sameEdge(reference.view.edges[index], optimized.view.edges[index]));
        }
        for (auto index = std::size_t{}; index < reference.tailCount; ++index)
        {
            LIBERAFX_CHECK(sameTail(reference.tails[index], optimized.tails[index]));
        }
        return actual;
    };
    LIBERAFX_CHECK(compareRun(events.data(), events.size(), finalNodes.data(), finalNodes.size(),
        16, 16, 16) == Result::Ok);
    // Birth before two deaths still has its original transient capacity peak.
    const auto peak = std::array<SequentialEvent, 3>{spawn(six), death(six), death(one)};
    const auto peakFinal = std::array<Node, 4>{two, three, four, five};
    LIBERAFX_CHECK(compareRun(peak.data(), peak.size(), peakFinal.data(), peakFinal.size(),
        16, 16, 16) == Result::Ok);
    LIBERAFX_CHECK(compareRun(peak.data(), peak.size(), peakFinal.data(), peakFinal.size(),
        5, 16, 16) == Result::InsufficientWork);
    LIBERAFX_CHECK(compareRun(peak.data(), peak.size(), peakFinal.data(), peakFinal.size(),
        16, 3, 16) == Result::InsufficientWork);
    auto otherGroup = makeNode(6, 2, 6);
    const auto groupPeak = std::array<SequentialEvent, 3>{
        spawn(otherGroup), death(otherGroup), death(one)};
    LIBERAFX_CHECK(compareRun(groupPeak.data(), groupPeak.size(), peakFinal.data(), peakFinal.size(),
        16, 16, 2) == Result::InsufficientWork);
    for (auto nodes = std::size_t{}; nodes <= 8; ++nodes)
    {
        for (auto edges = std::size_t{}; edges <= 8; ++edges)
        {
            for (auto tails = std::size_t{}; tails <= 3; ++tails)
            {
                compareRun(events.data(), events.size(), finalNodes.data(), finalNodes.size(),
                    nodes, edges, tails);
            }
        }
    }
    // Enumerate death order and surviving endpoints in both groups. The
    // journal has no timestamp field: this exercises all stored orders,
    // including the order emitted for events at the same simulation time.
    for (auto deaths = std::size_t{2}; deaths <= initial.size(); ++deaths)
    {
        auto permutation = std::array<std::size_t, 5>{0, 1, 2, 3, 4};
        do
        {
            auto removed = std::array<bool, 5>{};
            auto journal = std::array<SequentialEvent, 6>{};
            for (auto index = std::size_t{}; index < deaths; ++index)
            {
                removed[permutation[index]] = true;
                journal[index] = death(initial[permutation[index]]);
            }
            journal[deaths] = spawn(six);
            auto survivors = std::array<Node, 6>{};
            auto survivorCount = std::size_t{};
            for (auto index = std::size_t{}; index < initial.size(); ++index)
            {
                if (!removed[index])
                {
                    survivors[survivorCount++] = initial[index];
                }
            }
            survivors[survivorCount++] = six;
            LIBERAFX_CHECK(compareRun(journal.data(), deaths + 1, survivors.data(), survivorCount,
                16, 16, 16) == Result::Ok);
        }
        while (std::next_permutation(permutation.begin(), permutation.end()));
    }
    const auto duplicate = std::array<SequentialEvent, 3>{death(one), death(one), spawn(six)};
    LIBERAFX_CHECK(compareRun(duplicate.data(), duplicate.size(), finalNodes.data(), finalNodes.size(),
        16, 16, 16) == Result::InvalidHandle);
    auto stale = four;
    ++stale.ref.generation;
    const auto invalid = std::array<SequentialEvent, 2>{death(one), death(stale)};
    LIBERAFX_CHECK(compareRun(invalid.data(), invalid.size(), finalNodes.data(), finalNodes.size(),
        16, 16, 16) == Result::InvalidHandle);
    const auto reused = std::array<SequentialEvent, 3>{death(one), death(two), spawn(one)};
    LIBERAFX_CHECK(compareRun(reused.data(), reused.size(), finalNodes.data(), finalNodes.size(),
        16, 16, 16) == Result::InvalidHandle);
    const auto separatedDuplicate = std::array<SequentialEvent, 3>{
        death(one), spawn(six), death(one)};
    LIBERAFX_CHECK(compareRun(separatedDuplicate.data(), separatedDuplicate.size(),
        finalNodes.data(), finalNodes.size(), 16, 16, 16) == Result::InvalidHandle);
    auto successfulStorage = Buffer{};
    auto successfulScratch = std::array<std::size_t, 16>{};
    auto successful = SequentialState{};
    LIBERAFX_CHECK(internal::updateSequentialWithScratch(previous, events.data(), events.size(),
        finalNodes.data(), finalNodes.size(), successfulStorage.storage(), successfulScratch.data(),
        successfulScratch.size(), successful) == Result::Ok);
    LIBERAFX_CHECK(successful.view.nodeCount == 2 && successful.view.edgeCount == 1 &&
        hasEdge(successful.view, 7, 8) && successful.lastParticle == 8);
    LIBERAFX_CHECK(successful.tailCount == 2 && successful.tails[0].ref.particle == 8 &&
        successful.tails[1].ref.particle == 6);
    LIBERAFX_CHECK(previous.view.nodeCount == 5 && previous.view.edgeCount == 3 &&
        previous.lastParticle == 5 && hasEdge(previous.view, 4, 5));
    auto storage = Buffer{};
    auto failed = SequentialState{};
    auto scratch = std::array<std::size_t, 15>{};
    LIBERAFX_CHECK(internal::updateSequentialWithScratch(previous, events.data(), events.size(),
        finalNodes.data(), finalNodes.size(), storage.storage(), scratch.data(), scratch.size(), failed) ==
        Result::InsufficientWork);
    assertEmpty(failed);
    auto alias = previous;
    LIBERAFX_CHECK(internal::updateSequentialWithScratch(alias, events.data(), events.size(),
        finalNodes.data(), finalNodes.size(), storage.storage(), successfulScratch.data(),
        successfulScratch.size(), alias) == Result::InvalidArgument);
    LIBERAFX_CHECK(alias.view.nodes == previous.view.nodes && alias.lastParticle == previous.lastParticle);
    LIBERAFX_CHECK(internal::updateSequentialWithScratch(previous, events.data(), events.size(),
        finalNodes.data(), finalNodes.size(), storage.storage(), nullptr, 16, failed) ==
        Result::InvalidArgument);
    assertEmpty(failed);
}
}

int main()
{
    intermediateFailurePreservesPrevious();
    identityIsolation();
    transientPeakCapacity();
    deadTailWatermarkAndReset();
    transitionsAndFailures();
    orderedDeathRunsMatchReference();
}
