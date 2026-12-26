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

    internal static GpuProgram LowerStages(GraphNodeSnapshot particle, uint seed, uint capacity)
    {
        var graphs = new[] { "CpuParticleSpawn", "CpuParticleUpdate" }.Select(name => Flat(particle.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == name).ChildGraph!)).ToArray();
        if (graphs.Any(CpuParticleCompilation.GoalReadsHome) && !CpuParticleCompilation.GoalWritesHome(graphs[0])) graphs[0] = CpuParticleCompilation.RecordGoalHome(graphs[0]);
        if (graphs.Any(CpuParticleCompilation.GoalReadsSourceColor) && !CpuParticleCompilation.GoalWritesSourceColor(graphs[0])) graphs[0] = CpuParticleCompilation.RecordGoalSourceColor(graphs[0]);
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
            var made = GpuRenderGraph.TranslateStage(particle, graph, id, index == 0, sources);
            foreach (var (name, type) in made.Attributes)
                if (attributes.TryGetValue(name, out var before) && before != type) throw new InvalidDataException($"The attribute '{name}' has two types.");
                else attributes[name] = type;
            kernels.Add(new() { Id = id, Stage = stage, Nodes = [.. emitter, .. made.Nodes], Writes = [.. made.Writes] });
        }
        return program with
        {
            Attributes = [.. program.Attributes, new(Born, GpuType.Float), .. attributes.Select(item => new AttributeDeclaration(item.Key, item.Value))], Kernels = [BornNow(kernels[0]), AtBirth(kernels[1])],
            Flow = [new() { Id = "f0", Kind = FlowKind.Spawn, Kernel = "spawn" }, new() { Id = "f1", Kind = FlowKind.Update, Kernel = "update" }, new() { Id = "f2", Kind = FlowKind.RenderSprite }]
        };
    }

    private const string Born = "__born";

    private static KernelGraph BornNow(KernelGraph spawn) => spawn with
    {
        Nodes = [.. spawn.Nodes, new() { Id = "born_one", Op = GpuOp.Constant, Type = GpuType.Float, Value = [1] }], Writes = [.. spawn.Writes, new("born_write", Born, "born_one")]
    };

    // A CPU particle's first Update, in the step of its birth, has a time step of 0; a GPU particle's has the whole step. The kernel takes it back.
    private static KernelGraph AtBirth(KernelGraph update)
    {
        var nodes = new List<GpuNode>();
        string Add(string id, GpuOp op, GpuType type, params string[] inputs) { nodes.Add(new() { Id = "born_" + id, Op = op, Type = type, Inputs = [.. inputs] }); return "born_" + id; }
        nodes.Add(new() { Id = "born_flag", Op = GpuOp.ReadAttribute, Type = GpuType.Float, Attribute = Born });
        nodes.Add(new() { Id = "born_step", Op = GpuOp.ReadUniform, Type = GpuType.Float, Uniform = "deltaTime" });
        nodes.Add(new() { Id = "born_aged", Op = GpuOp.ReadAttribute, Type = GpuType.Float, Attribute = "Age" });
        nodes.Add(new() { Id = "born_none", Op = GpuOp.Constant, Type = GpuType.Float, Value = [0] });
        var first = Add("first", GpuOp.GreaterThan, GpuType.Bool, "born_flag", "born_none");
        var delta = Add("delta", GpuOp.Select, GpuType.Float, first, "born_none", "born_step");
        var age = Add("age", GpuOp.Add, GpuType.Float, "born_aged", delta); // a kernel that writes Age counts it itself
        var instead = update.Nodes.Where(node => node is { Op: GpuOp.ReadUniform, Uniform: "deltaTime" } or { Op: GpuOp.ReadAttribute, Attribute: "Age" })
            .ToDictionary(node => node.Id, node => node.Uniform is null ? age : delta, StringComparer.Ordinal);
        string To(string id) => instead.GetValueOrDefault(id, id);
        nodes.AddRange(update.Nodes.Where(node => !instead.ContainsKey(node.Id)).Select(node => node with { Inputs = [.. node.Inputs.Select(To)] }));
        var writes = update.Writes.Select(write => write with { Value = To(write.Value) }).ToList();
        if (writes.All(write => write.Attribute != "Age")) writes.Add(new("born_age_write", "Age", age));
        writes.Add(new("born_write", Born, "born_none"));
        return update with { Nodes = nodes, Writes = writes };
    }

    private static GraphSnapshot Flat(GraphSnapshot stage)
    {
        var graph = PackNodeLowering.Lower(GroupBoundaryLowering.Lower(RerouteLowering.Lower(stage)));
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
