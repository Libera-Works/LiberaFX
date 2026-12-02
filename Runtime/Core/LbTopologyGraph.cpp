#include "liberafx/LbTopologyGraph.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::topology {

namespace {

constexpr std::size_t kMaxGraphNodes = 64;

bool isZeroId(const std::uint8_t (&id)[16]) noexcept {
    for (std::uint8_t b : id) {
        if (b != 0) return false;
    }
    return true;
}

bool sameId(const std::uint8_t (&a)[16], const std::uint8_t (&b)[16]) noexcept {
    return std::memcmp(a, b, 16) == 0;
}

Result mapTopologyResult(Result result, TopologyGraphDiagnostic& diagnostic) noexcept {
    switch (result) {
    case Result::Ok:
        return Result::Ok;
    case Result::InsufficientWork:
        diagnostic = TopologyGraphDiagnostic::InsufficientCapacity;
        return Result::InsufficientWork;
    case Result::InstructionBudgetExceeded:
        diagnostic = TopologyGraphDiagnostic::BudgetExceeded;
        return Result::InstructionBudgetExceeded;
    default:
        diagnostic = TopologyGraphDiagnostic::InvalidParameter;
        return result;
    }
}

bool sameEdgeKey(const Edge& a, const Edge& b) noexcept {
    if (a.relation != b.relation || a.directed != b.directed) return false;
    if (a.directed) {
        return a.source == b.source && a.target == b.target;
    }
    return (a.source == b.source && a.target == b.target) ||
           (a.source == b.target && a.target == b.source);
}

Result buildBaseEdges(
    const Node* particles, std::size_t particleCount,
    const TopologyGraphNodeSpec& spec,
    TopologyGraphStorage& storage,
    std::size_t edgeOffset,
    std::size_t& written,
    TopologyGraphDiagnostic& diagnostic) noexcept {
    written = 0;
    if (particleCount == 0) return Result::Ok;
    if (!storage.edges || edgeOffset > storage.edgeCapacity) {
        diagnostic = TopologyGraphDiagnostic::InsufficientCapacity;
        return Result::InsufficientWork;
    }
    const std::size_t remainingEdges = storage.edgeCapacity - edgeOffset;
    if (spec.mode == TopologyGraphNodeMode::Sequential) {
        const Result r = buildSequential(
            particles, particleCount,
            storage.indexScratch, storage.indexScratchCapacity,
            storage.edges + edgeOffset, remainingEdges,
            written, spec.relation, spec.directed);
        return mapTopologyResult(r, diagnostic);
    }
    if (spec.mode == TopologyGraphNodeMode::Spatial ||
        spec.mode == TopologyGraphNodeMode::ShortestPath ||
        spec.mode == TopologyGraphNodeMode::NeighborPropagation) {
        const Result r = buildSpatial(
            particles, particleCount,
            spec.radius, spec.maxNeighbors, spec.spatialBudget,
            storage.cellScratch, storage.cellScratchCapacity,
            storage.candidateScratch, storage.candidateScratchCapacity,
            storage.edges + edgeOffset, remainingEdges,
            written, spec.relation);
        return mapTopologyResult(r, diagnostic);
    }
    diagnostic = TopologyGraphDiagnostic::UnsupportedMode;
    return Result::InvalidArgument;
}

} // namespace

