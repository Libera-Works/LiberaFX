#include "liberafx/LbTopologyGraph.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

using namespace liberafx;
using namespace liberafx::topology;

Node makeParticle(std::uint64_t id, std::uint64_t group, std::int64_t order, double x, double y, double z) {
    Node n{};
    n.ref.scope = 1;
    n.ref.instance = 1;
    n.ref.generation = 1;
    n.ref.particle = id;
    n.group = group;
    n.order = order;
    n.position[0] = x;
    n.position[1] = y;
    n.position[2] = z;
    return n;
}

void setId(std::uint8_t (&dst)[16], std::uint8_t tag) {
    for (int i = 0; i < 16; ++i) dst[i] = 0;
    dst[0] = tag;
    dst[15] = 1;
}

void testValidationAndScheduling() {
    TopologyGraphDiagnostic diag = TopologyGraphDiagnostic::None;
    assert(validateTopologyGraph(nullptr, 0, diag) == Result::InvalidArgument);
    assert(diag == TopologyGraphDiagnostic::EmptyGraph);

    // Self-dependency
    std::uint32_t selfParent = 0;
    TopologyGraphNodeSpec selfSpec{};
    setId(selfSpec.topologyId, 1);
    selfSpec.parentIndices = &selfParent;
    selfSpec.parentCount = 1;
    assert(validateTopologyGraph(&selfSpec, 1, diag) == Result::InvalidArgument);
    assert(diag == TopologyGraphDiagnostic::SelfDependency);

    // Duplicate ID
    TopologyGraphNodeSpec dup[2]{};
    setId(dup[0].topologyId, 7);
    setId(dup[1].topologyId, 7);
    assert(validateTopologyGraph(dup, 2, diag) == Result::InvalidArgument);
    assert(diag == TopologyGraphDiagnostic::DuplicateTopologyId);

    // Cycle: 0 -> 1 -> 0
    std::uint32_t p0 = 1, p1 = 0;
    TopologyGraphNodeSpec cyc[2]{};
    setId(cyc[0].topologyId, 1);
    setId(cyc[1].topologyId, 2);
    cyc[0].parentIndices = &p0;
    cyc[0].parentCount = 1;
    cyc[1].parentIndices = &p1;
    cyc[1].parentCount = 1;
    assert(validateTopologyGraph(cyc, 2, diag) == Result::InvalidArgument);
    assert(diag == TopologyGraphDiagnostic::Cycle);

    // Reverse declaration order: child at index 0 depends on parent at index 1
    std::uint32_t parentOfZero = 1;
    TopologyGraphNodeSpec ordered[2]{};
    setId(ordered[0].topologyId, 10);
    ordered[0].mode = TopologyGraphNodeMode::Filter;
    ordered[0].parentIndices = &parentOfZero;
    ordered[0].parentCount = 1;
    setId(ordered[1].topologyId, 11);
    ordered[1].mode = TopologyGraphNodeMode::Sequential;
    std::size_t execOrder[2]{};
    assert(scheduleTopologyGraph(ordered, 2, execOrder, 2, diag) == Result::Ok);
    assert(diag == TopologyGraphDiagnostic::None);
    assert(execOrder[0] == 1 && execOrder[1] == 0);
}

