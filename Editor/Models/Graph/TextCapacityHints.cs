using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.PointSets;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #504: what the Problems list says when a particle system places one particle per point of a Text or a Point Grid whose point count is
/// larger than the system's Capacity. Points past Capacity are never born, leaving a part of it missing.
/// </summary>
internal static class TextCapacityHints
{
    public const string TextKey = "PointSet.TextCapacity";

    /// <param name="Path">Nodes from the root down to the particle system.</param>
    public sealed record Found(IReadOnlyList<Guid> Path, string Particle, string PointSet, int PointCount, long Capacity);

    /// <summary>Whether the Attribute Graph holds a Text or a Point Grid (directly or via a Point Set library link).</summary>
    public static bool HasCountedPoints(GraphSnapshot root) =>
        GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is { } graph &&
        graph.Nodes.Any(node => TextPointSource.IsText(node) || GridPointSource.IsGrid(node) || PointSetLibrary.IsLibrary(node));

    /// <summary>Whether a graph or any group inside it contains a particle system.</summary>
    public static bool HasParticles(GraphSnapshot graph) => graph.Nodes.Any(node =>
        CpuParticleSchema.IsContainer(node.Kind) || node.Kind == GpuParticleEditorService.Kind ||
        (node.Kind == GraphNodeKind.GraphGroup || node.Kind == GraphNodeKind.SpawnableGroup) &&
        EffectNodeSchema.TryRead(node) is null && node.ChildGraph is { } child && HasParticles(child));

    /// <summary>All particle systems under <paramref name="root"/> whose Capacity is below the known point count of a Text they place one particle per point on.</summary>
    public static IEnumerable<Found> Of(GraphSnapshot root)
    {
        var textSets = TextPointCounts(root);
        if (textSets.Count == 0) yield break;
        foreach (var found in Find(root, [], textSets)) yield return found;
    }

    private static IEnumerable<Found> Find(GraphSnapshot graph, Guid[] path, IReadOnlyDictionary<string, int> textSets)
    {
        foreach (var node in graph.Nodes)
        {
            if (GraphLayers.IsHidden(node.Kind)) continue;
            Guid[] here = [.. path, node.Id];
            if (CpuParticleSchema.IsContainer(node.Kind) || node.Kind == GpuParticleEditorService.Kind)
            {
                if (CapacityOf(node) is not { } capacity) continue;
                foreach (var setName in PlacedOnePerPointSets(node, textSets))
                {
                    var count = textSets[setName];
                    if (count > capacity) yield return new(here, node.Name, setName, count, capacity);
                }
            }
            else if ((node.Kind == GraphNodeKind.GraphGroup || node.Kind == GraphNodeKind.SpawnableGroup) &&
                     EffectNodeSchema.TryRead(node) is null && node.ChildGraph is { } child)
            {
                foreach (var found in Find(child, here, textSets)) yield return found;
            }
        }
    }

    private static long? CapacityOf(GraphNodeSnapshot particle)
    {
        if (CpuParticleSchema.IsContainer(particle.Kind))
        {
            var value = PointSetTable.EffectiveValue(particle, "capacity");
            if (value.ValueKind != JsonValueKind.Number) return null;
            var number = value.GetDouble();
            return double.IsFinite(number) && number >= 1 ? (long)Math.Round(number) : null;
        }
        if (particle.Kind == GpuParticleEditorService.Kind)
        {
            var capacity = GpuParticleEditorService.ReadState(particle).Program.Capacity;
            return capacity >= 1 ? capacity : null;
        }
        return null;
    }