Result validateTopologyGraph(
    const TopologyGraphNodeSpec* specs, std::size_t specCount,
    TopologyGraphDiagnostic& diagnostic) noexcept {
    diagnostic = TopologyGraphDiagnostic::None;
    if (specCount == 0) {
        diagnostic = TopologyGraphDiagnostic::EmptyGraph;
        return Result::InvalidArgument;
    }
    if (!specs || specCount > kMaxGraphNodes) {
        diagnostic = TopologyGraphDiagnostic::InvalidParameter;
        return Result::InvalidArgument;
    }

    std::uint32_t inDegree[kMaxGraphNodes]{};
    for (std::size_t i = 0; i < specCount; ++i) {
        if (isZeroId(specs[i].topologyId)) {
            diagnostic = TopologyGraphDiagnostic::InvalidParameter;
            return Result::InvalidArgument;
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (sameId(specs[i].topologyId, specs[j].topologyId)) {
                diagnostic = TopologyGraphDiagnostic::DuplicateTopologyId;
                return Result::InvalidArgument;
            }
        }
        if (specs[i].parentCount > 0 && !specs[i].parentIndices) {
            diagnostic = TopologyGraphDiagnostic::InvalidParameter;
            return Result::InvalidArgument;
        }
        for (std::size_t p = 0; p < specs[i].parentCount; ++p) {
            const std::uint32_t parentIdx = specs[i].parentIndices[p];
            if (parentIdx >= specCount) {
                diagnostic = TopologyGraphDiagnostic::InvalidParentIndex;
                return Result::InvalidArgument;
            }
            if (parentIdx == i) {
                diagnostic = TopologyGraphDiagnostic::SelfDependency;
                return Result::InvalidArgument;
            }
            for (std::size_t q = 0; q < p; ++q) {
                if (specs[i].parentIndices[q] == parentIdx) {
                    diagnostic = TopologyGraphDiagnostic::InvalidParameter;
                    return Result::InvalidArgument;
                }
            }
            ++inDegree[i];
        }
    }

    std::uint8_t emitted[kMaxGraphNodes]{};
    std::size_t emittedCount = 0;
    while (emittedCount < specCount) {
        std::size_t next = specCount;
        for (std::size_t i = 0; i < specCount; ++i) {
            if (!emitted[i] && inDegree[i] == 0) {
                next = i;
                break;
            }
        }
        if (next == specCount) {
            diagnostic = TopologyGraphDiagnostic::Cycle;
            return Result::InvalidArgument;
        }
        emitted[next] = 1;
        ++emittedCount;
        for (std::size_t i = 0; i < specCount; ++i) {
            if (emitted[i]) continue;
            for (std::size_t p = 0; p < specs[i].parentCount; ++p) {
                if (specs[i].parentIndices[p] == next) {
                    --inDegree[i];
                }
            }
        }
    }

    return Result::Ok;
}

Result scheduleTopologyGraph(
    const TopologyGraphNodeSpec* specs, std::size_t specCount,
    std::size_t* executionOrder, std::size_t orderCapacity,
    TopologyGraphDiagnostic& diagnostic) noexcept {
    const Result valid = validateTopologyGraph(specs, specCount, diagnostic);
    if (valid != Result::Ok) return valid;
    if (!executionOrder || orderCapacity < specCount) {
        diagnostic = TopologyGraphDiagnostic::InsufficientCapacity;
        return Result::InsufficientWork;
    }

    std::uint32_t inDegree[kMaxGraphNodes]{};
    std::uint8_t emitted[kMaxGraphNodes]{};
    for (std::size_t i = 0; i < specCount; ++i) {
        inDegree[i] = static_cast<std::uint32_t>(specs[i].parentCount);
    }
    for (std::size_t step = 0; step < specCount; ++step) {
        std::size_t next = specCount;
        for (std::size_t i = 0; i < specCount; ++i) {
            if (!emitted[i] && inDegree[i] == 0) {
                next = i;
                break;
            }
        }
        executionOrder[step] = next;
        emitted[next] = 1;
        for (std::size_t i = 0; i < specCount; ++i) {
            if (emitted[i]) continue;
            for (std::size_t p = 0; p < specs[i].parentCount; ++p) {
                if (specs[i].parentIndices[p] == next) {
                    --inDegree[i];
                }
            }
        }
    }
    return Result::Ok;
}