void testMultiTopologyDagEvaluation() {
    // 4 particles along X: 0, 1, 2, 5
    const std::vector<Node> particles = {
        makeParticle(1, 1, 0, 0.0, 0.0, 0.0),
        makeParticle(2, 1, 1, 1.0, 0.0, 0.0),
        makeParticle(3, 1, 2, 2.0, 0.0, 0.0),
        makeParticle(4, 2, 0, 5.0, 0.0, 0.0),
    };

    // Node 0: Sequential Chain (with Ribbon Paths) -> edges (0->1, 1->2)
    // Node 1: Spatial (radius=1.5, maxNeighbors=2) -> edges (0<->1, 1<->2)
    // Node 2: Merge(Node 0, Node 1) -> deduplicated union
    // Node 3: Filter(Node 1, maxEdgeLength=1.1) -> keeps length <= 1.1 edges
    // Node 4: ShortestPath(Node 3, source=0) -> distances [0, 1, 2, -1]
    // Node 5: NeighborPropagation(Node 4, passes=1, Average) -> propagates parent's scalarAttributes!
    std::uint32_t mergeParents[2] = {0, 1};
    std::uint32_t filterParent = 1;
    std::uint32_t spParent = 3;
    std::uint32_t propParent = 4;
    std::size_t sourceZero = 0;

    TopologyGraphNodeSpec specs[6]{};
    setId(specs[0].topologyId, 1);
    specs[0].mode = TopologyGraphNodeMode::Sequential;
    specs[0].relation = 1;
    specs[0].directed = true;
    specs[0].buildRibbonPaths = true;

    setId(specs[1].topologyId, 2);
    specs[1].mode = TopologyGraphNodeMode::Spatial;
    specs[1].relation = 2;
    specs[1].radius = 1.5;
    specs[1].maxNeighbors = 2;
    specs[1].spatialBudget = 1024;

    setId(specs[2].topologyId, 3);
    specs[2].mode = TopologyGraphNodeMode::Merge;
    specs[2].relation = 0; // preserve parent relations
    specs[2].parentIndices = mergeParents;
    specs[2].parentCount = 2;

    setId(specs[3].topologyId, 4);
    specs[3].mode = TopologyGraphNodeMode::Filter;
    specs[3].relation = 4;
    specs[3].parentIndices = &filterParent;
    specs[3].parentCount = 1;
    specs[3].maxEdgeLength = 1.1;

    setId(specs[4].topologyId, 5);
    specs[4].mode = TopologyGraphNodeMode::ShortestPath;
    specs[4].parentIndices = &spParent;
    specs[4].parentCount = 1;
    specs[4].sourceNodes = &sourceZero;
    specs[4].sourceCount = 1;
    specs[4].maxDistance = 10.0;
    specs[4].pathBudget = 1024;

    setId(specs[5].topologyId, 6);
    specs[5].mode = TopologyGraphNodeMode::NeighborPropagation;
    specs[5].parentIndices = &propParent;
    specs[5].parentCount = 1;
    specs[5].propDirection = Direction::Either;
    specs[5].operation = Aggregate::Average;
    specs[5].includeSelf = true;
    specs[5].emptyPolicy = EmptyNeighbors::KeepInput;
    specs[5].passes = 1;
    specs[5].propBudget = 1024;

    std::size_t execOrder[6]{};
    Edge edgeBuf[256]{};
    double scalarBuf[64]{};
    Path pathBuf[32]{};
    std::size_t pathIndexBuf[128]{};
    std::size_t indexScratch[256]{};
    Cell cellScratch[64]{};
    Candidate candScratch[64]{};
    Distance distScratch[16]{};
    std::uint8_t visitedScratch[16]{};
    double scalarScratchA[16]{};
    double scalarScratchB[16]{};
    PathNodeWork pathNodeWork[16]{};
    std::size_t pathEdgeWork[256]{};
    std::size_t pathQueue[16]{};

    TopologyGraphStorage storage{};
    storage.executionOrder = execOrder;
    storage.executionOrderCapacity = 6;
    storage.edges = edgeBuf;
    storage.edgeCapacity = 256;
    storage.scalars = scalarBuf;
    storage.scalarCapacity = 64;
    storage.paths = pathBuf;
    storage.pathCapacity = 32;
    storage.pathIndices = pathIndexBuf;
    storage.pathIndexCapacity = 128;
    storage.indexScratch = indexScratch;
    storage.indexScratchCapacity = 256;
    storage.cellScratch = cellScratch;
    storage.cellScratchCapacity = 64;
    storage.candidateScratch = candScratch;
    storage.candidateScratchCapacity = 64;
    storage.distanceScratch = distScratch;
    storage.distanceScratchCapacity = 16;
    storage.visitedScratch = visitedScratch;
    storage.visitedScratchCapacity = 16;
    storage.scalarScratchA = scalarScratchA;
    storage.scalarScratchB = scalarScratchB;
    storage.scalarScratchCapacity = 16;
    storage.pathNodeWork = pathNodeWork;
    storage.pathNodeWorkCapacity = 16;
    storage.pathEdgeWork = pathEdgeWork;
    storage.pathEdgeWorkCapacity = 256;
    storage.pathQueue = pathQueue;
    storage.pathQueueCapacity = 16;

    TopologyGraphNodeOutput outputs[6]{};
    TopologyGraphDiagnostic diag = TopologyGraphDiagnostic::None;
    const Result res = evaluateTopologyGraph(
        particles.data(), particles.size(),
        specs, 6, storage, outputs, 6, diag);
    assert(res == Result::Ok);
    assert(diag == TopologyGraphDiagnostic::None);

    // Node 0: Sequential -> 2 edges (0->1, 1->2), 1 open path of 3 vertices [0, 1, 2]
    assert(outputs[0].view.edgeCount == 2);
    assert(outputs[0].pathCount == 1);
    assert(outputs[0].paths[0].count == 3);
    assert(outputs[0].pathIndices[0] == 0 && outputs[0].pathIndices[1] == 1 && outputs[0].pathIndices[2] == 2);

    // Node 1: Spatial -> 0->1, 1->0, 1->2, 2->1 (4 directed edges)
    assert(outputs[1].view.edgeCount == 4);

    // Node 2: Merge(Node 0, Node 1) -> 2 + 4 = 6 edges (distinct relation tags)
    assert(outputs[2].view.edgeCount == 6);

    // Node 3: Filter -> 4 edges (all length 1.0 <= 1.1)
    assert(outputs[3].view.edgeCount == 4);

    // Node 4: ShortestPath from 0 -> [0.0, 1.0, 2.0, -1.0]
    assert(outputs[4].scalarCount == 4);
    assert(std::abs(outputs[4].scalarAttributes[0] - 0.0) < 1e-9);
    assert(std::abs(outputs[4].scalarAttributes[1] - 1.0) < 1e-9);
    assert(std::abs(outputs[4].scalarAttributes[2] - 2.0) < 1e-9);
    assert(std::abs(outputs[4].scalarAttributes[3] - (-1.0)) < 1e-9);

    // Node 5: NeighborPropagation(passes=1, Average, includeSelf=true) on Node 4's scalars:
    // node 0 neighbors {0,1} -> (0+1)/2 = 0.5
    // node 1 neighbors {0,1,2} -> (0+1+2)/3 = 1.0
    // node 2 neighbors {1,2} -> (1+2)/2 = 1.5
    // node 3 isolated -> KeepInput = -1.0
    assert(outputs[5].scalarCount == 4);
    assert(std::abs(outputs[5].scalarAttributes[0] - 0.5) < 1e-9);
    assert(std::abs(outputs[5].scalarAttributes[1] - 1.0) < 1e-9);
    assert(std::abs(outputs[5].scalarAttributes[2] - 1.5) < 1e-9);
    assert(std::abs(outputs[5].scalarAttributes[3] - (-1.0)) < 1e-9);
}

} // namespace

int main() {
    testValidationAndScheduling();
    testMultiTopologyDagEvaluation();
    std::printf("TopologyGraphTests passed.\n");
    return 0;
}