    private static Dictionary<string, int> TextPointCounts(GraphSnapshot root)
    {
        var result = new Dictionary<string, int>(StringComparer.Ordinal);
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is not { } rawGraph ||
            TryLowerReroutes(rawGraph) is not { } graph) return result;
        foreach (var output in graph.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind))
        {
            var name = PointSetTable.OutputName(output);
            if (name.Length == 0 || result.ContainsKey(name)) continue;
            if (TraceTextCount(graph, output, []) is { } count && count > 0)
                result[name] = count;
        }
        return result;
    }

    private static int? TraceTextCount(GraphSnapshot graph, GraphNodeSnapshot output, HashSet<string> visitedNames)
    {
        if (IsFrozen(output) || MergeDistance(output) > 0) return null;
        var byId = graph.Nodes.ToDictionary(node => node.Id);
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        var visited = new HashSet<Guid>();
        var current = output;
        while (true)
        {
            if (!visited.Add(current.Id)) return null;
            var expectedPort = current.Id == output.Id ? "model" : "value";
            var wire = incoming[current.Id].FirstOrDefault(edge => edge.TargetPortId == expectedPort);
            if (wire is null || !byId.TryGetValue(wire.SourceNodeId, out var source)) return null;

            if (GridPointSource.IsGrid(source)) return incoming[source.Id].Any() ? null : GridPointSource.PointCount(source);
            if (TextPointSource.IsText(source))
            {
                // A runtime/game-fed Text input (if connected) has an unknown point count at edit time.
                if (incoming[source.Id].Any()) return null;
                return TextPointSource.PointCount(source);
            }
            if (PointSetLibrary.IsLibrary(source))
            {
                PointSetLibraryLink? link;
                try { link = PointSetLibrary.ReadLink(source); }
                catch (InvalidDataException) { return null; }
                // Soft libraries are swapped by the game at runtime, so the point count is not fixed here.
                if (link is null || link.Soft || !visitedNames.Add($"{link.Id:N}:{link.Output}")) return null;
                if (PointSetLibrary.EmbeddedGraph(source) is not { } rawEmbedded ||
                    TryLowerReroutes(rawEmbedded) is not { } embedded) return null;
                var innerOutput = embedded.Nodes.FirstOrDefault(n => n.Kind.Value == PointSetTable.OutputKind && PointSetTable.OutputName(n) == link.Output);
                return innerOutput is null ? null : TraceTextCount(embedded, innerOutput, visitedNames);
            }
            if (source.Kind.Value is "PointSetSort" or "PointSetConstrain" or "PointSetConstraintShape" ||
                source.Kind.Value == PointSetTable.AttributesKind)
            {
                current = source;
                continue;
            }
            // PointSetWeight, ExternalPoints, EngineMesh, SkeletalMesh, EngineSpline, Particles, Events, etc.
            return null;
        }
    }

    private static bool IsFrozen(GraphNodeSnapshot output) =>
        PointSetTable.EffectiveValue(output, "useFrozen").ValueKind == JsonValueKind.True &&
        PointSetTable.EffectiveValue(output, "frozenData") is { ValueKind: JsonValueKind.String } data &&
        !string.IsNullOrWhiteSpace(data.GetString());

    private static double MergeDistance(GraphNodeSnapshot output) =>
        PointSetTable.EffectiveValue(output, "mergeDistance") is { ValueKind: JsonValueKind.Number } number &&
        double.IsFinite(number.GetDouble()) ? number.GetDouble() : 0;

    private static IEnumerable<string> PlacedOnePerPointSets(GraphNodeSnapshot particle, IReadOnlyDictionary<string, int> textSets)
    {
        var sampled = new HashSet<string>(StringComparer.Ordinal);
        if (CpuParticleSchema.IsContainer(particle.Kind))
        {
            foreach (var stage in particle.ChildGraph?.Nodes ?? [])
                if (CpuParticleSchema.Name(stage.Kind) is "CpuParticleSpawn" or "CpuParticleUpdate" &&
                    stage.ChildGraph is { } stageGraph && TryLowerReroutes(stageGraph) is { } loweredStage)
                    CollectCpuVertexSamples(loweredStage, textSets, sampled);
        }
        else if (particle.Kind == GpuParticleEditorService.Kind)
        {
            var state = GpuParticleEditorService.ReadState(particle);
            foreach (var kernel in state.Program.Kernels)
                if (kernel.Stage is KernelStage.Spawn or KernelStage.Update)
                    CollectGpuVertexSamples(kernel, textSets, sampled);
            var groups = GpuKernelGroups.Stages(particle);
            foreach (var group in particle.ChildGraph?.Nodes ?? [])
                if (group.ChildGraph is { } groupGraph &&
                    groups.GetValueOrDefault(group.Id) is NodePlace.GpuSpawn or NodePlace.GpuUpdate &&
                    TryLowerReroutes(groupGraph) is { } loweredGroup)
                    CollectCpuVertexSamples(loweredGroup, textSets, sampled);
        }
        if (sampled.Count == 0) yield break;

        var emission = EmissionGraph(particle) is { } rawEmission ? TryLowerReroutes(rawEmission) : null;
        var gpuBurst = particle.Kind == GpuParticleEditorService.Kind ? GpuParticleEditorService.ReadState(particle).Program.InitialBurst : null;
        var staticBurst = emission is not null ? StaticBurstCount(emission) : 0;
        foreach (var setName in sampled)
        {
            var pointCount = textSets[setName];
            var onePerPoint = (emission is not null && (HasPointSetCountBurst(emission, setName) || staticBurst >= pointCount)) ||
                (gpuBurst is { } burst && burst >= pointCount);
            if (onePerPoint) yield return setName;
        }
    }

    private static GraphSnapshot? EmissionGraph(GraphNodeSnapshot particle) =>
        (ParticleEmission.Stage(particle.ChildGraph) ??
         ParticleEmission.Stage(ParticleEmission.Complete(new([particle], [])).Nodes[0].ChildGraph))?.ChildGraph;

    private static void CollectCpuVertexSamples(GraphSnapshot graph, IReadOnlyDictionary<string, int> textSets, HashSet<string> found)
    {
        var byId = graph.Nodes.ToDictionary(node => node.Id);
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        foreach (var node in graph.Nodes)
        {
            if (node.Kind == GraphNodeKind.GraphGroup && EffectNodeSchema.TryRead(node) is null && node.ChildGraph is { } child)
            {
                CollectCpuVertexSamples(child, textSets, found);
                continue;
            }
            if (node.Kind.Value != "PointSetSample") continue;
            var domain = ChoiceOrDefault(node, "domain", "surface");
            if (domain != "vertex") continue;
            if (ChoiceOrDefault(node, "indexMode", "wrap") == "fit") continue;
            if (!graph.Connections.Any(edge => edge.SourceNodeId == node.Id)) continue;
            var indexEdge = incoming[node.Id].FirstOrDefault(edge => edge.TargetPortId == "index");
            if (indexEdge is null || IsConstantFloatSource(indexEdge.SourceNodeId, byId)) continue;
            foreach (var setName in ResolveSamplePointSets(node, byId, incoming))
                if (textSets.ContainsKey(setName)) found.Add(setName);
        }
    }

    private static bool IsConstantFloatSource(Guid id, Dictionary<Guid, GraphNodeSnapshot> byId) =>
        byId.TryGetValue(id, out var node) && (node.Kind == GraphNodeKind.Float || node.Kind == GraphNodeKind.Int32);

    private static IEnumerable<string> ResolveSamplePointSets(GraphNodeSnapshot sample, Dictionary<Guid, GraphNodeSnapshot> byId,
        ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        var wired = incoming[sample.Id].FirstOrDefault(edge => edge.TargetPortId == PointSetChoices.Port);
        if (wired is null)
        {
            var name = ChoiceOrDefault(sample, PointSetChoices.Port, "").Trim();
            if (name.Length > 0) yield return name;
            yield break;
        }
        var pending = new Stack<Guid>([wired.SourceNodeId]);
        var visited = new HashSet<Guid>();
        while (pending.Count > 0)
        {
            var id = pending.Pop();
            if (!visited.Add(id) || !byId.TryGetValue(id, out var node)) continue;
            if (node.Kind.Value == PointSetChoices.CardKind)
            {
                var name = ChoiceOrDefault(node, PointSetChoices.Port, "").Trim();
                if (name.Length > 0) yield return name;
            }
            else if (SelectSchema.IsNode(node.Kind))
            {
                foreach (var edge in incoming[id].Where(edge => SelectSchema.IsValuePort(edge.TargetPortId)))
                    pending.Push(edge.SourceNodeId);
            }
        }
    }

    private static void CollectGpuVertexSamples(KernelGraph kernel, IReadOnlyDictionary<string, int> textSets, HashSet<string> found)
    {
        var byId = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        foreach (var node in kernel.Nodes)
        {
            if (node.Op != GpuOp.PointSetSample || node.ComponentIndex != 0 || node.Resource is null) continue;
            var name = node.Resource.Trim();
            if (!textSets.ContainsKey(name)) continue;
            var used = kernel.Nodes.Any(other => other.Inputs.Contains(node.Id, StringComparer.Ordinal)) ||
                kernel.Writes.Any(write => write.Value == node.Id);
            if (!used) continue;
            var indexId = node.Inputs.Count > 0 ? node.Inputs[0] : "";
            if (string.IsNullOrEmpty(indexId) || IsGpuConstant(indexId, byId, [])) continue;
            found.Add(name);
        }
    }

    private static bool IsGpuConstant(string id, Dictionary<string, GpuNode> byId, HashSet<string> visited)
    {
        if (!visited.Add(id) || !byId.TryGetValue(id, out var node)) return true;
        if (node.Op == GpuOp.Reroute && node.Inputs.Count == 1) return IsGpuConstant(node.Inputs[0], byId, visited);
        return node.Op == GpuOp.Constant;
    }

    private static bool HasPointSetCountBurst(GraphSnapshot emission, string setName) =>
        HasPointSetCountBurst(emission, setName, out _);

    private static bool HasPointSetCountBurst(GraphSnapshot emission, string setName, out HashSet<string> groupOutputs)
    {
        groupOutputs = [];
        var byId = emission.Nodes.ToDictionary(node => node.Id);
        var outgoing = emission.Connections.ToLookup(edge => edge.SourceNodeId);
        var seeds = new List<(Guid Id, string? Port)>();
        foreach (var node in emission.Nodes)
        {
            if (node.Kind == GraphNodeKind.GraphGroup && EffectNodeSchema.TryRead(node) is null && node.ChildGraph is { } child)
            {
                if (HasPointSetCountBurst(child, setName, out var innerOutputs)) return true;
                foreach (var outputPort in innerOutputs) seeds.Add((node.Id, outputPort));
                continue;
            }
            if (node.Kind.Value != PointSetCountBinding.Kind) continue;
            var pointSet = ChoiceOrDefault(node, "pointSet", "").Trim();
            var domain = ChoiceOrDefault(node, "domain", "vertex");
            if (pointSet == setName && domain == "vertex") seeds.Add((node.Id, null));
        }
        return ReachesBurst(seeds, byId, outgoing, groupOutputs);
    }

    private static bool ReachesBurst(List<(Guid Id, string? Port)> seeds, Dictionary<Guid, GraphNodeSnapshot> byId,
        ILookup<Guid, GraphConnectionSnapshot> outgoing, HashSet<string> groupOutputs)
    {
        var visited = new HashSet<(Guid, string?)>();
        var pending = new Queue<(Guid Id, string? Port)>(seeds);
        while (pending.Count > 0)
        {
            var current = pending.Dequeue();
            if (!visited.Add(current)) continue;
            foreach (var edge in outgoing[current.Id])
            {
                if (current.Port is not null && edge.SourcePortId != current.Port) continue;
                if (!byId.TryGetValue(edge.TargetNodeId, out var target)) continue;
                if (EmissionBirths.Of(target) == EmissionBirths.OnSignal && edge.TargetPortId == "value") return true;
                if (GroupBoundarySchema.IsOutput(target.Kind))
                {
                    groupOutputs.Add(GroupBoundarySchema.OutputPortId(target.Id));
                    continue;
                }
                if (EmissionBirths.Of(target) == EmissionBirths.Endless || target.Kind.Value == "Divide") continue;
                pending.Enqueue((target.Id, null));
            }
        }
        return false;
    }

    private static double StaticBurstCount(GraphSnapshot emission)
    {
        var byId = emission.Nodes.ToDictionary(node => node.Id);
        var incoming = emission.Connections.ToLookup(edge => edge.TargetNodeId);
        var total = 0.0;
        foreach (var node in emission.Nodes)
        {
            if (node.Kind == GraphNodeKind.GraphGroup && EffectNodeSchema.TryRead(node) is null && node.ChildGraph is { } child)
                total += StaticBurstCount(child);
            if (EmissionBirths.Of(node) != EmissionBirths.OnSignal) continue;
            var wire = incoming[node.Id].FirstOrDefault(edge => edge.TargetPortId == "value");
            var times = BurstTiming.Of(node)?.Count ?? 1;
            if (wire is null)
            {
                if (PointSetTable.EffectiveValue(node, "value") is { ValueKind: JsonValueKind.Number } num && double.IsFinite(num.GetDouble()))
                    total += times * Math.Max(0, num.GetDouble());
            }
            else if (ConstantFloatValue(wire.SourceNodeId, byId) is { } constant)
            {
                total += times * Math.Max(0, constant);
            }
        }
        return total;
    }

    private static double? ConstantFloatValue(Guid id, Dictionary<Guid, GraphNodeSnapshot> byId)
    {
        if (!byId.TryGetValue(id, out var node)) return null;
        if ((node.Kind == GraphNodeKind.Float || node.Kind == GraphNodeKind.Int32) &&
            PointSetTable.EffectiveValue(node, "value") is { ValueKind: JsonValueKind.Number } num &&
            double.IsFinite(num.GetDouble()))
            return num.GetDouble();
        return null;
    }

    private static GraphSnapshot? TryLowerReroutes(GraphSnapshot graph)
    {
        try { return RerouteLowering.Lower(graph); }
        catch (InvalidDataException) { return null; }
    }

    private static string ChoiceOrDefault(GraphNodeSnapshot node, string id, string fallback) =>
        PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? fallback : fallback;
}