Result evaluateTopologyGraph(
    const Node* particles, std::size_t particleCount,
    const TopologyGraphNodeSpec* specs, std::size_t specCount,
    TopologyGraphStorage storage,
    TopologyGraphNodeOutput* outputs, std::size_t outputCapacity,
    TopologyGraphDiagnostic& diagnostic) noexcept {
    diagnostic = TopologyGraphDiagnostic::None;
    if (particleCount > 0 && !particles) {
        diagnostic = TopologyGraphDiagnostic::InvalidParameter;
        return Result::InvalidArgument;
    }
    if (particleCount > 0) {
        const Result nodeRes = validateNodes(particles, particleCount);
        if (nodeRes != Result::Ok) {
            diagnostic = TopologyGraphDiagnostic::InvalidParameter;
            return nodeRes;
        }
    }

    const Result schedRes = scheduleTopologyGraph(
        specs, specCount, storage.executionOrder, storage.executionOrderCapacity, diagnostic);
    if (schedRes != Result::Ok) return schedRes;

    if (!outputs || outputCapacity < specCount) {
        diagnostic = TopologyGraphDiagnostic::InsufficientCapacity;
        return Result::InsufficientWork;
    }

    for (std::size_t i = 0; i < specCount; ++i) {
        outputs[i] = TopologyGraphNodeOutput{};
    }

    std::size_t edgeOffset = 0;
    std::size_t scalarOffset = 0;
    std::size_t pathOffset = 0;
    std::size_t pathIndexOffset = 0;

    for (std::size_t step = 0; step < specCount; ++step) {
        const std::size_t nodeIdx = storage.executionOrder[step];
        const TopologyGraphNodeSpec& spec = specs[nodeIdx];
        TopologyGraphNodeOutput& out = outputs[nodeIdx];
        std::memcpy(out.topologyId, spec.topologyId, 16);
        out.relation = spec.relation;
        out.view.nodes = particles;
        out.view.nodeCount = particleCount;

        if (spec.mode == TopologyGraphNodeMode::Sequential || spec.mode == TopologyGraphNodeMode::Spatial) {
            if (spec.parentCount != 0) {
                diagnostic = TopologyGraphDiagnostic::InvalidParameter;
                return Result::InvalidArgument;
            }
            std::size_t written = 0;
            const Result r = buildBaseEdges(particles, particleCount, spec, storage, edgeOffset, written, diagnostic);
            if (r != Result::Ok) return r;
            out.view.edges = storage.edges + edgeOffset;
            out.view.edgeCount = written;
            edgeOffset += written;
        } else if (spec.mode == TopologyGraphNodeMode::Merge) {
            if (spec.parentCount == 0) {
                diagnostic = TopologyGraphDiagnostic::InvalidParameter;
                return Result::InvalidArgument;
            }
            std::size_t written = 0;
            Edge* dst = storage.edges + edgeOffset;
            const std::size_t cap = storage.edgeCapacity >= edgeOffset ? storage.edgeCapacity - edgeOffset : 0;
            for (std::size_t p = 0; p < spec.parentCount; ++p) {
                const View& pv = outputs[spec.parentIndices[p]].view;
                for (std::size_t e = 0; e < pv.edgeCount; ++e) {
                    Edge candidate = pv.edges[e];
                    if (spec.relation != 0) {
                        candidate.relation = spec.relation;
                    }
                    bool dup = false;
                    for (std::size_t k = 0; k < written; ++k) {
                        if (sameEdgeKey(dst[k], candidate)) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) continue;
                    if (written >= cap || !storage.edges) {
                        diagnostic = TopologyGraphDiagnostic::InsufficientCapacity;
                        return Result::InsufficientWork;
                    }
                    dst[written++] = candidate;
                }
            }
            out.view.edges = dst;
            out.view.edgeCount = written;
            edgeOffset += written;
        } else if (spec.mode == TopologyGraphNodeMode::Filter) {
            if (spec.parentCount != 1) {
                diagnostic = TopologyGraphDiagnostic::InvalidParameter;
                return Result::InvalidArgument;
            }
            const View& pv = outputs[spec.parentIndices[0]].view;
            Edge* dst = storage.edges + edgeOffset;
            const std::size_t cap = storage.edgeCapacity >= edgeOffset ? storage.edgeCapacity - edgeOffset : 0;
            std::size_t written = 0;
            for (std::size_t e = 0; e < pv.edgeCount; ++e) {
                const Edge& srcEdge = pv.edges[e];
                if (spec.filterByRelation && srcEdge.relation != spec.filterRelation) continue;
                if (spec.maxEdgeLength > 0.0) {
                    double len = 0.0;
                    const Result dr = euclidean(pv, srcEdge.source, srcEdge.target, len);
                    if (dr != Result::Ok) {
                        return mapTopologyResult(dr, diagnostic);
                    }
                    if (len > spec.maxEdgeLength) continue;
                }
                if (written >= cap || !storage.edges) {
                    diagnostic = TopologyGraphDiagnostic::InsufficientCapacity;
                    return Result::InsufficientWork;
                }
                Edge filtered = srcEdge;
                if (spec.relation != 0) {
                    filtered.relation = spec.relation;
                }
                dst[written++] = filtered;
            }
            out.view.edges = dst;
            out.view.edgeCount = written;
            edgeOffset += written;
        } else if (spec.mode == TopologyGraphNodeMode::ShortestPath) {
            if (spec.parentCount > 1) {
                diagnostic = TopologyGraphDiagnostic::InvalidParameter;
                return Result::InvalidArgument;
            }
            View sourceView{};
            if (spec.parentCount == 1) {
                sourceView = outputs[spec.parentIndices[0]].view;
            } else {
                std::size_t written = 0;
                const Result r = buildBaseEdges(particles, particleCount, spec, storage, edgeOffset, written, diagnostic);
                if (r != Result::Ok) return r;
                sourceView.nodes = particles;
                sourceView.nodeCount = particleCount;
                sourceView.edges = storage.edges + edgeOffset;
                sourceView.edgeCount = written;
                edgeOffset += written;
            }
            if (particleCount > 0) {
                if (!storage.distanceScratch || storage.distanceScratchCapacity < particleCount ||
                    !storage.visitedScratch || storage.visitedScratchCapacity < particleCount ||
                    !storage.scalars || scalarOffset + particleCount > storage.scalarCapacity) {
                    diagnostic = TopologyGraphDiagnostic::InsufficientCapacity;
                    return Result::InsufficientWork;
                }
                const Result dr = distances(
                    sourceView, spec.sourceNodes, spec.sourceCount,
                    spec.metric, spec.pathDirection,
                    spec.filterByRelation, spec.filterRelation,
                    spec.maxDistance, spec.pathBudget,
                    storage.distanceScratch, storage.visitedScratch, particleCount);
                if (dr != Result::Ok) {
                    return mapTopologyResult(dr, diagnostic);
                }
                double* scalarOut = storage.scalars + scalarOffset;
                for (std::size_t i = 0; i < particleCount; ++i) {
                    scalarOut[i] = storage.distanceScratch[i].reachable ? storage.distanceScratch[i].value : -1.0;
                }
                out.scalarAttributes = scalarOut;
                out.scalarCount = particleCount;
                scalarOffset += particleCount;
            }
            out.view = sourceView;
        } else if (spec.mode == TopologyGraphNodeMode::NeighborPropagation) {
            if (spec.parentCount > 1) {
                diagnostic = TopologyGraphDiagnostic::InvalidParameter;
                return Result::InvalidArgument;
            }
            View sourceView{};
            const double* parentScalars = nullptr;
            std::size_t parentScalarCount = 0;
            if (spec.parentCount == 1) {
                const TopologyGraphNodeOutput& parent = outputs[spec.parentIndices[0]];
                sourceView = parent.view;
                parentScalars = parent.scalarAttributes;
                parentScalarCount = parent.scalarCount;
            } else {
                std::size_t written = 0;
                const Result r = buildBaseEdges(particles, particleCount, spec, storage, edgeOffset, written, diagnostic);
                if (r != Result::Ok) return r;
                sourceView.nodes = particles;
                sourceView.nodeCount = particleCount;
                sourceView.edges = storage.edges + edgeOffset;
                sourceView.edgeCount = written;
                edgeOffset += written;
            }
            if (particleCount > 0) {
                if (!storage.scalarScratchA || !storage.scalarScratchB ||
                    storage.scalarScratchCapacity < particleCount ||
                    !storage.scalars || scalarOffset + particleCount > storage.scalarCapacity) {
                    diagnostic = TopologyGraphDiagnostic::InsufficientCapacity;
                    return Result::InsufficientWork;
                }
                double* bufA = storage.scalarScratchA;
                double* bufB = storage.scalarScratchB;
                if (spec.initialValues && spec.initialValueCount >= particleCount) {
                    std::copy_n(spec.initialValues, particleCount, bufA);
                } else if (parentScalars && parentScalarCount >= particleCount) {
                    std::copy_n(parentScalars, particleCount, bufA);
                } else {
                    std::fill_n(bufA, particleCount, 0.0);
                }
                double* currentIn = bufA;
                double* currentOut = bufB;
                if (spec.passes == 0) {
                    std::copy_n(bufA, particleCount, storage.scalars + scalarOffset);
                } else {
                    for (std::size_t pass = 0; pass < spec.passes; ++pass) {
                        std::size_t written = 0;
                        const Result pr = propagateNeighbors(
                            sourceView, currentIn, particleCount,
                            spec.propDirection, spec.filterByRelation, spec.filterRelation,
                            spec.operation, spec.includeSelf, spec.emptyPolicy,
                            spec.propBudget, storage.indexScratch, storage.indexScratchCapacity,
                            currentOut, particleCount, written);
                        if (pr != Result::Ok) {
                            return mapTopologyResult(pr, diagnostic);
                        }
                        std::swap(currentIn, currentOut);
                    }
                    std::copy_n(currentIn, particleCount, storage.scalars + scalarOffset);
                }
                out.scalarAttributes = storage.scalars + scalarOffset;
                out.scalarCount = particleCount;
                scalarOffset += particleCount;
            }
            out.view = sourceView;
        } else {
            diagnostic = TopologyGraphDiagnostic::UnsupportedMode;
            return Result::InvalidArgument;
        }

        if (spec.buildRibbonPaths && out.view.edgeCount > 0) {
            if (!storage.paths || pathOffset > storage.pathCapacity ||
                !storage.pathIndices || pathIndexOffset > storage.pathIndexCapacity) {
                diagnostic = TopologyGraphDiagnostic::InsufficientCapacity;
                return Result::InsufficientWork;
            }
            std::size_t pathCount = 0;
            std::size_t indexCount = 0;
            PathDiagnostic pathDiag = PathDiagnostic::None;
            const std::uint32_t pathRelation = out.view.edges[0].relation;
            const Result pr = buildPaths(
                out.view, pathRelation,
                storage.pathNodeWork, storage.pathNodeWorkCapacity,
                storage.pathEdgeWork, storage.pathEdgeWorkCapacity,
                storage.pathQueue, storage.pathQueueCapacity,
                storage.paths + pathOffset, storage.pathCapacity - pathOffset,
                storage.pathIndices + pathIndexOffset, storage.pathIndexCapacity - pathIndexOffset,
                pathCount, indexCount, pathDiag);
            if (pr != Result::Ok) {
                return mapTopologyResult(pr, diagnostic);
            }
            out.paths = storage.paths + pathOffset;
            out.pathCount = pathCount;
            out.pathIndices = storage.pathIndices + pathIndexOffset;
            out.pathIndexCount = indexCount;
            pathOffset += pathCount;
            pathIndexOffset += indexCount;
        }
    }

    return Result::Ok;
}

} // namespace liberafx::topology
