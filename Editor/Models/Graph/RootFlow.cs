using System.Text.Json;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Models.Graph;

/// <summary>#202: where a Point Set's points come from (the badge on the root Attribute card).</summary>
public enum PointSetOrigin { Effect, EngineMesh, Game, Shared, Particles }

/// <summary>One Point Set on the root Attribute card: its name, badge and source card (null when unwired).</summary>
public sealed record RootPointSet(string Name, PointSetOrigin Origin, GraphNodeSnapshot? Source);

/// <summary>
/// One side's Field / Topology / Constraint triangle (#202): how many Fields and ◆ topologies it holds and which of the
/// connections between them the effect uses. Constraints counts the Constrain Points cards (#193: the points decide the
/// side, RootConstraint.World); their arrows are used when the ◆ topology is on the same side.
/// </summary>
public sealed record RootTriangle(int Fields, int Topologies, bool FieldToTopology, bool TopologyToField,
    int Constraints = 0, bool TopologyToConstraint = false, bool ConstraintToTopology = false, bool FieldToConstraint = false);

/// <summary>#193: a Constrain Points card of the Attribute Graph: its node, its Point Set, and whether it is a World Constraint
/// (on shared points) or a Local one (on this effect's own points).</summary>
public sealed record RootConstraint(Guid NodeId, string PointSet, bool World);

/// <summary>What the Effect card counts, at every depth and so inside Spawnable Groups too. Fluids are Local Fields.</summary>
public sealed record RootEffectCounts(int DirectDraws, int CpuParticles, int GpuParticles, int SpawnableGroups);

/// <summary>
/// The root page (#202, docs/design/local-topology.md §1): Attribute on top, World | Effect | Local in the middle, Draw at
/// the bottom. Built from the document alone, so the view only draws it and a test can check it.
/// </summary>
public sealed record RootFlow(
    IReadOnlyList<RootPointSet> PointSets,
    bool AttributeToWorld, bool AttributeToEffect, bool EffectToAttribute, bool AttributeToLocal,
    RootTriangle World, RootTriangle Local,
    bool EffectReadsWorld, bool EffectWritesWorld, bool EffectReadsLocal, bool EffectWritesLocal,
    IReadOnlyList<RootConstraint> Constraints, RootEffectCounts Effect)
{
    private static readonly HashSet<string> PointSetReaders = new(StringComparer.Ordinal)
    {
        "PointSet", "PointSetSample", "PointSetRead", "PointSetReadAttribute", "PointSetInfo", "PointSetCurveSample", "PointSetCurveFollow", "PointSetCount", "EmitFromShape", "BurstPerEvent", "EventOfParticle"
    };

    private static readonly HashSet<string> FieldReaders = new(StringComparer.Ordinal)
    {
        "CpuParticleWorldField", "CpuParticleWorldFieldColor", "CpuParticleWorldFieldScalar", "CpuParticleWorldFieldVec3",
        "CpuParticleWorldFieldColorAt", "CpuParticleWorldFieldScalarAt", "CpuParticleWorldFieldVec3At", "CollideField"
    };

    public static RootFlow Build(GraphSnapshot root)
    {
        // Point Sets and their badges.
        var pointSets = new List<RootPointSet>();
        var constraints = new List<RootConstraint>();
        var constraintLinks = new List<(RootConstraint Constraint, string[] Topologies, string Field)>();
        var tagged = false;
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is { } attributes && ShapeCards.Expand(attributes) is var attribute)
            foreach (var output in attribute.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind))
            {
                var name = PointSetTable.EffectiveValue(output, "name").GetString()?.Trim() ?? "";
                if (name.Length == 0) continue;
                GraphNodeSnapshot? source = null;
                try { source = PointSetTable.Source(attribute, output.Id)?.Source; }
                catch (InvalidDataException) { }
                tagged |= GraphLayers.ReadTags(output).Count > 0;
                pointSets.Add(new RootPointSet(name, Origin(source), source));
                // Two cards on one set are a compile error; the tile still counts the one nearest the output.
                GraphNodeSnapshot? card = null;
                try { card = PointSetTable.Constrain(attribute, output.Id); }
                catch (InvalidDataException) { }
                if (card is null) continue;
                var constraint = new RootConstraint(card.Id, name, source?.Kind.Value == PointSetTable.ExternalPointsKind && PointSetTable.IsShared(source));
                constraints.Add(constraint);
                constraintLinks.Add((constraint, [Text(card, "stretchTopology"), Text(card, "bendTopology")], Text(card, "field")));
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

        var derivedFromTopology = (GraphSnapshot? graph) => graph?.Nodes.Any(node => WorldFieldTable.ReadsLines(node.Kind.Value) &&
            WorldFieldTable.LineSource(node) == 1) == true;
        var derivedFromPointSet = (GraphSnapshot? graph) => graph?.Nodes.Any(node => node.Kind.Value == WorldFieldTable.DerivedKind &&
            Number(node, "source") == 2) == true;

        // #193: a Constraint takes links from the ◆ topologies it names; a topology whose Source is its Point Set reads the
        // constrained points back. A Field it names pushes its points.
        (int Count, bool Links, bool Read, bool Field) Corner(bool side, HashSet<string> topologies, HashSet<string> sources, HashSet<string> fields)
        {
            var own = constraintLinks.Where(item => item.Constraint.World == side).ToArray();
            return (own.Length, own.Any(item => item.Topologies.Any(topologies.Contains)), own.Any(item => sources.Contains(item.Constraint.PointSet)),
                own.Any(item => fields.Contains(item.Field)));
        }
        var worldCorner = Corner(true, worldTopologies, worldSources, worldFields);
        var localCorner = Corner(false, localTopologies, localSources, localFields);
        var world = new RootTriangle(worldFields.Count, worldTopologies.Count,
            worldSources.Overlaps(worldFields), derivedFromTopology(worldField), worldCorner.Count, worldCorner.Links, worldCorner.Read, worldCorner.Field);
        var local = new RootTriangle(localFields.Count, localTopologies.Count,
            localSources.Overlaps(localFields), localFieldGraphs.Any(graph => derivedFromTopology(graph)),
            localCorner.Count, localCorner.Links, localCorner.Read, localCorner.Field);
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
            EffectWritesLocal: writesField && localCollect || localSources.Overlaps(producers),
            Constraints: constraints,
            Effect: new(effect.Count(node => DirectDrawSchema.IsNode(node.Kind)), effect.Count(node => TopologyLayer.IsParticleProducer(node.Kind) && !RunsOnSetting.IsOnGpu(node)),
                effect.Count(node => TopologyLayer.IsGpuParticleProducer(node.Kind) || RunsOnSetting.IsOnGpu(node)), effect.Count(node => node.Kind == GraphNodeKind.SpawnableGroup)));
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
