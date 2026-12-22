#include "liberafx/engine/Topology/LbTopology.h"
#include "../../Source/Topology/LbTopologyComponents.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <utility>
#include "../TestCheck.h"

namespace liberafx::topology_tests {
using namespace topology;

Node makeNode(std::uint64_t id, double x, std::uint64_t group, std::int64_t order)
{
    auto node = Node{};
    node.ref.scope = 7;
    node.ref.generation = 1;
    node.ref.system[0] = 4;
    node.ref.particle = id;
    node.position[0] = x;
    node.group = group;
    node.order = order;
    return node;
}

void identityAndBuilders()
{
    auto nodes = std::array<Node, 4>{makeNode(1, 0, 3, 10), makeNode(2, 1, 3, 5),
        makeNode(3, 2, 3, 10), makeNode(4, 8, 4, 0)};
    auto scratch = std::array<std::size_t, 4>{};
    auto edges = std::array<Edge, 4>{};
    auto written = std::size_t{};
    LIBERAFX_CHECK(buildSequential(nodes.data(), nodes.size(), scratch.data(), scratch.size(),
        edges.data(), edges.size(), written, 12, true) == Result::Ok);
    LIBERAFX_CHECK(written == 2 && edges[0].source == 1 && edges[0].target == 0 &&
        edges[1].source == 0 && edges[1].target == 2);
    auto view = View{nodes.data(), nodes.size(), edges.data(), written};
    LIBERAFX_CHECK(validate(view) == Result::Ok);
    auto index = std::size_t{};
    LIBERAFX_CHECK(findNode(view, nodes[0].ref, index) == Result::Ok && index == 0);
    auto oldRef = nodes[0].ref;
    nodes[0].ref.generation = 2; // pool reuse, same system and particle number
    LIBERAFX_CHECK(findNode(view, oldRef, index) == Result::InvalidHandle);
    LIBERAFX_CHECK(validate(view) == Result::InvalidHandle);
    nodes[0].ref.generation = 1;
    nodes[0].ref.scope = 8; // another host scope cannot match either
    LIBERAFX_CHECK(validate(view) == Result::InvalidHandle);
    nodes[0].ref.scope = 7;
    auto next = std::array<Node, 3>{nodes[0], nodes[2], nodes[3]};
    auto survivors = std::array<Edge, 4>{};
    LIBERAFX_CHECK(rebindSurvivors(view, next.data(), next.size(), survivors.data(), survivors.size(),
        written) == Result::Ok && written == 1);
    LIBERAFX_CHECK(survivors[0].source == 0 && survivors[0].target == 1);
    auto recycled = std::array<Node, 1>{nodes[0]};
    recycled[0].ref.generation = 2;
    LIBERAFX_CHECK(findNode(View{recycled.data(), 1, nullptr, 0}, oldRef, index) == Result::InvalidHandle);
    recycled[0] = nodes[0];
    recycled[0].ref.owner[0] = 9;
    recycled[0].ref.instance = 2;
    LIBERAFX_CHECK(findNode(View{recycled.data(), 1, nullptr, 0}, oldRef, index) == Result::InvalidHandle);
    LIBERAFX_CHECK(buildSequential(nodes.data(), nodes.size(), scratch.data(), scratch.size(),
        edges.data(), 1, written, 12, true) == Result::InsufficientWork && written == 0);
    LIBERAFX_CHECK(buildSequential(nodes.data(), nodes.size(), scratch.data(), scratch.size(),
        edges.data(), edges.size(), written, 12, true) == Result::Ok);
    auto input = std::array<Edge, 2>{edges[0], edges[0]};
    LIBERAFX_CHECK(buildExplicit(nodes.data(), nodes.size(), input.data(), input.size(),
        scratch.data(), scratch.size(), edges.data(), edges.size(), written) == Result::InvalidArgument && written == 0);
    input[0].directed = false;
    input[1] = input[0];
    std::swap(input[1].source, input[1].target);
    std::swap(input[1].sourceRef, input[1].targetRef);
    LIBERAFX_CHECK(buildExplicit(nodes.data(), nodes.size(), input.data(), input.size(),
        scratch.data(), scratch.size(), edges.data(), edges.size(), written) == Result::InvalidArgument);
    input[0].weight = -1;
    LIBERAFX_CHECK(buildExplicit(nodes.data(), nodes.size(), input.data(), 1,
        scratch.data(), scratch.size(), edges.data(), edges.size(), written) == Result::InvalidArgument);
    input[0].weight = 1;
    LIBERAFX_CHECK(buildExplicit(nodes.data(), nodes.size(), input.data(), 1,
        scratch.data(), 0, edges.data(), edges.size(), written) == Result::InsufficientWork && written == 0);
    LIBERAFX_CHECK(buildExplicit(nodes.data(), nodes.size(), input.data(), 1,
        scratch.data(), scratch.size(), edges.data(), 0, written) == Result::InsufficientWork && written == 0);
    input[1] = edges[1];
    LIBERAFX_CHECK(buildExplicit(nodes.data(), nodes.size(), input.data(), input.size(),
        scratch.data(), scratch.size(), edges.data(), edges.size(), written) == Result::Ok &&
        written == 2 && edges[0].source == input[0].source && edges[1].source == input[1].source);
}

void spatialAndQueries()
{
    auto nodes = std::array<Node, 4>{makeNode(1, 0, 1, 0), makeNode(2, -1, 1, 1),
        makeNode(3, 1, 2, 2), makeNode(4, 9, 2, 3)};
    auto cells = std::array<Cell, 4>{};
    auto candidates = std::array<Candidate, 4>{};
    auto edges = std::array<Edge, 8>{};
    auto written = std::size_t{};
    LIBERAFX_CHECK(buildSpatial(nodes.data(), nodes.size(), 1, 1, 100,
        cells.data(), cells.size(), candidates.data(), candidates.size(),
        edges.data(), edges.size(), written, 42) == Result::Ok);
    LIBERAFX_CHECK(written == 3 && edges[0].source == 0 && edges[0].target == 1);
    auto view = View{nodes.data(), nodes.size(), edges.data(), written};
    auto found = std::array<std::size_t, 4>{};
    auto scratch = std::array<std::size_t, 8>{};
    auto count = std::size_t{};
    LIBERAFX_CHECK(neighbors(view, 0, Direction::Outgoing, true, 42,
        scratch.data(), scratch.size(), found.data(), found.size(), count) == Result::Ok && count == 1 && found[0] == 1);
    LIBERAFX_CHECK(neighbors(view, 0, Direction::Incoming, false, 0,
        scratch.data(), scratch.size(), found.data(), found.size(), count) == Result::Ok && count == 2 && found[0] == 1 && found[1] == 2);
    LIBERAFX_CHECK(neighbors(view, 0, Direction::Incoming, false, 0,
        scratch.data(), scratch.size(), found.data(), 1, count) == Result::InsufficientWork && count == 0);
    LIBERAFX_CHECK(neighbors(view, 0, Direction::Incoming, false, 0,
        scratch.data(), 1, found.data(), found.size(), count) == Result::InsufficientWork && count == 0);
    LIBERAFX_CHECK(groupMembers(view, 2, found.data(), found.size(), count) == Result::Ok &&
        count == 2 && found[0] == 2 && found[1] == 3);
    auto distance = double{};
    LIBERAFX_CHECK(euclidean(view, 1, 2, distance) == Result::Ok && distance == 2);
    LIBERAFX_CHECK(buildSpatial(nodes.data(), nodes.size(), 1, 2, 1,
        cells.data(), cells.size(), candidates.data(), candidates.size(),
        edges.data(), edges.size(), written, 42) == Result::InstructionBudgetExceeded && written == 0);
    LIBERAFX_CHECK(buildSpatial(nodes.data(), nodes.size(), 1, 2, 100,
        cells.data(), cells.size(), candidates.data(), candidates.size(),
        edges.data(), 1, written, 42) == Result::InsufficientWork && written == 0);
    nodes[0].position[0] = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(validateNodes(nodes.data(), nodes.size()) == Result::NonFinite);
    nodes[0].position[0] = 1e100;
    LIBERAFX_CHECK(buildSpatial(nodes.data(), nodes.size(), 1, 2, 100,
        cells.data(), cells.size(), candidates.data(), candidates.size(),
        edges.data(), edges.size(), written, 42) == Result::ArithmeticOverflow);
}

void distanceAndOperations()
{
    auto nodes = std::array<Node, 5>{makeNode(1, 0, 1, 0), makeNode(2, 1, 1, 1),
        makeNode(3, 2, 1, 2), makeNode(4, 3, 1, 3), makeNode(5, 4, 2, 0)};
    auto edges = std::array<Edge, 4>{
        Edge{0, 1, 1, 2, true, nodes[0].ref, nodes[1].ref},
        Edge{1, 2, 1, 1, true, nodes[1].ref, nodes[2].ref},
        Edge{0, 2, 1, 5, true, nodes[0].ref, nodes[2].ref},
        Edge{3, 2, 1, 3, true, nodes[3].ref, nodes[2].ref}};
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto distancesOut = std::array<Distance, 5>{};
    auto visited = std::array<std::uint8_t, 5>{};
    auto sources = std::array<std::size_t, 2>{3, 0};
    LIBERAFX_CHECK(distances(view, sources.data(), sources.size(), Metric::Weighted, Direction::Outgoing,
        false, 0, 10, 100, distancesOut.data(), visited.data(), distancesOut.size()) == Result::Ok);
    LIBERAFX_CHECK(distancesOut[2].reachable && distancesOut[2].value == 3 && distancesOut[2].source == 0);
    LIBERAFX_CHECK(distancesOut[0].reachable && distancesOut[0].value == 0 && !distancesOut[4].reachable);
    LIBERAFX_CHECK(distances(view, sources.data(), 1, Metric::Hops, Direction::Incoming,
        false, 0, 10, 100, distancesOut.data(), visited.data(), distancesOut.size()) == Result::Ok);
    LIBERAFX_CHECK(!distancesOut[2].reachable);
    LIBERAFX_CHECK(distances(view, sources.data(), sources.size(), Metric::Hops, Direction::Outgoing,
        false, 0, 10, 1, distancesOut.data(), visited.data(), distancesOut.size()) ==
        Result::InstructionBudgetExceeded);
    auto influenceOut = double{};
    LIBERAFX_CHECK(influence(0.5, 1, Falloff::Smoothstep, influenceOut) == Result::Ok && influenceOut == 0.5);
    LIBERAFX_CHECK(influence(2, 1, Falloff::Constant, influenceOut) == Result::Ok && influenceOut == 0);
    LIBERAFX_CHECK(influence(0, 0, Falloff::Linear, influenceOut) == Result::InvalidArgument);
    auto values = std::array<double, 5>{1, 3, 5, 7, 9};
    auto weights = std::array<double, 2>{1, 3};
    auto blended = double{};
    LIBERAFX_CHECK(blend(values.data(), weights.data(), weights.size(), true, blended) == Result::Ok && blended == 2.5);
    weights = {};
    LIBERAFX_CHECK(blend(values.data(), weights.data(), weights.size(), true, blended) == Result::InvalidArgument);
    auto aggregate = double{};
    auto scratch = std::array<std::size_t, 8>{};
    LIBERAFX_CHECK(aggregateNeighbors(view, values.data(), values.size(), 0, Direction::Outgoing,
        Aggregate::Average, false, scratch.data(), scratch.size(), aggregate) == Result::Ok && aggregate == 4);
    LIBERAFX_CHECK(aggregateNeighbors(view, values.data(), values.size(), 4, Direction::Outgoing,
        Aggregate::Average, false, scratch.data(), scratch.size(), aggregate) == Result::InvalidArgument);
    LIBERAFX_CHECK(aggregateNeighbors(view, values.data(), values.size(), 0, Direction::Outgoing,
        Aggregate::Average, false, scratch.data(), 1, aggregate) == Result::InsufficientWork);
    values[1] = std::numeric_limits<double>::infinity();
    LIBERAFX_CHECK(aggregateNeighbors(view, values.data(), values.size(), 0, Direction::Outgoing,
        Aggregate::Sum, false, scratch.data(), scratch.size(), aggregate) == Result::NonFinite);
}

void boundaryAndTieCases()
{
    auto written = std::size_t{99};
    LIBERAFX_CHECK(buildSequential(nullptr, 0, nullptr, 0, nullptr, 0, written, 0, true) == Result::Ok && written == 0);
    LIBERAFX_CHECK(buildExplicit(nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0, written) == Result::Ok && written == 0);
    LIBERAFX_CHECK(buildSpatial(nullptr, 0, 1, 1, 0, nullptr, 0, nullptr, 0, nullptr, 0, written, 0) == Result::Ok && written == 0);
    LIBERAFX_CHECK(groupMembers({}, 0, nullptr, 0, written) == Result::Ok && written == 0);
    LIBERAFX_CHECK(neighbors({}, 0, Direction::Either, false, 0, nullptr, 0, nullptr, 0, written) == Result::InvalidHandle);
    auto nodes = std::array<Node, 4>{makeNode(1, 0, 0, 0), makeNode(2, 1, 0, 1),
        makeNode(3, 2, 0, 2), makeNode(4, 3, 0, 3)};
    auto edges = std::array<Edge, 4>{
        Edge{0, 1, 1, 0, true, nodes[0].ref, nodes[1].ref},
        Edge{1, 2, 1, 0, true, nodes[1].ref, nodes[2].ref},
        Edge{3, 2, 1, 0, true, nodes[3].ref, nodes[2].ref},
        Edge{0, 1, 2, 0, true, nodes[0].ref, nodes[1].ref}};
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto scratch = std::array<std::size_t, 5>{};
    auto found = std::array<std::size_t, 4>{};
    LIBERAFX_CHECK(neighbors(view, 0, Direction::Outgoing, false, 0, scratch.data(), scratch.size(),
        found.data(), found.size(), written) == Result::Ok && written == 1 && found[0] == 1);
    auto values = std::array<double, 4>{1, 3, 5, 7};
    auto aggregate = double{};
    LIBERAFX_CHECK(aggregateNeighbors(view, values.data(), values.size(), 0, Direction::Outgoing,
        Aggregate::Average, true, scratch.data(), scratch.size(), aggregate) == Result::Ok && aggregate == 2);
    LIBERAFX_CHECK(neighbors(view, 0, static_cast<Direction>(255), false, 0, scratch.data(), scratch.size(),
        found.data(), found.size(), written) == Result::InvalidArgument);
    LIBERAFX_CHECK(aggregateNeighbors(view, values.data(), values.size(), 0, Direction::Either,
        static_cast<Aggregate>(255), false, scratch.data(), scratch.size(), aggregate) == Result::InvalidArgument);
    auto output = std::array<Distance, 4>{};
    auto visited = std::array<std::uint8_t, 4>{};
    auto sources = std::array<std::size_t, 2>{3, 0};
    LIBERAFX_CHECK(distances(view, sources.data(), sources.size(), Metric::Weighted, Direction::Outgoing,
        false, 0, 1, 100, output.data(), visited.data(), output.size()) == Result::Ok);
    LIBERAFX_CHECK(output[2].reachable && output[2].value == 0 && output[2].source == 0);
    LIBERAFX_CHECK(distances(view, sources.data(), sources.size(), static_cast<Metric>(255), Direction::Outgoing,
        false, 0, 1, 100, output.data(), visited.data(), output.size()) == Result::InvalidArgument);
    LIBERAFX_CHECK(distances(view, sources.data(), sources.size(), Metric::Weighted, static_cast<Direction>(255),
        false, 0, 1, 100, output.data(), visited.data(), output.size()) == Result::InvalidArgument);
    LIBERAFX_CHECK(distances(view, sources.data(), sources.size(), Metric::Weighted, Direction::Outgoing,
        false, 0, 1, 100, output.data(), visited.data(), 1) == Result::InsufficientWork);
    LIBERAFX_CHECK(neighbors(view, 0, Direction::Incoming, false, 0, nullptr, 0, nullptr, 0,
        written) == Result::Ok && written == 0);
    LIBERAFX_CHECK(influence(0, 1, static_cast<Falloff>(255), aggregate) == Result::InvalidArgument);
    auto cells = std::array<Cell, 4>{};
    auto candidates = std::array<Candidate, 4>{};
    auto built = std::array<Edge, 4>{};
    LIBERAFX_CHECK(buildSequential(nodes.data(), nodes.size(), scratch.data(), 0, built.data(), built.size(),
        written, 0, true) == Result::InsufficientWork && written == 0);
    LIBERAFX_CHECK(buildSpatial(nodes.data(), nodes.size(), 1, 1, 100, cells.data(), 0, candidates.data(),
        candidates.size(), built.data(), built.size(), written, 0) == Result::InsufficientWork && written == 0);
    LIBERAFX_CHECK(buildSpatial(nodes.data(), nodes.size(), 1, 1, 100, cells.data(), cells.size(), candidates.data(),
        0, built.data(), built.size(), written, 0) == Result::InsufficientWork && written == 0);
    LIBERAFX_CHECK(buildSpatial(nodes.data(), nodes.size(), 1, 1, 100, cells.data(), cells.size(), candidates.data(),
        candidates.size(), nullptr, 0, written, 0) == Result::InsufficientWork && written == 0);
}

void scratchBoundaryCases()
{
    auto nodes = std::array<Node, 3>{makeNode(1, 0, 0, 0), makeNode(2, 1, 0, 1),
        makeNode(3, 2, 0, 2)};
    auto input = std::array<Edge, 3>{
        Edge{0, 2, 1, 1, true, nodes[0].ref, nodes[2].ref},
        Edge{0, 1, 2, 1, true, nodes[0].ref, nodes[1].ref},
        Edge{0, 1, 1, 1, true, nodes[0].ref, nodes[1].ref}};
    constexpr auto guard = (std::numeric_limits<std::size_t>::max)();
    auto scratch = std::array<std::size_t, 6>{};
    auto output = std::array<std::size_t, 4>{};
    auto edges = std::array<Edge, 5>{};
    auto reset = [&] {
        scratch.fill(guard);
        output.fill(guard);
        edges.fill(Edge{});
        edges.front().relation = edges.back().relation = 99;
    };
    auto written = std::size_t{99};
    reset();
    LIBERAFX_CHECK(buildExplicit(nodes.data(), nodes.size(), input.data(), input.size(),
        scratch.data() + 1, 3, edges.data() + 1, 3, written) == Result::Ok && written == 3);
    LIBERAFX_CHECK(scratch[0] == guard && scratch[4] == guard && scratch[5] == guard);
    LIBERAFX_CHECK(edges.front().relation == 99 && edges.back().relation == 99);
    for (auto i = std::size_t{}; i < input.size(); ++i)
    {
        LIBERAFX_CHECK(edges[i + 1].source == input[i].source &&
            edges[i + 1].target == input[i].target && edges[i + 1].relation == input[i].relation);
    }
    reset();
    written = 99;
    LIBERAFX_CHECK(buildExplicit(nodes.data(), nodes.size(), input.data(), input.size(),
        scratch.data() + 1, 2, edges.data() + 1, 3, written) == Result::InsufficientWork && written == 0);
    LIBERAFX_CHECK(scratch[0] == guard && scratch[3] == guard);
    LIBERAFX_CHECK(edges.front().relation == 99 && edges.back().relation == 99);
    reset();
    edges[3].relation = 99;
    written = 99;
    LIBERAFX_CHECK(buildExplicit(nodes.data(), nodes.size(), input.data(), input.size(),
        scratch.data() + 1, 3, edges.data() + 1, 2, written) == Result::InsufficientWork && written == 0);
    LIBERAFX_CHECK(scratch[0] == guard && scratch[4] == guard &&
        edges.front().relation == 99 && edges[3].relation == 99 && edges.back().relation == 99);
    reset();
    auto duplicate = input;
    duplicate[2] = duplicate[0];
    written = 99;
    LIBERAFX_CHECK(buildExplicit(nodes.data(), nodes.size(), duplicate.data(), duplicate.size(),
        scratch.data() + 1, 3, edges.data() + 1, 3, written) == Result::InvalidArgument && written == 0);
    LIBERAFX_CHECK(scratch[0] == guard && scratch[4] == guard &&
        edges.front().relation == 99 && edges.back().relation == 99);

    auto view = View{nodes.data(), nodes.size(), input.data(), input.size()};
    reset();
    LIBERAFX_CHECK(neighbors(view, 0, Direction::Outgoing, false, 0, scratch.data() + 1, 3,
        output.data() + 1, 2, written) == Result::Ok && written == 2);
    LIBERAFX_CHECK(output[1] == 1 && output[2] == 2 && output[0] == guard && output[3] == guard);
    LIBERAFX_CHECK(scratch[0] == guard && scratch[4] == guard);
    reset();
    written = 99;
    LIBERAFX_CHECK(neighbors(view, 0, Direction::Outgoing, false, 0, scratch.data() + 1, 2,
        output.data() + 1, 2, written) == Result::InsufficientWork && written == 0);
    LIBERAFX_CHECK(scratch[0] == guard && scratch[3] == guard &&
        output[0] == guard && output[3] == guard);
    reset();
    written = 99;
    LIBERAFX_CHECK(neighbors(view, 0, Direction::Outgoing, false, 0, scratch.data() + 1, 3,
        output.data() + 1, 1, written) == Result::InsufficientWork && written == 0);
    LIBERAFX_CHECK(scratch[0] == guard && scratch[4] == guard &&
        output[0] == guard && output[2] == guard && output[3] == guard);

    auto values = std::array<double, 3>{2, 4, 9};
    auto aggregate = std::array<double, 3>{-123, 99, -456};
    reset();
    LIBERAFX_CHECK(aggregateNeighbors(view, values.data(), values.size(), 0, Direction::Outgoing,
        Aggregate::Sum, true, scratch.data() + 1, 4, aggregate[1]) == Result::Ok &&
        aggregate[1] == 15);
    LIBERAFX_CHECK(scratch[0] == guard && scratch[5] == guard &&
        aggregate[0] == -123 && aggregate[2] == -456);
    reset();
    aggregate[1] = 99;
    LIBERAFX_CHECK(aggregateNeighbors(view, values.data(), values.size(), 0, Direction::Outgoing,
        Aggregate::Average, false, scratch.data() + 1, 3, aggregate[1]) == Result::Ok &&
        aggregate[1] == 6.5);
    LIBERAFX_CHECK(scratch[0] == guard && scratch[4] == guard);
    reset();
    aggregate[1] = 99;
    LIBERAFX_CHECK(aggregateNeighbors(view, values.data(), values.size(), 0, Direction::Outgoing,
        Aggregate::Sum, true, scratch.data() + 1, 3, aggregate[1]) == Result::InsufficientWork &&
        aggregate[1] == 0);
    LIBERAFX_CHECK(scratch[0] == guard && scratch[4] == guard &&
        aggregate[0] == -123 && aggregate[2] == -456);
    reset();
    aggregate[1] = 99;
    LIBERAFX_CHECK(aggregateNeighbors(view, values.data(), values.size(), 0, Direction::Outgoing,
        Aggregate::Sum, false, scratch.data() + 1, 2, aggregate[1]) == Result::InsufficientWork &&
        aggregate[1] == 0);
    LIBERAFX_CHECK(scratch[0] == guard && scratch[3] == guard &&
        aggregate[0] == -123 && aggregate[2] == -456);
}

void snapshotPropagationCases()
{
    // Incoming propagation along a chain must not cascade through new outputs.
    auto chain = std::array<Node, 3>{makeNode(1, 0, 0, 0), makeNode(2, 1, 0, 0),
        makeNode(3, 2, 0, 0)};
    auto chainEdges = std::array<Edge, 2>{
        Edge{0, 1, 7, 1, true, chain[0].ref, chain[1].ref},
        Edge{1, 2, 7, 1, true, chain[1].ref, chain[2].ref}};
    auto chainView = View{chain.data(), chain.size(), chainEdges.data(), chainEdges.size()};
    auto input = std::array<double, 3>{2, 5, 11};
    auto original = input;
    auto first = std::array<double, 3>{};
    auto second = std::array<double, 3>{};
    auto scratch = std::array<std::size_t, 8>{};
    auto written = std::size_t{99};
    LIBERAFX_CHECK(propagateNeighbors(chainView, input.data(), input.size(), Direction::Incoming, false, 0,
        Aggregate::Average, false, EmptyNeighbors::KeepInput, 9, scratch.data(), scratch.size(),
        first.data(), first.size(), written) == Result::Ok && written == 3);
    LIBERAFX_CHECK((first == std::array<double, 3>{2, 2, 5}) && input == original);
    LIBERAFX_CHECK(propagateNeighbors(chainView, first.data(), first.size(), Direction::Incoming, false, 0,
        Aggregate::Average, false, EmptyNeighbors::KeepInput, 9, scratch.data(), scratch.size(),
        second.data(), second.size(), written) == Result::Ok && written == 3);
    LIBERAFX_CHECK((second == std::array<double, 3>{2, 2, 2}));
    // Adjacent, nonoverlapping active slices of one allocation are allowed.
    auto storage = std::array<double, 6>{2, 5, 11, -1, -1, -1};
    LIBERAFX_CHECK(propagateNeighbors(chainView, storage.data(), storage.size(), Direction::Incoming, false, 0,
        Aggregate::Sum, false, EmptyNeighbors::KeepInput, 9, scratch.data(), scratch.size(),
        storage.data() + 3, 3, written) == Result::Ok && written == 3);
    LIBERAFX_CHECK((storage == std::array<double, 6>{2, 5, 11, 2, 2, 5}));

    auto nodes = std::array<Node, 5>{makeNode(1, 0, 0, 0), makeNode(2, 1, 0, 0),
        makeNode(3, 2, 0, 0), makeNode(4, 3, 0, 0), makeNode(5, 4, 0, 0)};
    auto edges = std::array<Edge, 5>{
        Edge{0, 1, 7, 99, true, nodes[0].ref, nodes[1].ref},
        Edge{0, 1, 8, 0, true, nodes[0].ref, nodes[1].ref},
        Edge{2, 0, 7, 3, true, nodes[2].ref, nodes[0].ref},
        Edge{0, 3, 7, 4, false, nodes[0].ref, nodes[3].ref},
        Edge{1, 0, 7, 5, true, nodes[1].ref, nodes[0].ref}};
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    // The unused suffix is deliberately invalid and must not be read.
    auto values = std::array<double, 6>{2, 4, 8, 16, 32, std::numeric_limits<double>::infinity()};
    auto output = std::array<double, 7>{};
    constexpr auto guard = (std::numeric_limits<std::size_t>::max)();
    scratch.fill(guard);
    auto run = [&](Direction direction, bool filter, Aggregate operation, bool self, EmptyNeighbors empty) {
        output.fill(-123);
        written = 99;
        auto result = propagateNeighbors(view, values.data(), values.size(), direction, filter, 7,
            operation, self, empty, 30, scratch.data() + 1, 6, output.data() + 1, 5, written);
        LIBERAFX_CHECK(result == Result::Ok && written == 5);
        LIBERAFX_CHECK(output.front() == -123 && output.back() == -123);
        LIBERAFX_CHECK(scratch.front() == guard && scratch.back() == guard);
    };
    auto operations = std::array<Aggregate, 4>{Aggregate::Sum, Aggregate::Average,
        Aggregate::Minimum, Aggregate::Maximum};
    auto expected = std::array<double, 4>{20, 10, 4, 16};
    for (auto i = std::size_t{}; i < operations.size(); ++i)
    {
        run(Direction::Outgoing, true, operations[i], false, EmptyNeighbors::KeepInput);
        LIBERAFX_CHECK(output[1] == expected[i] && output[2] == 2 && output[3] == 2 &&
            output[4] == 2 && output[5] == 32);
    }
    run(Direction::Outgoing, true, Aggregate::Average, true, EmptyNeighbors::Error);
    LIBERAFX_CHECK(output[1] == 22.0 / 3 && output[2] == 3 && output[3] == 5 &&
        output[4] == 9 && output[5] == 32);
    run(Direction::Incoming, true, Aggregate::Sum, false, EmptyNeighbors::KeepInput);
    LIBERAFX_CHECK(output[1] == 28 && output[2] == 2 && output[3] == 8 &&
        output[4] == 2 && output[5] == 32);
    run(Direction::Either, true, Aggregate::Sum, false, EmptyNeighbors::KeepInput);
    LIBERAFX_CHECK(output[1] == 28 && output[2] == 2 && output[3] == 2 &&
        output[4] == 2 && output[5] == 32);
    run(Direction::Outgoing, false, Aggregate::Sum, false, EmptyNeighbors::KeepInput);
    LIBERAFX_CHECK(output[1] == 20); // parallel relations and nonunit weights do not multiply values
    // Unique output degree is two, but three raw candidates need three entries.
    output.fill(-123);
    LIBERAFX_CHECK(propagateNeighbors(view, values.data(), values.size(), Direction::Outgoing, false, 0,
        Aggregate::Sum, false, EmptyNeighbors::KeepInput, 30, scratch.data() + 1, 2,
        output.data() + 1, 5, written) == Result::InsufficientWork && written == 0 &&
        output[1] == -123 && output.front() == -123 && output.back() == -123);
    // Same-relation parallel edges are valid in a View too (not buildExplicit).
    edges[1].relation = 7;
    run(Direction::Either, true, Aggregate::Sum, true, EmptyNeighbors::Error);
    LIBERAFX_CHECK(output[1] == 30 && output[2] == 6 && output[3] == 10 &&
        output[4] == 18 && output[5] == 32);
    // Cancellation-sensitive sum: input index order, not edge order.
    values[1] = 1e16;
    values[2] = -1e16;
    values[3] = 1;
    run(Direction::Either, false, Aggregate::Sum, false, EmptyNeighbors::Zero);
    LIBERAFX_CHECK(output[1] == 1);
    auto orderedOutput = output;
    std::swap(edges[0], edges[4]);
    std::swap(edges[1], edges[3]);
    run(Direction::Either, false, Aggregate::Sum, false, EmptyNeighbors::Zero);
    LIBERAFX_CHECK(output == orderedOutput);
    // A filter matching no edge uses the selected empty policy for ALL operations.
    for (auto operation : operations)
    {
        LIBERAFX_CHECK(propagateNeighbors(view, values.data(), values.size(), Direction::Either, true, 99,
            operation, false, EmptyNeighbors::Zero, 30, nullptr, 0,
            output.data() + 1, 5, written) == Result::Ok && written == 5);
        for (auto i = std::size_t{1}; i <= nodes.size(); ++i)
        {
            LIBERAFX_CHECK(output[i] == 0);
        }
        LIBERAFX_CHECK(propagateNeighbors(view, values.data(), values.size(), Direction::Either, true, 99,
            operation, false, EmptyNeighbors::KeepInput, 30, nullptr, 0,
            output.data() + 1, 5, written) == Result::Ok);
        for (auto i = std::size_t{}; i < nodes.size(); ++i)
        {
            LIBERAFX_CHECK(output[i + 1] == values[i]);
        }
        output.fill(-123);
        LIBERAFX_CHECK(propagateNeighbors(view, values.data(), values.size(), Direction::Either, true, 99,
            operation, false, EmptyNeighbors::Error, 30, nullptr, 0,
            output.data() + 1, 5, written) == Result::InvalidArgument && written == 0 &&
            output[1] == -123);
    }
    // Filtering all edges out does NOT remove their inspection cost.
    LIBERAFX_CHECK(propagateNeighbors(view, values.data(), values.size(), Direction::Either, true, 99,
        Aggregate::Sum, false, EmptyNeighbors::Zero, 29, nullptr, 0,
        output.data() + 1, 5, written) == Result::InstructionBudgetExceeded && written == 0);
    edges[0].targetRef.generation++;
    LIBERAFX_CHECK(propagateNeighbors(view, values.data(), values.size(), Direction::Either, true, 99,
        Aggregate::Sum, false, EmptyNeighbors::Zero, 30, nullptr, 0,
        output.data() + 1, 5, written) == Result::InvalidHandle && written == 0);
}

// Independent edge-by-edge reference for valid, finite fixtures. Compare even
// the discarded output prefix: budget and scratch errors can compete mid-node.
Result referencePropagation(View view, const double* values, Direction direction, bool filter,
    std::uint32_t relation, Aggregate operation, bool self, EmptyNeighbors empty,
    std::size_t budget, std::size_t scratchCount, double* output, std::size_t& written)
{
    written = 0;
    auto scratch = std::array<std::size_t, 32>{};
    for (auto node = std::size_t{}; node < view.nodeCount; ++node)
    {
        if (budget == 0) return Result::InstructionBudgetExceeded;
        --budget;
        auto count = std::size_t{};
        if (self)
        {
            if (count == scratchCount) return Result::InsufficientWork;
            scratch[count++] = node;
        }
        for (auto e = std::size_t{}; e < view.edgeCount; ++e)
        {
            if (budget == 0) return Result::InstructionBudgetExceeded;
            --budget;
            const auto& edge = view.edges[e];
            if (filter && edge.relation != relation) continue;
            auto other = view.nodeCount;
            if (edge.source == node && (!edge.directed || direction != Direction::Incoming))
                other = edge.target;
            else if (edge.target == node && (!edge.directed || direction != Direction::Outgoing))
                other = edge.source;
            if (other == view.nodeCount) continue;
            if (count == scratchCount) return Result::InsufficientWork;
            scratch[count++] = other;
        }
        std::sort(scratch.begin(), scratch.begin() + count);
        auto uniqueCount = std::size_t{};
        auto value = double{};
        for (auto i = std::size_t{}; i < count; ++i)
        {
            if (i && scratch[i] == scratch[i - 1]) continue;
            auto input = values[scratch[i]];
            if (!uniqueCount) value = input;
            else if (operation == Aggregate::Minimum) value = std::min(value, input);
            else if (operation == Aggregate::Maximum) value = std::max(value, input);
            else value += input;
            if (!std::isfinite(value)) return Result::ArithmeticOverflow;
            ++uniqueCount;
        }
        if (!uniqueCount)
        {
            if (empty == EmptyNeighbors::Error) return Result::InvalidArgument;
            value = empty == EmptyNeighbors::KeepInput ? values[node] : 0;
        }
        else if (operation == Aggregate::Average)
            value /= static_cast<double>(uniqueCount);
        output[node] = value;
    }
    written = view.nodeCount;
    return Result::Ok;
}

void orderedPropagationCases()
{
    auto nodes = std::array<Node, 21>{};
    for (auto i = std::size_t{}; i < nodes.size(); ++i)
        nodes[i] = makeNode(i + 1, static_cast<double>(i), 0, 0);
    auto edges = std::array<Edge, 21>{};
    // Both endpoints are nondecreasing. Includes a parallel edge, mixed
    // direction, mixed relations, a high-degree node, and an isolated node.
    auto put = [&](std::size_t i, std::size_t source, std::size_t target) {
        edges[i] = Edge{source, target, i % 2 ? 7u : 8u, 1, i % 3 != 0,
            nodes[source].ref, nodes[target].ref};
    };
    put(0, 0, 1);
    put(1, 0, 1);
    put(2, 0, 2);
    for (auto i = std::size_t{3}; i < edges.size(); ++i)
        put(i, i - 2, i - 1);
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto values = std::array<double, 21>{};
    for (auto i = std::size_t{}; i < values.size(); ++i)
        values[i] = static_cast<double>(i + 1);
    values[0] = 1e16;
    values[1] = -1e16;
    values[2] = 1;
    values[20] = -0.0;
    auto scratch = std::array<std::size_t, 34>{};
    auto actual = std::array<double, 23>{};
    auto expected = std::array<double, 23>{};
    constexpr auto guard = (std::numeric_limits<std::size_t>::max)();
    auto check = [&](Direction direction, bool filter, Aggregate op, bool self,
        EmptyNeighbors empty, std::size_t budget, std::size_t scratchCount) {
        actual.fill(-123);
        expected.fill(-123);
        scratch.fill(guard);
        auto actualWritten = std::size_t{99};
        auto expectedWritten = std::size_t{99};
        auto reference = referencePropagation(view, values.data(), direction, filter, 7, op, self,
            empty, budget, scratchCount, expected.data() + 1, expectedWritten);
        auto result = propagateNeighbors(view, values.data(), values.size(), direction, filter, 7,
            op, self, empty, budget, scratch.data() + 1, scratchCount,
            actual.data() + 1, nodes.size(), actualWritten);
        LIBERAFX_CHECK(result == reference && actualWritten == expectedWritten);
        LIBERAFX_CHECK(std::memcmp(actual.data(), expected.data(), actual.size() * sizeof(double)) == 0);
        LIBERAFX_CHECK(scratch.front() == guard && scratch[scratchCount + 1] == guard);
    };
    auto fullBudget = nodes.size() * (edges.size() + 1);
    for (auto direction : {Direction::Outgoing, Direction::Incoming, Direction::Either})
        for (auto filter : {false, true})
            for (auto op : {Aggregate::Sum, Aggregate::Average, Aggregate::Minimum, Aggregate::Maximum})
                for (auto self : {false, true})
                    for (auto empty : {EmptyNeighbors::Error, EmptyNeighbors::KeepInput, EmptyNeighbors::Zero})
                        for (auto budget : {std::size_t{0}, std::size_t{21}, std::size_t{22},
                            std::size_t{23}, std::size_t{45}, fullBudget - 1, fullBudget})
                            for (auto capacity : {std::size_t{0}, std::size_t{1},
                                std::size_t{2}, std::size_t{3}, std::size_t{22}})
                                check(direction, filter, op, self, empty, budget, capacity);
    // Exercise every possible budget boundary with and without a short scratch.
    for (auto budget = std::size_t{}; budget <= fullBudget; ++budget)
        for (auto capacity : {std::size_t{1}, std::size_t{22}})
            check(Direction::Either, false, Aggregate::Sum, true,
                EmptyNeighbors::KeepInput, budget, capacity);
    values[0] = values[1] = (std::numeric_limits<double>::max)();
    check(Direction::Incoming, false, Aggregate::Sum, true,
        EmptyNeighbors::KeepInput, fullBudget, 22);
    // Break only one endpoint column at a time; each must fall back.
    std::swap(edges[1], edges[2]);
    check(Direction::Outgoing, false, Aggregate::Maximum, false,
        EmptyNeighbors::KeepInput, fullBudget, 22);
    std::swap(edges[1], edges[2]);
    std::swap(edges[2], edges[3]);
    check(Direction::Incoming, false, Aggregate::Minimum, false,
        EmptyNeighbors::KeepInput, fullBudget, 22);
    std::swap(edges[2], edges[3]);
    // A nonmonotone edge array takes the ordinary scan path.
    std::swap(edges[0], edges[edges.size() - 1]);
    for (auto budget : {std::size_t{22}, fullBudget - 1, fullBudget})
        check(Direction::Either, true, Aggregate::Average, false,
            EmptyNeighbors::Zero, budget, 22);
}

void propagationFailureCases()
{
    auto nodes = std::array<Node, 3>{makeNode(1, 0, 0, 0), makeNode(2, 1, 0, 0),
        makeNode(3, 2, 0, 0)};
    auto edges = std::array<Edge, 2>{
        Edge{0, 1, 7, 1, true, nodes[0].ref, nodes[1].ref},
        Edge{1, 2, 7, 1, true, nodes[1].ref, nodes[2].ref}};
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto values = std::array<double, 4>{2, 5, 11, 99};
    auto output = std::array<double, 5>{};
    auto scratch = std::array<std::size_t, 3>{};
    constexpr auto guard = (std::numeric_limits<std::size_t>::max)();
    auto written = std::size_t{99};
    auto direction = Direction::Incoming;
    auto operation = Aggregate::Sum;
    auto empty = EmptyNeighbors::KeepInput;
    auto self = false;
    auto budget = std::size_t{9};
    auto valueCount = nodes.size();
    auto capacity = nodes.size();
    auto scratchCount = std::size_t{1};
    auto inputPointer = values.data();
    auto outputPointer = output.data() + 1;
    auto scratchPointer = scratch.data() + 1;
    auto run = [&] {
        output.fill(-123);
        scratch.fill(guard);
        written = 99;
        auto result = propagateNeighbors(view, inputPointer, valueCount, direction, false, 0,
            operation, self, empty, budget, scratchPointer, scratchCount,
            outputPointer, capacity, written);
        LIBERAFX_CHECK(written == (result == Result::Ok ? nodes.size() : 0));
        LIBERAFX_CHECK(output.front() == -123 && output.back() == -123);
        LIBERAFX_CHECK(scratch.front() == guard && scratch.back() == guard);
        return result;
    };
    LIBERAFX_CHECK(run() == Result::Ok && output[1] == 2 && output[2] == 2 && output[3] == 5);
    budget = 8; // one less than V*(E+1), including nonincident edges
    LIBERAFX_CHECK(run() == Result::InstructionBudgetExceeded && output[1] == 2 && output[2] == 2 &&
        output[3] == -123); // partial output must be discarded despite written=0
    budget = 4;
    LIBERAFX_CHECK(run() == Result::InstructionBudgetExceeded && output[1] == 2 && output[2] == -123);
    budget = 0;
    LIBERAFX_CHECK(run() == Result::InstructionBudgetExceeded && output[1] == -123);
    budget = 9;
    scratchCount = 0;
    LIBERAFX_CHECK(run() == Result::InsufficientWork && output[1] == 2 && output[2] == -123);
    scratchCount = 1;
    self = true;
    LIBERAFX_CHECK(run() == Result::InsufficientWork && output[1] == 2 && output[2] == -123);
    self = false;
    empty = EmptyNeighbors::Error;
    LIBERAFX_CHECK(run() == Result::InvalidArgument && output[1] == -123);
    direction = Direction::Outgoing;
    LIBERAFX_CHECK(run() == Result::InvalidArgument && output[1] == 5 && output[2] == 11 &&
        output[3] == -123); // late empty-set error also leaves an unusable prefix
    direction = Direction::Incoming;
    empty = EmptyNeighbors::KeepInput;
    valueCount = 2;
    LIBERAFX_CHECK(run() == Result::InsufficientWork && output[1] == -123 && scratch[1] == guard);
    valueCount = 3;
    capacity = 2;
    LIBERAFX_CHECK(run() == Result::InsufficientWork && output[1] == -123 && scratch[1] == guard);
    capacity = 3;
    inputPointer = nullptr;
    LIBERAFX_CHECK(run() == Result::InvalidArgument && output[1] == -123);
    inputPointer = values.data();
    outputPointer = nullptr;
    LIBERAFX_CHECK(run() == Result::InvalidArgument && scratch[1] == guard);
    outputPointer = output.data() + 1;
    scratchPointer = nullptr;
    LIBERAFX_CHECK(run() == Result::InvalidArgument && output[1] == -123);
    scratchPointer = scratch.data() + 1;
    direction = static_cast<Direction>(255);
    LIBERAFX_CHECK(run() == Result::InvalidArgument && output[1] == -123);
    direction = Direction::Incoming;
    operation = static_cast<Aggregate>(255);
    LIBERAFX_CHECK(run() == Result::InvalidArgument && output[1] == -123);
    operation = Aggregate::Sum;
    empty = static_cast<EmptyNeighbors>(255);
    LIBERAFX_CHECK(run() == Result::InvalidArgument && output[1] == -123);
    empty = EmptyNeighbors::KeepInput;
    for (auto invalid : {std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
    {
        values[2] = invalid; // node 2 is never read as an Incoming neighbor
        LIBERAFX_CHECK(run() == Result::NonFinite && output[1] == -123 && scratch[1] == guard);
    }
    values[2] = 11;
    edges[1].targetRef.generation++;
    LIBERAFX_CHECK(run() == Result::InvalidHandle && output[1] == -123);
    edges[1].targetRef = nodes[2].ref;
    edges[1].target = 1; // self edge, even if includeSelf is true
    edges[1].targetRef = nodes[1].ref;
    self = true;
    LIBERAFX_CHECK(run() == Result::InvalidHandle && output[1] == -123);
    self = false;
    edges[1].target = 2;
    edges[1].targetRef = nodes[2].ref;
    edges[1].weight = -1;
    LIBERAFX_CHECK(run() == Result::InvalidArgument && output[1] == -123);
    edges[1].weight = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(run() == Result::NonFinite && output[1] == -123);
    edges[1].weight = 1;
    // All overlap cases fail before modifying the aliased storage.
    auto originalValues = values;
    outputPointer = values.data();
    LIBERAFX_CHECK(run() == Result::InvalidArgument && values == originalValues);
    outputPointer = values.data() + 1;
    LIBERAFX_CHECK(run() == Result::InvalidArgument && values == originalValues);
    inputPointer = values.data() + 1;
    outputPointer = values.data();
    LIBERAFX_CHECK(run() == Result::InvalidArgument && values == originalValues);
    inputPointer = values.data();
    outputPointer = nodes[0].position;
    LIBERAFX_CHECK(run() == Result::InvalidArgument && nodes[0].position[0] == 0);
    outputPointer = &edges[0].weight;
    LIBERAFX_CHECK(run() == Result::InvalidArgument && edges[0].weight == 1);
    outputPointer = output.data() + 1;
    scratchPointer = reinterpret_cast<std::size_t*>(values.data());
    LIBERAFX_CHECK(run() == Result::InvalidArgument && values == originalValues);
    scratchPointer = reinterpret_cast<std::size_t*>(outputPointer);
    LIBERAFX_CHECK(run() == Result::InvalidArgument && output[1] == -123);
    scratchPointer = scratch.data() + 1;
    scratchCount = (std::numeric_limits<std::size_t>::max)();
    LIBERAFX_CHECK(run() == Result::InvalidArgument && output[1] == -123 && scratch[1] == guard);
    // Impossible View ranges must be rejected before attempting to validate
    // their nonexistent elements (no pointer arithmetic/dereference at SIZE_MAX).
    auto oversized = view;
    oversized.nodeCount = (std::numeric_limits<std::size_t>::max)();
    LIBERAFX_CHECK(propagateNeighbors(oversized, values.data(), oversized.nodeCount, direction, false, 0,
        operation, false, empty, budget, nullptr, 0, output.data() + 1, oversized.nodeCount,
        written) == Result::InvalidArgument && written == 0 && output[1] == -123);
    oversized = view;
    oversized.edgeCount = (std::numeric_limits<std::size_t>::max)();
    LIBERAFX_CHECK(propagateNeighbors(oversized, values.data(), 3, direction, false, 0, operation,
        false, empty, budget, nullptr, 0, output.data() + 1, 3, written) ==
        Result::InvalidArgument && written == 0 && output[1] == -123);
    // Finite inputs can still overflow in Sum AND Average; no stable-sum promise.
    values[0] = values[1] = (std::numeric_limits<double>::max)();
    edges[1] = Edge{0, 2, 7, 1, true, nodes[0].ref, nodes[2].ref};
    direction = Direction::Outgoing;
    values[2] = (std::numeric_limits<double>::max)();
    scratchCount = 2;
    // Use two scratch entries here, retaining the third as a suffix guard.
    scratchPointer = scratch.data();
    for (auto op : {Aggregate::Sum, Aggregate::Average})
    {
        output.fill(-123);
        LIBERAFX_CHECK(propagateNeighbors(view, values.data(), 3, direction, false, 0, op, false,
            empty, 9, scratchPointer, scratchCount, output.data() + 1, 3, written) ==
            Result::ArithmeticOverflow && written == 0 && output[1] == -123);
        LIBERAFX_CHECK(output.front() == -123 && output.back() == -123);
        LIBERAFX_CHECK(scratch.back() == guard);
    }
    // Late arithmetic failure must also report written=0, not a valid prefix.
    edges[0] = Edge{0, 2, 7, 1, true, nodes[0].ref, nodes[2].ref};
    edges[1] = Edge{1, 2, 7, 1, true, nodes[1].ref, nodes[2].ref};
    output.fill(-123);
    LIBERAFX_CHECK(propagateNeighbors(view, values.data(), 3, Direction::Incoming, false, 0,
        Aggregate::Sum, false, empty, 9, scratch.data(), 2, output.data() + 1, 3, written) ==
        Result::ArithmeticOverflow && written == 0 && output[1] == values[0] &&
        output[2] == values[1] && output[3] == -123);
    // Null pointers, no edges, no nodes, no work required.
    LIBERAFX_CHECK(propagateNeighbors({}, nullptr, 0, Direction::Either, true, 7, Aggregate::Average,
        true, EmptyNeighbors::Error, 0, nullptr, 0, nullptr, 0, written) == Result::Ok && written == 0);
    // Isolated singleton still consumes one node unit; includeSelf needs one scratch entry.
    auto singleton = View{nodes.data(), 1, nullptr, 0};
    values[0] = -3;
    LIBERAFX_CHECK(propagateNeighbors(singleton, values.data(), 1, Direction::Outgoing, false, 0,
        Aggregate::Minimum, false, EmptyNeighbors::KeepInput, 1, nullptr, 0,
        output.data() + 1, 1, written) == Result::Ok && written == 1 && output[1] == -3);
    LIBERAFX_CHECK(propagateNeighbors(singleton, values.data(), 1, Direction::Outgoing, false, 0,
        Aggregate::Maximum, true, EmptyNeighbors::Error, 1, scratch.data(), 1,
        output.data() + 1, 1, written) == Result::Ok && written == 1 && output[1] == -3);
}

void connectedComponentCases()
{
    auto nodes = std::array<Node, 6>{makeNode(1, 0, 0, 0), makeNode(2, 1, 0, 0),
        makeNode(3, 2, 0, 0), makeNode(4, 3, 0, 0), makeNode(5, 4, 0, 0),
        makeNode(6, 5, 0, 0)};
    auto edges = std::array<Edge, 4>{};
    auto link = [&](std::size_t i, std::size_t source, std::size_t target,
        std::uint32_t relation, bool directed) {
        edges[i] = {source, target, relation, 1, directed, nodes[source].ref, nodes[target].ref};
    };
    link(0, 2, 1, 7, true);
    link(1, 1, 0, 7, true);
    link(2, 4, 3, 8, false);
    link(3, 2, 3, 8, true);
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto work = std::array<ComponentWork, 8>{};
    auto labels = std::array<std::size_t, 8>{};
    auto guard = (std::numeric_limits<std::size_t>::max)();
    work.front().parent = guard;
    work.back().parent = guard;
    labels.front() = labels.back() = guard;
    auto count = std::size_t{99};
    LIBERAFX_CHECK(weakComponents(view, false, 0, 4, work.data() + 1, 6,
        labels.data() + 1, 6, count) == Result::Ok && count == 2);
    LIBERAFX_CHECK(labels[1] == 0 && labels[2] == 0 && labels[3] == 0 &&
        labels[4] == 0 && labels[5] == 0 && labels[6] == 5);
    LIBERAFX_CHECK(work.front().parent == guard && work.back().parent == guard &&
        labels.front() == guard && labels.back() == guard);
    LIBERAFX_CHECK(weakComponents(view, true, 7, 4, work.data() + 1, 6,
        labels.data() + 1, 6, count) == Result::Ok && count == 4);
    LIBERAFX_CHECK(labels[1] == 0 && labels[2] == 0 && labels[3] == 0 &&
        labels[4] == 3 && labels[5] == 4 && labels[6] == 5);
    auto reordered = std::array<Edge, 4>{edges[3], edges[2], edges[1], edges[0]};
    std::swap(reordered[0].source, reordered[0].target);
    std::swap(reordered[0].sourceRef, reordered[0].targetRef);
    auto reorderedView = View{nodes.data(), nodes.size(), reordered.data(), reordered.size()};
    LIBERAFX_CHECK(weakComponents(reorderedView, false, 0, 4, work.data() + 1, 6,
        labels.data() + 1, 6, count) == Result::Ok && count == 2);
    LIBERAFX_CHECK(labels[1] == 0 && labels[2] == 0 && labels[3] == 0 &&
        labels[4] == 0 && labels[5] == 0 && labels[6] == 5);
    reordered[3] = reordered[2];
    LIBERAFX_CHECK(weakComponents(reorderedView, false, 0, 4, work.data() + 1, 6,
        labels.data() + 1, 6, count) == Result::Ok && count == 3);
    LIBERAFX_CHECK(weakComponents(view, true, 99, 4, work.data() + 1, 6,
        labels.data() + 1, 6, count) == Result::Ok && count == 6);
    for (auto i = std::size_t{}; i < nodes.size(); ++i)
    {
        LIBERAFX_CHECK(labels[i + 1] == i);
    }
    count = 99;
    LIBERAFX_CHECK(weakComponents(view, false, 0, 3, work.data() + 1, 6,
        labels.data() + 1, 6, count) == Result::InstructionBudgetExceeded && count == 0);
    count = 99;
    LIBERAFX_CHECK(weakComponents(view, false, 0, 4, work.data() + 1, 5,
        labels.data() + 1, 6, count) == Result::InsufficientWork && count == 0);
    count = 99;
    LIBERAFX_CHECK(weakComponents(view, false, 0, 4, work.data() + 1, 6,
        labels.data() + 1, 5, count) == Result::InsufficientWork && count == 0);
    edges[0].targetRef.generation++;
    count = 99;
    LIBERAFX_CHECK(weakComponents(view, true, 99, 4, work.data() + 1, 6,
        labels.data() + 1, 6, count) == Result::InvalidHandle && count == 0);
    LIBERAFX_CHECK(work.front().parent == guard && work.back().parent == guard &&
        labels.front() == guard && labels.back() == guard);
    LIBERAFX_CHECK(weakComponents(View{}, false, 0, 0, nullptr, 0, nullptr, 0,
        count) == Result::Ok && count == 0);
}
}

int main()
{
    liberafx::topology_tests::identityAndBuilders();
    liberafx::topology_tests::spatialAndQueries();
    liberafx::topology_tests::distanceAndOperations();
    liberafx::topology_tests::boundaryAndTieCases();
    liberafx::topology_tests::scratchBoundaryCases();
    liberafx::topology_tests::snapshotPropagationCases();
    liberafx::topology_tests::orderedPropagationCases();
    liberafx::topology_tests::propagationFailureCases();
    liberafx::topology_tests::connectedComponentCases();
}
