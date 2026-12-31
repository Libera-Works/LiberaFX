using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Gpu;

// #562, trial of step d (docs/design/cpu-gpu-parity.md): the stages of a CPU Particle as the kernels of a GPU particle.
public static partial class GpuKernelGroups
{
    /// <summary>What happens to a document before the stages of its particles are looked at: the CPU's own steps.</summary>
    internal static GraphSnapshot PrepareStages(GraphSnapshot document) =>
        EmitShapeLowering.Lower((ParticleAttributeLowering.Lower(VariableLowering.Lower(GroupExposedItems.Materialize(FixedChoiceLowering.Lower(document))))));

    private const string Own = " (custom)";

    /// <summary>The attribute of a GPU particle that keeps the custom attribute <paramref name="name"/> of a Particle card: the same name, if it is free there.</summary>
    internal static string AttributeId(string name, GpuType type) => name is "Custom0" or "Custom1" or "Custom2" ? type == GpuType.Float ? name : name + Own : ParticleAbi.IsBuiltinAttribute(name) || name is "Orientation" or "Location" or "Target" or "TargetColor" or "Home" or "SourceColor" or "InvMass" or "RestScale" or "Tension" ||
        name.StartsWith("Custom_", StringComparison.Ordinal) || name.StartsWith("Material_", StringComparison.Ordinal) || name.StartsWith("Edge_", StringComparison.Ordinal) ? name + Own : name;

    /// <summary>The attribute that <see cref="AttributeId"/> named, or null.</summary>
    internal static AttributeDeclaration? FindAttribute(GpuProgram program, string name) =>
        program.Attributes.FirstOrDefault(item => item.Id == name + Own) ?? program.Attributes.FirstOrDefault(item => item.Id == name);

    /// <summary>A Bool is the number 0 or 1, as on the CPU.</summary>
    internal static GpuType AttributeType(string type) => type == "Bool" ? GpuType.Float : Type(type) ?? throw new InvalidDataException($"A custom attribute of the type {type} does not exist on the GPU.");

    internal static GpuProgram LowerStages(GraphNodeSnapshot particle, uint seed, uint capacity) => LowerStages(particle, seed, capacity, new Dictionary<Guid, GraphConnectionSnapshot>(), out _);

