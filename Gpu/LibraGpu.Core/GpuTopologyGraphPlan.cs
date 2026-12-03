using System.Text.Json.Serialization;

namespace LibraGpu.Core;

public enum GpuTopologyPassKind
{
    Chain = 0,
    Trail = 1,
    SequentialDiagnostic = 2,
    Spatial = 3,
    Merge = 4,
    Filter = 5,
    ShortestPath = 6,
    NeighborPropagation = 7
}

public sealed record GpuTopologyGraphNodeSpec(
    Guid TopologyId,
    GpuTopologyPassKind Kind,
    IReadOnlyList<Guid> ParentTopologyIds,
    double SearchRadius = 1.0,
    int MaxNeighbors = 8,
    int MaxHops = 8,
    int TrailMaxPoints = 16);

public sealed record GpuTopologyPassPlan(
    int PassIndex,
    Guid TopologyId,
    GpuTopologyPassKind Kind,
    IReadOnlyList<int> ParentPassIndices,
    uint DispatchGroupsX,
    uint ThreadsX,
    bool UsesSpatialHashGrid,
    uint EstimatedSegmentCapacity);

public sealed record GpuTopologyGraphPlan(
    uint ParticleCapacity,
    uint ThreadsPerGroup,
    uint DispatchGroupsX,
    uint TotalEstimatedSegments,
    IReadOnlyList<GpuTopologyPassPlan> Passes);

/// <summary>
/// Compiles a multi-node topology DAG into a scalable GPU compute pass schedule
/// without the legacy 64/256 single-workgroup ribbon cap.
/// </summary>
public static class GpuTopologyGraphCompiler
{
    public const uint ThreadsPerGroup = 64;

    public static GpuTopologyGraphPlan Compile(
        uint particleCapacity,
        IReadOnlyList<GpuTopologyGraphNodeSpec> nodes,
        GpuLimits? limits = null)
    {
        ArgumentNullException.ThrowIfNull(nodes);
        limits ??= new GpuLimits();
        if (particleCapacity == 0 || (ulong)particleCapacity * ParticleAbi.Stride > limits.MaxParticleBytes ||
            (ulong)particleCapacity * ParticleAbi.Stride > uint.MaxValue)
            throw new InvalidDataException("Particle capacity is zero or exceeds GPU memory limits.");
        if (nodes.Count == 0)
            throw new InvalidDataException("GPU topology graph requires at least one node.");

        var indexById = new Dictionary<Guid, int>(nodes.Count);
        for (var i = 0; i < nodes.Count; i++)
        {
            var node = nodes[i] ?? throw new InvalidDataException("Topology node cannot be null.");
            if (node.TopologyId == Guid.Empty || !indexById.TryAdd(node.TopologyId, i))
                throw new InvalidDataException($"Duplicate or empty topology node ID '{node.TopologyId}'.");
        }

        var inDegree = new int[nodes.Count];
        var dependents = Enumerable.Range(0, nodes.Count).Select(_ => new List<int>()).ToArray();
        for (var i = 0; i < nodes.Count; i++)
        {
            var seen = new HashSet<Guid>();
            foreach (var parentId in nodes[i].ParentTopologyIds)
            {
                if (parentId == nodes[i].TopologyId || !indexById.TryGetValue(parentId, out var parentIdx))
                    throw new InvalidDataException($"Topology node '{nodes[i].TopologyId}' has an invalid parent '{parentId}'.");
                if (!seen.Add(parentId))
                    throw new InvalidDataException($"Topology node '{nodes[i].TopologyId}' has duplicate parent '{parentId}'.");
                inDegree[i]++;
                dependents[parentIdx].Add(i);
            }
        }

        var order = new List<int>(nodes.Count);
        var emitted = new bool[nodes.Count];
        for (var step = 0; step < nodes.Count; step++)
        {
            var next = -1;
            for (var i = 0; i < nodes.Count; i++)
            {
                if (!emitted[i] && inDegree[i] == 0)
                {
                    next = i;
                    break;
                }
            }
            if (next < 0)
                throw new InvalidDataException("GPU topology graph contains a cycle.");
            emitted[next] = true;
            order.Add(next);
            foreach (var child in dependents[next])
                inDegree[child]--;
        }

        var dispatchGroupsX = (uint)(((ulong)particleCapacity + ThreadsPerGroup - 1) / ThreadsPerGroup);
        var passIndexByNode = new Dictionary<Guid, int>(nodes.Count);
        var passes = new List<GpuTopologyPassPlan>(nodes.Count);
        ulong totalSegments = 0;

        for (var passIdx = 0; passIdx < order.Count; passIdx++)
        {
            var node = nodes[order[passIdx]];
            passIndexByNode[node.TopologyId] = passIdx;
            var parentPassIndices = node.ParentTopologyIds.Select(pid => passIndexByNode[pid]).ToArray();
            var usesSpatialGrid = node.Kind is GpuTopologyPassKind.Spatial or GpuTopologyPassKind.ShortestPath or GpuTopologyPassKind.NeighborPropagation;
            ulong estSegments = node.Kind switch
            {
                GpuTopologyPassKind.Chain or GpuTopologyPassKind.SequentialDiagnostic => particleCapacity > 0 ? particleCapacity - 1 : 0,
                GpuTopologyPassKind.Trail => (ulong)particleCapacity * (uint)Math.Max(1, node.TrailMaxPoints - 1),
                GpuTopologyPassKind.Spatial or GpuTopologyPassKind.ShortestPath or GpuTopologyPassKind.NeighborPropagation =>
                    (ulong)particleCapacity * (uint)Math.Clamp(node.MaxNeighbors, 1, 64),
                GpuTopologyPassKind.Merge => (ulong)parentPassIndices.Sum(p => (long)passes[p].EstimatedSegmentCapacity),
                GpuTopologyPassKind.Filter => parentPassIndices.Length > 0 ? passes[parentPassIndices[0]].EstimatedSegmentCapacity : 0,
                _ => particleCapacity
            };
            var clampedSegs = (uint)Math.Min(estSegments, uint.MaxValue);
            totalSegments = Math.Min(uint.MaxValue, totalSegments + clampedSegs);
            passes.Add(new GpuTopologyPassPlan(
                passIdx,
                node.TopologyId,
                node.Kind,
                parentPassIndices,
                dispatchGroupsX,
                ThreadsPerGroup,
                usesSpatialGrid,
                clampedSegs));
        }

        return new GpuTopologyGraphPlan(particleCapacity, ThreadsPerGroup, dispatchGroupsX, (uint)totalSegments, passes);
    }
}
