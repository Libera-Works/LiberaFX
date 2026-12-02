#pragma once

#include "liberafx/LbTopology.h"
#include "liberafx/LbTopologyPaths.h"

namespace liberafx::topology {

enum class TopologyGraphNodeMode : std::uint8_t {
    Sequential = 0,
    Spatial = 1,
    ShortestPath = 2,
    NeighborPropagation = 3,
    Merge = 4,
    Filter = 5
};

enum class TopologyGraphDiagnostic : std::uint8_t {
    None = 0,
    EmptyGraph = 1,
    DuplicateTopologyId = 2,
    InvalidParentIndex = 3,
    SelfDependency = 4,
    Cycle = 5,
    UnsupportedMode = 6,
    InvalidParameter = 7,
    InsufficientCapacity = 8,
    BudgetExceeded = 9
};

// Engine- and renderer-agnostic specification of one node in a per-system
// topology DAG. parentIndices reference earlier/other nodes in the same
// TopologyNodeSpec array; scheduleTopologyGraph resolves execution order.
struct TopologyGraphNodeSpec final {
    std::uint8_t topologyId[16]{};
    std::uint32_t relation = 1;
    TopologyGraphNodeMode mode = TopologyGraphNodeMode::Sequential;
    const std::uint32_t* parentIndices = nullptr;
    std::size_t parentCount = 0;
    bool directed = true;
    bool buildRibbonPaths = false;

    // Spatial
    double radius = 1.0;
    std::size_t maxNeighbors = 4;
    std::size_t spatialBudget = 4096;

    // ShortestPath
    Metric metric = Metric::Weighted;
    Direction pathDirection = Direction::Outgoing;
    double maxDistance = 100.0;
    std::size_t pathBudget = 4096;
    const std::size_t* sourceNodes = nullptr;
    std::size_t sourceCount = 0;

    // NeighborPropagation
    Direction propDirection = Direction::Either;
    Aggregate operation = Aggregate::Average;
    bool includeSelf = true;
    EmptyNeighbors emptyPolicy = EmptyNeighbors::KeepInput;
    std::size_t passes = 1;
    std::size_t propBudget = 4096;
    const double* initialValues = nullptr;
    std::size_t initialValueCount = 0;

    // Filter
    bool filterByRelation = false;
    std::uint32_t filterRelation = 0;
    double maxEdgeLength = 0.0;
};

// First-class topology evaluation output for one DAG node.
// Consumed by Renderers (Ribbon/Sprite/Mesh), Field Splat (TopologyToField),
// or child Topology nodes without coupling to any engine or GPU API.
struct TopologyGraphNodeOutput final {
    std::uint8_t topologyId[16]{};
    std::uint32_t relation = 0;
    View view{};
    const double* scalarAttributes = nullptr;
    std::size_t scalarCount = 0;
    const Path* paths = nullptr;
    std::size_t pathCount = 0;
    const std::size_t* pathIndices = nullptr;
    std::size_t pathIndexCount = 0;
};

struct TopologyGraphStorage final {
    std::size_t* executionOrder = nullptr;
    std::size_t executionOrderCapacity = 0;

    Edge* edges = nullptr;
    std::size_t edgeCapacity = 0;
    double* scalars = nullptr;
    std::size_t scalarCapacity = 0;
    Path* paths = nullptr;
    std::size_t pathCapacity = 0;
    std::size_t* pathIndices = nullptr;
    std::size_t pathIndexCapacity = 0;

    std::size_t* indexScratch = nullptr;
    std::size_t indexScratchCapacity = 0;
    Cell* cellScratch = nullptr;
    std::size_t cellScratchCapacity = 0;
    Candidate* candidateScratch = nullptr;
    std::size_t candidateScratchCapacity = 0;
    Distance* distanceScratch = nullptr;
    std::size_t distanceScratchCapacity = 0;
    std::uint8_t* visitedScratch = nullptr;
    std::size_t visitedScratchCapacity = 0;
    double* scalarScratchA = nullptr;
    double* scalarScratchB = nullptr;
    std::size_t scalarScratchCapacity = 0;
    PathNodeWork* pathNodeWork = nullptr;
    std::size_t pathNodeWorkCapacity = 0;
    std::size_t* pathEdgeWork = nullptr;
    std::size_t pathEdgeWorkCapacity = 0;
    std::size_t* pathQueue = nullptr;
    std::size_t pathQueueCapacity = 0;
};

LIBRA_RUNTIME_CORE_API Result validateTopologyGraph(
    const TopologyGraphNodeSpec* specs, std::size_t specCount,
    TopologyGraphDiagnostic& diagnostic) noexcept;

LIBRA_RUNTIME_CORE_API Result scheduleTopologyGraph(
    const TopologyGraphNodeSpec* specs, std::size_t specCount,
    std::size_t* executionOrder, std::size_t orderCapacity,
    TopologyGraphDiagnostic& diagnostic) noexcept;

LIBRA_RUNTIME_CORE_API Result evaluateTopologyGraph(
    const Node* particles, std::size_t particleCount,
    const TopologyGraphNodeSpec* specs, std::size_t specCount,
    TopologyGraphStorage storage,
    TopologyGraphNodeOutput* outputs, std::size_t outputCapacity,
    TopologyGraphDiagnostic& diagnostic) noexcept;

}
