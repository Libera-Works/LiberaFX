using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using System.Text.Json;

namespace LiberaFx.Tests;

// #455: GPU particles that read a fluid (docs/design/fluid-fields.md), for the engines.
internal static partial class WorldFieldTests
{
    /// <summary>Where the readers of <see cref="GpuFluidFixture"/> read the fluid: in its source, off the middle.</summary>
    private static readonly double[] GridPoint = [.1, .05, 0];

    /// <summary>A Fluid 2D at the owner, and GPU particles that read it at GridPoint: one system of its own effect and one of a placed
    /// effect. Each particle stands at (3, 0, 0) + the velocity that it reads, so a particle at the origin sees by its distance what
    /// the GPU read: "Near" that of its own effect, "Far" that of the other. Everything is placed by the owner, so the two distances
    /// stay when an engine turns the owner, and only then if the fluid's velocity turns with it. <paramref name="cpu"/>: a particle
    /// "Leaf" reads the same fluid at the same place on the CPU; without it nothing on the CPU does, and no grid may be read back.</summary>
    /// <remarks><paramref name="wire"/>: "Near" reads its own fluid without a tag, through the wire from the fluid to a Composite. The fluid is
    /// a fire, whose flow goes up here, so the particles stand at (0, 3, 0) + the velocity.</remarks>
    internal static GraphSnapshot GpuFluidFixture(bool cpu, bool wire = false)
    {
        var flow = Field("WorldFieldCollectFluids", "Flow", ["Libera.Ink"]);
        flow = WithFlag(flow, excludeSelf: false);
        var at = FormattableString.Invariant($"float3({GridPoint[0]}, {GridPoint[1]}, {GridPoint[2]})");
        var rest = wire ? "float3(0, 3, 0)" : "float3(3, 0, 0)";
        GraphSnapshot Walker(string tag, string field = "Flow")
        {
            // By the wire the other answers of the fluid are read as well, or the particle does not move: a density that is the
            // influence where it is cut at 1, and the temperature of a fire.
            var answers = field == "Flow" ? "1" : $"""
                select(greaterthan(0.001, abs(clamp(worldField("Ink:density", {at}), 0, 1) - worldField("Ink:influence", {at}))), 1, 0)
                    * select(greaterthan(worldField("Ink:density", {at}), 0), 1, 0) * select(greaterthan(worldField("Ink:temperature", {at}), 0.01), 1, 0)
                """;
            var walker = GpuKi(update: $$"""
                let answers = {{answers}};
                @Position = {{rest}} + worldField("{{field}}:velocity", {{at}}) * answers;
                @Velocity = float3(0, 0, 0);
                """);
            // The tag is the system's own: that of the container would also be on the particles that look for it.
            walker = walker with { Nodes = [.. walker.Nodes.Select(node => node.Kind.Value == "GpuParticle" || GraphLayers.IsLayer(node.Kind)
                ? node with { Parameters = GraphLayers.WithTags(node.Parameters, GraphLayers.IsLayer(node.Kind) ? [] : [tag]) } : node)] };
            return WithField(walker, flow);
        }
        var graph = EffectNodePlayTests.Parent(Asset(OwnerPlaced(Walker("FarWalker.Spark")).Alike()));
        var own = OwnerPlaced(Walker("NearWalker.Spark", wire ? "Both" : "Flow"));
        Fluid(TaggedFluid2D(), "Fluid2D", out var ink);
        if (wire) ink = GpuParticleEditorService.WithState(ink, GpuParticleEditorService.ReadState(ink) with
            { Fluid2D = LiberaFx.Converter.Gpu.Fluid2DPresets.Create(LiberaFx.Converter.Gpu.Fluid2DModel.Combustion) });
        graph = graph with { Nodes = [.. graph.Nodes, .. own.Nodes, ink with { Name = "Ink" }], Connections = [.. graph.Connections, .. own.Connections] };
        foreach (var name in new[] { "Near", "Far" })
        {
            var seen = WithFlag(Field("WorldFieldCollectParticles", name + "Seen", [name + "Walker"], ("radius", 6d)), excludeSelf: false);
            graph = At(Reader(name, WithField(graph, seen), name + "Seen", ("influence", null), ("inside", null), ("distance", null), ("count", null)), name, [0, 0, 0]);
        }
        if (cpu) graph = At(Reader("Leaf", graph, "Flow", ("velocity", "x"), ("velocity", "y"), ("velocity", "z"), ("count", null)), "Leaf", GridPoint);
        graph = LiberaFx.Services.Samples.SampleOwnerWiring.Wire(Staying(graph) with { AutoDestroyWhenIdle = false }, "gpu-fluids");
        return wire ? WithLocalFields(graph, [Kind("WorldFieldProcedural", "Calm", ("strength", 0d)), Kind(WorldFieldTable.CompositeKind, "Both")],
            ("Ink", "Both", "a"), ("Calm", "Both", "b")) : graph;

        // Reader puts its first particle at (1, 0, 0), as the product of (1, 1, 1) and (1, 0, 0): here a sum.
        static GraphSnapshot At(GraphSnapshot graph, string system, double[] place)
        {
            GraphNodeSnapshot Move(GraphNodeSnapshot node) => node with
            {
                ChildGraph = node.ChildGraph is not { } child ? null : child with
                {
                    Nodes = [.. child.Nodes.Select(inner => inner.Kind.Value != "MultiplyVector3" ? Move(inner)
                        : Node("AddVector3", Parameter("b", "vector3", place.Select(value => value - 1).ToArray())) with { Id = inner.Id })]
                }
            };
            return graph with { Nodes = [.. graph.Nodes.Select(node => node.Name == system ? Move(node) : node)] };
        }
    }

