#include "liberafx/engine/Topology/LbTopology.h"
#include <array>
#include <limits>
#include <utility>
#include "../TestCheck.h"

namespace liberafx::topology_tests {
using namespace topology;

Node makeNode(std::uint64_t id, double x)
{
    auto node = Node{};
    node.ref.scope = 7;
    node.ref.generation = 1;
    node.ref.system[0] = 4;
    node.ref.particle = id;
    node.position[0] = x;
    return node;
}

void nodesAndViews()
{
    LIBERAFX_CHECK(validate({}) == Result::Ok && validateNodes(nullptr, 1) == Result::InvalidArgument);
    auto nodes = std::array<Node, 3>{makeNode(1, 0), makeNode(2, 1), makeNode(3, 2)};
    auto edges = std::array<Edge, 2>{
        Edge{0, 1, 12, 1, true, nodes[0].ref, nodes[1].ref},
        Edge{1, 2, 12, 0, false, nodes[1].ref, nodes[2].ref}};
    const auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    LIBERAFX_CHECK(validate(view) == Result::Ok);
    LIBERAFX_CHECK(validate({nodes.data(), nodes.size(), nullptr, 1}) == Result::InvalidArgument);

    // Every part of the identity counts: an edge never matches a node that took its place.
    const auto original = nodes[0].ref;
    const auto changes = std::array<void (*)(NodeRef&), 6>{
        [](NodeRef& ref) { ref.scope = 6; }, [](NodeRef& ref) { ref.owner[15] = 1; },
        [](NodeRef& ref) { ref.instance = 2; }, [](NodeRef& ref) { ref.generation = 2; },
        [](NodeRef& ref) { ref.system[15] = 1; }, [](NodeRef& ref) { ref.particle = 9; }};
    for (const auto change : changes)
    {
        change(nodes[0].ref);
        LIBERAFX_CHECK(compare(nodes[0].ref, original) == -compare(original, nodes[0].ref) &&
            compare(nodes[0].ref, original) != 0 && validate(view) == Result::InvalidHandle);
        nodes[0].ref = original;
    }
    LIBERAFX_CHECK(compare(nodes[0].ref, original) == 0 && validate(view) == Result::Ok);

    // Nodes are sorted, without duplicates, with a scope, a generation and a particle.
    std::swap(nodes[0], nodes[1]);
    LIBERAFX_CHECK(validateNodes(nodes.data(), nodes.size()) == Result::InvalidHandle);
    std::swap(nodes[0], nodes[1]);
    nodes[1].ref = nodes[0].ref;
    LIBERAFX_CHECK(validateNodes(nodes.data(), nodes.size()) == Result::InvalidHandle);
    nodes[1] = makeNode(2, 1);
    nodes[0].ref.particle = 0;
    LIBERAFX_CHECK(validateNodes(nodes.data(), nodes.size()) == Result::InvalidHandle);
    nodes[0].ref = original;
    nodes[0].position[2] = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(validateNodes(nodes.data(), nodes.size()) == Result::NonFinite);
    nodes[0].position[2] = 0;

    // Edges: no self edge, no index past the end, a finite weight that is not negative.
    const auto good = edges[0];
    edges[0].target = 0;
    edges[0].targetRef = original;
    LIBERAFX_CHECK(validate(view) == Result::InvalidHandle);
    edges[0] = good;
    edges[0].target = 3;
    LIBERAFX_CHECK(validate(view) == Result::InvalidHandle);
    edges[0] = good;
    edges[0].weight = -1;
    LIBERAFX_CHECK(validate(view) == Result::InvalidArgument);
    edges[0].weight = std::numeric_limits<double>::infinity();
    LIBERAFX_CHECK(validate(view) == Result::NonFinite);
}
}

int main()
{
    liberafx::topology_tests::nodesAndViews();
}
