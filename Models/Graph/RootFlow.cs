using System.Text.Json;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Models.Graph;

/// <summary>#202: where a Point Set's points come from (the badge on the root Attribute card).</summary>
public enum PointSetOrigin { Effect, EngineMesh, Game, Shared, Particles }

/// <summary>One Point Set on the root Attribute card: its name, badge and source card (null when unwired).</summary>
public sealed record RootPointSet(string Name, PointSetOrigin Origin, GraphNodeSnapshot? Source);

/// <summary>
/// One side's Field / Topology / Constraint triangle (#202): how many Fields and ◆ topologies it holds and which of the
/// connections between them the effect uses. Constraint has no World / Local form yet (#193), so its corner is empty.
/// </summary>
public sealed record RootTriangle(int Fields, int Topologies, bool FieldToTopology, bool TopologyToField);

/// <summary>
/// The root page (#202, docs/design/local-topology.md §1): Attribute on top, World | Effect | Local in the middle, Draw at
/// the bottom. Built from the document alone, so the view only draws it and a test can check it.
/// </summary>
public sealed record RootFlow(
    IReadOnlyList<RootPointSet> PointSets,
    bool AttributeToWorld, bool AttributeToEffect, bool EffectToAttribute, bool AttributeToLocal,
    RootTriangle World, RootTriangle Local,
    bool EffectReadsWorld, bool EffectWritesWorld, bool EffectReadsLocal, bool EffectWritesLocal)
{
    private static readonly HashSet<string> PointSetReaders = new(StringComparer.Ordinal)
    {
        "PointSetSample", "PointSetRead", "PointSetReadAttribute", "PointSetInfo", "PointSetCurveSample", "PointSetCurveFollow", "PointSetCount"
    };

    private static readonly HashSet<string> FieldReaders = new(StringComparer.Ordinal)
    {
        "CpuParticleWorldField", "CpuParticleWorldFieldColor", "CpuParticleWorldFieldScalar", "CpuParticleWorldFieldVec3"
    };

    public static RootFlow Build(GraphSnapshot root)
    {
        // Point Sets and their badges.
        var pointSets = new List<RootPointSet>();
        var tagged = false;
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is { } attribute)
            foreach (var output in attribute.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind))
            {
                var name = PointSetTable.EffectiveValue(output, "name").GetString()?.Trim() ?? "";
                if (name.Length == 0) continue;
                GraphNodeSnapshot? source = null;
                try { source = PointSetTable.Source(attribute, output.Id)?.Source; }
                catch (InvalidDataException) { }
                tagged |= GraphLayers.ReadTags(output).Count > 0;
                pointSets.Add(new RootPointSet(name, Origin(source), source));
            }
        var setNames = pointSets.Select(set => set.Name).ToHashSet(StringComparer.Ordinal);

        // World: the World Field graph and World Topology.
        var worldFields = FieldNames(GraphLayers.Find(root, GraphLayer.Field)?.ChildGraph);
        var worldTopology = GraphLayers.Find(root, GraphLayer.Topology)?.ChildGraph;
        var worldTopologies = Outputs(worldTopology);
        var worldSources = Sources(worldTopology);
        var worldField = GraphLayers.Find(root, GraphLayer.Field)?.ChildGraph;

        // Local: every scope's Local Field and Local Topology graphs.
        var scopes = LocalFieldScopes.Build(root, "Root").DepthFirst().ToArray();
        var localFieldGraphs = scopes.Select(scope => scope.Container?.ChildGraph).OfType<GraphSnapshot>().ToArray();
        var localTopologyGraphs = scopes.Select(scope => scope.TopologyContainer?.ChildGraph).OfType<GraphSnapshot>().ToArray();
        var localFields = localFieldGraphs.SelectMany(graph => FieldNames(graph)).ToHashSet(StringComparer.Ordinal);
        var localTopologies = localTopologyGraphs.SelectMany(Outputs).ToHashSet(StringComparer.Ordinal);
        var localSources = localTopologyGraphs.SelectMany(Sources).ToHashSet(StringComparer.Ordinal);
        var localCollect = localFieldGraphs.Any(graph => graph.Nodes.Any(node => node.Kind.Value == WorldFieldTable.LocalCollectKind));

        // The Effect Graph: readers, writers and producers (outside the layers and scope containers).
        var effect = EffectNodes(root).ToArray();
        var producers = effect.Where(node => TopologyLayer.IsProducer(node.Kind) || TopologyLayer.IsParticleProducer(node.Kind) ||
                TopologyLayer.IsGpuParticleProducer(node.Kind))
            .Select(node => TopologyLayer.Text(node, TopologyLayer.ProducerParameter)).Where(name => name.Length > 0).ToHashSet(StringComparer.Ordinal);
        var fieldReads = effect.Where(node => FieldReaders.Contains(node.Kind.Value)).Select(node => Text(node, "field")).ToHashSet(StringComparer.Ordinal);
        var drawn = effect.Where(node => RibbonRendererSchema.Is(node.Kind)).Select(node => TopologyLayer.Text(node, TopologyLayer.DrawParameter))
            .Where(name => name.Length > 0).ToHashSet(StringComparer.Ordinal);
        var writesField = effect.Any(WorldFieldTable.WritesToWorldField);

        var derivedFromTopology = (GraphSnapshot? graph) => graph?.Nodes.Any(node => node.Kind.Value == WorldFieldTable.DerivedKind &&
            Number(node, "source") == 1) == true;
        var derivedFromPointSet = (GraphSnapshot? graph) => graph?.Nodes.Any(node => node.Kind.Value == WorldFieldTable.DerivedKind &&
            Number(node, "source") == 2) == true;

        var world = new RootTriangle(worldFields.Count, worldTopologies.Count,
            worldSources.Overlaps(worldFields), derivedFromTopology(worldField));
        var local = new RootTriangle(localFields.Count, localTopologies.Count,
            localSources.Overlaps(localFields), localFieldGraphs.Any(graph => derivedFromTopology(graph)));
        var worldCollect = worldField?.Nodes.Any(node => node.Kind.Value == "WorldFieldCollectParticles") == true;
        return new RootFlow(pointSets,
            AttributeToWorld: worldSources.Overlaps(setNames) || derivedFromPointSet(worldField) || tagged && worldCollect,
            AttributeToEffect: effect.Any(node => PointSetReaders.Contains(node.Kind.Value)),
            EffectToAttribute: pointSets.Any(set => set.Origin == PointSetOrigin.Particles),
            AttributeToLocal: localSources.Overlaps(setNames) || localFieldGraphs.Any(graph => derivedFromPointSet(graph)) || tagged && localCollect,
            World: world, Local: local,
            EffectReadsWorld: fieldReads.Overlaps(worldFields) || drawn.Overlaps(worldTopologies),
            EffectWritesWorld: writesField && worldCollect || worldSources.Overlaps(producers),
            EffectReadsLocal: fieldReads.Overlaps(localFields) || drawn.Overlaps(localTopologies),
            EffectWritesLocal: writesField && localCollect || localSources.Overlaps(producers));
    }

    /// <summary>The badge of a Point Set source card.</summary>
    public static PointSetOrigin Origin(GraphNodeSnapshot? source) => source?.Kind.Value switch
    {
        PointSetTable.EngineMeshKind or PointSetTable.SkeletalMeshKind or PointSetTable.EngineSplineKind => PointSetOrigin.EngineMesh,
        PointSetTable.ExternalPointsKind => LiberaFx.Services.PointSets.PointSetLibrary.IsLibrary(source) ? PointSetOrigin.Shared : PointSetOrigin.Game,
        PointSetTable.ParticlesKind or PointSetTable.EventsKind or PointSetTable.TopologyKind => PointSetOrigin.Particles,
        _ => PointSetOrigin.Effect
    };

    // The nodes of the Effect Graph at every depth, outside the layers and the hidden scope containers.
    private static IEnumerable<GraphNodeSnapshot> EffectNodes(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (GraphLayers.IsHidden(node.Kind)) continue;
            yield return node;
            if (node.ChildGraph is { } child)
                foreach (var nested in EffectNodes(child)) yield return nested;
        }
    }

    private static HashSet<string> FieldNames(GraphSnapshot? graph) =>
        (graph?.Nodes ?? []).Where(node => WorldFieldTable.IsFieldKind(node.Kind.Value)).Select(node => Text(node, "fieldName"))
            .Where(name => name.Length > 0).ToHashSet(StringComparer.Ordinal);

    private static HashSet<string> Outputs(GraphSnapshot? graph) =>
        (graph?.Nodes ?? []).Where(node => node.Kind == TopologyLayer.OutputKind).Select(node => TopologyLayer.Text(node, TopologyLayer.OutputParameter))
            .Where(name => name.Length > 0).ToHashSet(StringComparer.Ordinal);

    private static HashSet<string> Sources(GraphSnapshot? graph) =>
        (graph?.Nodes ?? []).Where(node => node.Kind == TopologyLayer.SourceKind).Select(node => TopologyLayer.Text(node, TopologyLayer.SourceParameter))
            .Where(name => name.Length > 0).ToHashSet(StringComparer.Ordinal);

    private static string Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString()?.Trim() ?? "" : "";

    private static double Number(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : 0;
}