    /// <summary>Adds Fields to the root's Local Field graph, with wires from the Field output of one to a pin of another.</summary>
    private static GraphSnapshot WithLocalFields(GraphSnapshot root, GraphNodeSnapshot[] nodes, params (string From, string To, string Pin)[] wires)
    {
        root = GraphLayers.EnsureLocalField(root, out var container);
        var all = (container.ChildGraph?.Nodes ?? []).Concat(nodes).ToArray();
        Guid Id(string name) => all.Single(node => node.Name == name || GraphWorkspaceViewModel.FieldName(node) == name).Id;
        var local = new GraphSnapshot(all, [.. container.ChildGraph?.Connections ?? [], .. wires.Select(wire =>
            new GraphConnectionSnapshot(Id(wire.From), Id(wire.To), wire.Pin, "field"))]);
        return root with { Nodes = [.. root.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = local } : node)] };
    }

    /// <summary>#455: a fluid is a Field of its Local Field graph, only while something reads it.</summary>
    private static void FluidRows()
    {
        Fluid(TaggedFluid2D(), "Fluid2D", out var ink);
        ink = ink with { Name = "Ink", Parameters = [.. ink.Parameters!.Where(item => item.Id != WorldFieldTable.WriteParameter)] };
        var tag = WorldFieldTable.FluidTag(ink.Id);
        GraphSnapshot Effect(string? reads, params (string, string, string)[] wires)
        {
            var graph = WithLocalFields(new GraphSnapshot([], []), [ink, Kind("WorldFieldProcedural", "Noise"), Kind(WorldFieldTable.CompositeKind, "Both")], wires);
            return reads is null ? graph : graph with { Nodes = [.. graph.Nodes, ReaderSystem("Leaf", reads)] };
        }
        (string, string, string)[] both = [("Ink", "Both", "a"), ("Noise", "Both", "b")], noise = [("Noise", "Both", "a"), ("Noise", "Both", "b")];
        static string[] Tags(GraphSnapshot graph)
        {
            using var gpu = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootGpuPrograms);
            return gpu.RootElement.GetProperty("fluidPrograms")[0].TryGetProperty("fieldGrid", out var grid)
                ? [.. grid.GetProperty("tags").EnumerateArray().Select(item => item.GetString()!)] : [];
        }
        var wired = Effect("Both", both);
        var table = WorldFieldTable.Extract(wired);
        var row = table.Fields[table.Find("Ink")];
        Require(row is { Kind: WorldFieldKind.CollectFluids, SelfOnly: true, ExcludeSelf: false, IsLocal: true, MaxSources: 1 } && row.QueryTags.SequenceEqual([tag]) &&
                table.Fields[table.Find("Both")].Composite!.First == table.Find("Ink"), "A wire from a fluid makes it a row that the Composite reads.");
        Require(Tags(wired).SequenceEqual([tag]), "The fluid makes a grid for its row: " + string.Join(", ", Tags(wired)));
        Require(Tags(Effect("Ink", noise)).SequenceEqual([tag]), "A reader by name makes a fluid a row too.");
        Require(WorldFieldTable.Extract(Effect("Both", noise)).Find("Ink") < 0 && Tags(Effect("Both", noise)).Length == 0,
            "A fluid that nobody reads has no row and makes no grid.");
        Require(WorldFieldTable.FluidsBehind(GraphLayers.LocalField(wired)!.ChildGraph!, table.Fields[table.Find("Both")].LocalId!.Value).Single().Id == ink.Id,
            "The fluid behind a Composite is found through the wires.");
        Expect(() => WorldFieldTable.Extract(WithLocalFields(wired, [Kind("WorldFieldProcedural", "Ink")])), "named 'Ink'");

        // Projects from before the setting Depth: a collected fluid was one coarse cell thick, any other was read at any distance.
        GraphNodeSnapshot Old(GraphNodeSnapshot node)
        {
            var state = LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(node);
            return LiberaFx.Services.Gpu.GpuParticleEditorService.WithState(node, state with { Fluid2D = state.Fluid2D! with { FieldDepth = null } });
        }
        static LiberaFx.Converter.Gpu.Fluid2DSettings Loaded(GraphNodeSnapshot node) =>
            LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(FluidFieldDepth.Migrate(node)).Fluid2D!;
        Fluid(TaggedFluid2D(), "Fluid2D", out var collected);
        var thick = Loaded(Old(collected));
        var coarse = GpuFluidField.FactorFor(thick.Width, thick.Height, 1) * thick.DomainWidth / thick.Width;
        Require(thick.FieldDepth is { } metres && Math.Abs(metres - coarse) < 1e-3 * coarse, $"A collected Fluid 2D keeps the thickness of one coarse cell: {thick.FieldDepth}, {coarse}");
        Require(Loaded(Old(ink)).FieldDepth == 0, "Any other Fluid 2D is read at any distance from its plane.");
        Require(Loaded(collected).FieldDepth == LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(collected).Fluid2D!.FieldDepth ||
            LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(collected).Fluid2D!.FieldDepth is null, "A Depth that is set stays.");

        // The editor connects the pins, names the fluid to readers and tells them how late it is on the CPU.
        var workspace = new GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager());
        workspace.InitializeFromSnapshot(wired);
        Require(workspace.VisibleLocalFieldNames().Contains("Ink"), "Readers are offered the fluid by its name.");
        var leaf = wired.Nodes.Single(node => node.Name == "Leaf");
        var stage = leaf.ChildGraph!.Nodes.First(node => node.ChildGraph?.Nodes.Any(item => item.Kind == GraphWorkspaceViewModel.WorldFieldReadKind) == true);
        workspace.EnterScopeGraph([leaf.Id, stage.Id]);
        var reader = workspace.Nodes.Single(node => node.BaseDefinition.Kind == GraphWorkspaceViewModel.WorldFieldReadKind);
        Require(reader.FieldReadbackSummary.Contains("64", StringComparison.Ordinal), "A CPU reader behind the wire shows the read-back: " + reader.FieldReadbackSummary);
    }

    /// <summary>The kernels and the editor cannot include the header with the sizes of the grids: they have the same numbers.</summary>
    private static void VerifyFluidGridLimits()
    {
        var core = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Core");
        var header = File.ReadAllText(Path.Combine(core, "include", "liberafx", "engine", "Fields", "LbFluidField.h"));
        (int Axis, int Cells) Limit(string name)
        {
            var match = global::System.Text.RegularExpressions.Regex.Match(header, name + @"\{(\d+), (\d+)\}");
            Require(match.Success, "LbFluidField.h has " + name + ".");
            return (int.Parse(match.Groups[1].Value), int.Parse(match.Groups[2].Value));
        }
        var (cpu, gpu) = (Limit("kLbFluidFieldCpuLimit"), Limit("kLbFluidFieldGpuLimit"));
        Require(cpu == (GpuFluidField.MaxAxisCells, GpuFluidField.MaxCells), "The editor has the CPU grid's size of LbFluidField.h.");
        foreach (var name in new[] { "Fluid2D", "Fluid3D" })
        {
            var shader = File.ReadAllText(Path.Combine(core, "Shared", "Shaders", name, name + ".lsl"));
            Require(shader.Contains($"Reduce(id, {cpu.Axis}, {cpu.Cells});") && shader.Contains($"Reduce(id, {gpu.Axis}, {gpu.Cells});"),
                name + ".lsl has the grid sizes of LbFluidField.h.");
        }
    }

    /// <summary>gpu-fluid.txt: name, file, the systems Near and Far, the two GPU systems, and Leaf when it has one.</summary>
    private static void WriteGpuFluids(string directory)
    {
        var lines = new List<string>();
        foreach (var (name, cpu, wire) in new[] { ("gpu-only", false, false), ("with-cpu", true, false), ("by-wire", false, true) })
        {
            var graph = GpuFluidFixture(cpu, wire);
            File.WriteAllBytes(Path.Combine(directory, $"gpu-fluid-{name}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
            Guid Id(string system) => graph.Nodes.Single(node => node.Name == system).Id;
            var ids = new List<Guid> { Id("Near"), Id("Far"), graph.Nodes.Single(node => node.Kind.Value == "GpuParticle").Id, PlacedGpuSystems(graph).Single() };
            if (cpu) ids.Add(Id("Leaf"));
            lines.Add($"{name} gpu-fluid-{name}.lfxp " + string.Join(' ', ids.Select(id => id.ToString("D"))));
        }
        File.WriteAllLines(Path.Combine(directory, "gpu-fluid.txt"), lines);
    }
}