    /// <param name="wires">The wires of the card's pins, by the input nodes inside its Spawn and Update.</param>
    internal static GpuProgram LowerStages(GraphNodeSnapshot particle, uint seed, uint capacity, IReadOnlyDictionary<Guid, GraphConnectionSnapshot> wires, out GpuStageInputs inputs)
    {
        var graphs = new[] { "CpuParticleSpawn", "CpuParticleUpdate" }.Select(name => Flat(particle.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == name).ChildGraph!))
            .Select((graph, index) => WithoutSignals(graph, index == 0 ? NodePlace.GpuSpawn : NodePlace.GpuUpdate)).ToArray();
        if (graphs.Any(CpuParticleCompilation.GoalReadsHome) && !CpuParticleCompilation.GoalWritesHome(graphs[0])) graphs[0] = CpuParticleCompilation.RecordGoalHome(graphs[0]);
        if (graphs.Any(CpuParticleCompilation.GoalReadsSourceColor) && !CpuParticleCompilation.GoalWritesSourceColor(graphs[0])) graphs[0] = CpuParticleCompilation.RecordGoalSourceColor(graphs[0]);
        inputs = new(wires, graphs);
        var program = new GpuProgram { Id = "stage", Capacity = capacity, Seed = seed };
        var kernels = new List<KernelGraph>();
        var attributes = new SortedDictionary<string, GpuType>(StringComparer.Ordinal);
        for (var index = 0; index < 2; index++)
        {
            var (id, stage, place) = index == 0 ? ("spawn", KernelStage.Spawn, NodePlace.GpuSpawn) : ("update", KernelStage.Update, NodePlace.GpuUpdate);
            var graph = GoalReads(CurveNodes.Expand(CpuParticleCompilation.LowerGoalNodes(CpuParticleCompilation.LowerCollideRadius(graphs[index]))));
            var sources = new Dictionary<Guid, (string, GpuType)>();
            var emitter = new List<GpuNode>();
            graph = EmitterInputs(graph, program, id + "_", sources, emitter);
            // Only what a card that writes needs.
            var ends = graph.Nodes.Where(node => node.PortCategory == GraphPortCategory.Signal || GraphNodeDefinition.ByKind[node.Kind].InputPorts?.Any(port => port.Category == GraphPortCategory.Signal) == true).Select(node => node.Id);
            graph = GraphPolymorphism.Lower(ParticleRandomLowering.Lower(Read(graph, ends), place));
            inputs.Read(graph, id + "_", sources, emitter);
            var made = GpuRenderGraph.TranslateStage(particle, graph, id, index == 0, sources);
            foreach (var (name, type) in made.Attributes)
                if (attributes.TryGetValue(name, out var before) && before != type) throw new InvalidDataException($"The attribute '{name}' has two types.");
                else attributes[name] = type;
            kernels.Add(new() { Id = id, Stage = stage, Nodes = [.. emitter, .. made.Nodes], Writes = [.. made.Writes] });
        }
        return program with
        {
            Attributes = [.. program.Attributes, .. attributes.Select(item => new AttributeDeclaration(item.Key, item.Value))], Kernels = kernels,
            Flow = [new() { Id = "f0", Kind = FlowKind.Spawn, Kernel = "spawn" }, new() { Id = "f1", Kind = FlowKind.Update, Kernel = "update" }, new() { Id = "f2", Kind = FlowKind.RenderSprite }]
        };
    }

    /// <summary>The stage without the Signals that run on the CPU only, and without what nothing else starts. The rest plays (§4).</summary>
    private static GraphSnapshot WithoutSignals(GraphSnapshot stage, NodePlace place)
    {
        var gone = stage.Nodes.Where(node => NodeAvailability.IsSignalOnly(node) && !NodeAvailability.IsUsable(GraphNodeDefinition.ByKind[node.Kind], place)).Select(node => node.Id).ToHashSet();
        if (gone.Count == 0) return stage;
        var nodes = stage.Nodes.ToDictionary(node => node.Id);
        bool IsSignal(GraphConnectionSnapshot edge) => GraphNodeDefinition.ByKind[nodes[edge.TargetNodeId].Kind] is var target &&
            (target.InputPorts?.FirstOrDefault(port => port.Id == edge.TargetPortId)?.Category ?? target.PortCategory) == GraphPortCategory.Signal;
        var started = stage.Connections.Where(IsSignal).ToLookup(edge => edge.TargetNodeId, edge => edge.SourceNodeId);
        while (stage.Nodes.FirstOrDefault(node => !gone.Contains(node.Id) && started[node.Id].Any() && started[node.Id].All(gone.Contains)) is { } next) gone.Add(next.Id);
        if (stage.Connections.FirstOrDefault(edge => gone.Contains(edge.SourceNodeId) && !gone.Contains(edge.TargetNodeId) && !IsSignal(edge)) is { } needed)
            throw new InvalidDataException($"'{nodes[needed.TargetNodeId].Name}' reads a value of '{nodes[needed.SourceNodeId].Name}', which a Signal starts. Signals run on the CPU only.");
        return stage with
        {
            Nodes = stage.Nodes.Where(node => !gone.Contains(node.Id)).ToArray(),
            Connections = stage.Connections.Where(edge => !gone.Contains(edge.SourceNodeId) && !gone.Contains(edge.TargetNodeId)).ToArray()
        };
    }

    private static GraphSnapshot Flat(GraphSnapshot stage)
    {
        var graph = GroupBoundaryLowering.Lower(RerouteLowering.Lower(stage));
        return FixedChoiceLowering.Again(graph with { Nodes = graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment).ToArray() }, new HashSet<Guid>());
    }

    // The marks of the CPU's Spring and Arrive for Target and Home are pins of the stage input.
    private static GraphSnapshot GoalReads(GraphSnapshot graph)
    {
        var marks = graph.Nodes.Where(CpuParticleCompilation.IsGoalPlaceholder).ToDictionary(node => node.Id, node => CpuParticleCompilation.GoalPorts[CpuParticleCompilation.GoalOf(node)]);
        if (marks.Count == 0) return graph;
        var definition = GraphNodeDefinition.Find(new("CpuParticleAttributesInput"))!;
        return graph with
        {
            Nodes = graph.Nodes.Select(node => marks.ContainsKey(node.Id) ? node with { Kind = definition.Kind, PortType = definition.PortType, PortCategory = definition.PortCategory, Parameters = null } : node).ToArray(),
            Connections = graph.Connections.Select(edge => marks.TryGetValue(edge.SourceNodeId, out var port) ? edge with { SourcePortId = port } : edge).ToArray()
        };
    }
}
