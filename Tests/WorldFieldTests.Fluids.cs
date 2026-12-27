using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// Fluid Field (docs/design/field-kinds.md §7.1): Collect Libera Fluids, the coarse grid each tagged
// Fluid 2D / 3D delivers, and what particles read from a grid the engine hands to the native host.
internal static partial class WorldFieldTests
{
    private static void FluidFields()
    {
        var definition = Definition("WorldFieldCollectFluids");
        Require(definition.Layers.SequenceEqual(["field"]) && definition.OutputPorts!.Single().PortType == "Field" &&
            definition.Parameters.All(item => item.DisplayNameKey is not null) && WorldFieldTable.IsFieldKind(definition.Kind.Value),
            "Collect Libera Fluids lives in the Field Graph with a Field output.");
        Require(Definition("Fluid2D").Parameters.Any(item => item.Id == WorldFieldTable.WriteParameter) &&
            Definition("Fluid3D").Parameters.Any(item => item.Id == WorldFieldTable.WriteParameter), "Fluid 2D and 3D can write to World Fields.");
        var row = WorldFieldTable.Extract(WithField(new GraphSnapshot([], []), Field("WorldFieldCollectFluids", "Wind", ["Libera.Smoke"]))).Fields.Single();
        Require(row.Kind == WorldFieldKind.CollectFluids && row.MaxSources == 4 && row.ExcludeSelf, "Collect Libera Fluids takes up to 4 fluids, not its own.");
        Expect(() => WorldFieldTable.Extract(WithField(new GraphSnapshot([], []), Field("WorldFieldCollectFluids", "Wind", ["Libera.Smoke"], ("maxSources", 9d)))),
            "Max fluids must be 1 to 8");
        Expect(() => WorldFieldTable.Extract(WithField(new GraphSnapshot([], []), Field("WorldFieldCollectFluids", "Wind", []))), "choose at least one tag");

        // The coarse grid: every axis at most 64 cells and at most 32768 cells (LbFluidField.h).
        Require(GpuFluidField.FactorFor(64, 64, 64) == 2 && GpuFluidField.FactorFor(128, 128, 1) == 2 && GpuFluidField.FactorFor(32, 32, 32) == 1 &&
            GpuFluidField.FactorFor(1024, 1024, 1) == 16 && GpuFluidField.FactorFor(256, 256, 256) == 8 && GpuFluidField.FactorFor(100, 30, 1) == 2,
            "The coarse factor keeps the grid within 64 cells an axis and 32768 cells.");
        VerifyFluidGridLimits();
        FluidRows();
        var carry = SpawnableGroupPackage.Compile(ParticleSamples.Create("FieldFluidCarry"));
        using (var gpu = JsonDocument.Parse(carry.RootGpuPrograms))
        {
            var grid = gpu.RootElement.GetProperty("fluid3DPrograms")[0].GetProperty("fieldGrid");
            Require(grid.GetProperty("tags")[0].GetString() == "Libera.Smoke" && grid.GetProperty("factor").GetInt32() == 2 &&
                grid.GetProperty("dims").EnumerateArray().Select(item => item.GetInt32()).SequenceEqual([24, 48, 24]),
                "A tagged Fluid 3D delivers its coarse grid, half as fine as its 48 × 96 × 48 cells.");
        }
        Require(WorldFieldTable.Extract(ParticleSamples.Create("FieldFluidCarry")).Fields.Single().Kind == WorldFieldKind.CollectFluids,
            "FieldFluidCarry reads its smoke through Collect Libera Fluids.");
        using (var gpu = JsonDocument.Parse(SpawnableGroupPackage.Compile(TaggedFluid2D()).RootGpuPrograms))
        {
            var grid = gpu.RootElement.GetProperty("fluidPrograms")[0].GetProperty("fieldGrid");
            Require(grid.GetProperty("tags")[0].GetString() == "Libera.Ink" &&
                grid.GetProperty("dims").EnumerateArray().Select(item => item.GetInt32()).SequenceEqual([64, 64, 1]),
                "A tagged Fluid 2D delivers its 64 × 64 coarse grid.");
        }

        using (var gpu = JsonDocument.Parse(SpawnableGroupPackage.Compile(FluidFieldFixture()).RootGpuPrograms))
            Require(gpu.RootElement.GetProperty("fluidPrograms")[0].TryGetProperty("fieldGrid", out _) &&
                gpu.RootElement.GetProperty("fluid3DPrograms")[0].GetProperty("fieldGrid").GetProperty("factor").GetInt32() == 1,
                "The engine fixture delivers both fluids' grids.");
        foreach (var (cpu, wire) in new[] { (false, false), (true, false), (false, true) })
            Require(SpawnableGroupPackage.Compile(GpuFluidFixture(cpu, wire)).RootGpuPrograms.Length != 0, "The fixture of the GPU readers compiles.");
        using (var gpu = JsonDocument.Parse(SpawnableGroupPackage.Compile(GpuFluidFixture(cpu: false, pushed: true)).RootGpuPrograms))
            Require(gpu.RootElement.GetProperty("fluidPrograms")[0] is var ink && ink.TryGetProperty("pushedBy", out _) && ink.GetProperty("stepOrder").GetInt32() == 1,
                "In the engine fixture a Fluid 3D pushes a Fluid 2D, which steps after it.");
        // The editor badge of Collect Libera Fluids: this effect's matching fluids and their bytes a frame.
        {
            var fixture = FluidFieldFixture();
            var flow = fixture.Nodes.Single(node => GraphLayers.IsLayer(node.Kind)).ChildGraph!.Nodes.Single(node => node.Kind.Value == "WorldFieldCollectFluids");
            var sources = GpuFieldReadback.Sources(fixture, flow);
            var bytes = sources.Sum(GpuFluidField.TransferBytesOf);
            Require(sources.Count == 2 && bytes == 32 * 32 * 32 * 16 + 64 * 64 * 16,
                $"The Collect Libera Fluids badge counts both fluids and their grids ({sources.Count}, {bytes} bytes).");
        }

        // Native: a 4 m × 1 m × 1 m grid of two cells (velocity x 1 then 3, density 0.5 then 2) whose cell centres
        // are at x = 1 and 3. The Leaf at x = 1 reads the first cell, the one at x = 2 halfway between the two.
        static bool Close(double value, double expected) => Math.Abs(value - expected) <= 1e-4;
        var wind = Field("WorldFieldCollectFluids", "Wind", ["Libera.Smoke"], ("strength", 2d));
        wind = wind with { Parameters = [.. wind.Parameters!, Parameter("excludeSelf", "bool", false)] };
        var reader = Reader("Leaf", WithField(new GraphSnapshot([], []), wind), "Wind", ("velocity", "x"), ("force", "x"), ("influence", null), ("count", null));
        var (one, two) = Leaves(reader, 3, prepare: (library, host) =>
        {
            var set = Marshal.GetDelegateForFunctionPointer<SetFluidSource>(NativeLibrary.GetExport(library, "libera_spawnable_host_set_fluid_field_source"));
            double[] identity = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
            Check(set(host, 7, ["Libera.Smoke"], 1, identity, [0, -.5, -.5], [4, 1, 1], [2, 1, 1], [1, 0, 0, FluidCell(.5f), 3, 0, 0, FluidCell(2)]));
        });
        Require(Close(one[0], 1) && Close(one[1], 2) && Close(one[2], .5) && one[3] == 1 && Close(two[0], 2) && Close(two[2], 1),
            $"Particles read a fluid's grid: {string.Join(", ", one)} / {string.Join(", ", two)}");
        var (none, _) = Leaves(reader, 3);
        Require(none[0] == 0 && none[3] == 0, "Without a fluid the Field is empty.");
    }

    // The fourth number of a fluid's coarse cell: density and temperature (liberafx::gpu::packFluidCell), here without temperature.
    private static float FluidCell(float density) =>
        BitConverter.UInt32BitsToSingle(0x40000000u | ((BitConverter.SingleToUInt32Bits(density) - 0x38000000u) >> 13 << 15));

    // The engine fixture: Leaf reads Flow, which collects a Fluid 2D (Libera.Ink) and a Fluid 3D (Libera.Smoke).
    internal static GraphSnapshot FluidFieldFixture()
    {
        var flow = Field("WorldFieldCollectFluids", "Flow", ["Libera.Ink", "Libera.Smoke"]);
        flow = flow with { Parameters = [.. flow.Parameters!, Parameter("excludeSelf", "bool", false)] };
        var graph = Staying(Reader("Leaf", WithField(new GraphSnapshot([], []), flow), "Flow", ("velocity", "x"), ("velocity", "y"), ("influence", null), ("count", null)));
        Fluid(TaggedFluid2D(), "Fluid2D", out var ink);
        var smoke = Node("Fluid3D") with
        {
            Name = "Smoke",
            Parameters = GraphLayers.WithTags([
                new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(
                    new GpuEditorState { Fluid3D = Fluid3DPresets.Create(Fluid3DModel.Smoke) with { Width = 32, Height = 32, Depth = 32 } },
                    GpuParticleEditorService.Json)),
                Parameter(WorldFieldTable.WriteParameter, "bool", true)], ["Libera.Smoke"])
        };
        return OwnerPlaced(LiberaFx.Services.Samples.SampleOwnerWiring.MoveProviders(
            graph with { Nodes = [.. graph.Nodes, ink with { Name = "Ink" }, smoke], AutoDestroyWhenIdle = false }));
    }

    // #574 fluid-placed.lfxp: a Fluid 2D at (5, 0, 0) and a Fluid 3D at (-5, 0, 0), both off on Low. "Flat" and "Volume" read Inside in them,
    // "Origin" where they would be without their Draw Matrix. A fluid that has not flowed yet is a Field source as well.
    private static GraphSnapshot StandingFluids()
    {
        var fluids = GraphLayers.LocalField(FluidFieldFixture())!.ChildGraph!.Nodes;
        var (ink, smoke) = (fluids.Single(node => node.Kind.Value == "Fluid2D"), fluids.Single(node => node.Kind.Value == "Fluid3D"));
        var flow = WithFlag(Field("WorldFieldCollectFluids", "Flow", ["Libera.Ink", "Libera.Smoke"]), excludeSelf: false);
        var graph = WithField(new GraphSnapshot([], []), flow);
        // The flat one has its middle at its place and is 1/64 m thick, the other has a corner there: this is in both.
        foreach (var (name, x) in new[] { ("Flat", 5d), ("Volume", -5d), ("Origin", 0d) })
            graph = At(Reader(name, graph, "Flow", ("influence", null), ("count", null), ("velocity", "x"), ("inside", null)), name, [x + .25, .25, .004]);
        var (right, left) = (Node("Transform", Parameter("position", "vector3", new[] { 5d, 0, 0 })), Node("Transform", Parameter("position", "vector3", new[] { -5d, 0, 0 })));
        graph = WithLocalFields(Staying(graph), [ink, smoke, right, left]);
        graph = graph with
        {
            AutoDestroyWhenIdle = false,
            Nodes = [.. graph.Nodes.Select(node => node.ChildGraph is { } local && local.Nodes.Any(inner => inner.Id == ink.Id)
                ? node with { ChildGraph = local with { Connections = [.. local.Connections, new(right.Id, ink.Id, "drawMatrix", "value"), new(left.Id, smoke.Id, "drawMatrix", "value")] } }
                : node)]
        };
        graph = RibbonTestGraphs.Direct(graph);
        foreach (var fluid in new[] { ink.Id, smoke.Id }) graph = DrawLevelsEdits.SetTierOn(graph, fluid, 0, false);
        return graph;
    }

    // #590 fluid-growing.lfxp: a lit Fluid 3D that has the size of its owner, by an Owner Matrix (a Local Field graph has no other value that
    // changes). The tests scale the owner from 0 to 1, to 0 and to 1 again. "Leaf" does not follow the owner; it reads Inside in the fluid.
    private static GraphSnapshot GrowingFluid()
    {
        var smoke = GraphLayers.LocalField(FluidFieldFixture())!.ChildGraph!.Nodes.Single(node => node.Kind.Value == "Fluid3D");
        var state = GpuParticleEditorService.ReadState(smoke);
        smoke = GpuParticleEditorService.WithState(smoke, state with { Fluid3D = Fluid3DPresets.Create(Fluid3DModel.Smoke, 16) with { Light = new() { Source = Fluid3DLightSource.Scene } } });
        var flow = WithFlag(Field("WorldFieldCollectFluids", "Flow", ["Libera.Smoke"]), excludeSelf: false);
        var graph = At(Reader("Leaf", WithField(new GraphSnapshot([], []), flow), "Flow", ("influence", null), ("count", null), ("velocity", "x"), ("inside", null)),
            "Leaf", [.25, .25, .25]);
        var owner = Node("OwnerMatrix");
        graph = WithLocalFields(Staying(graph), [smoke, owner]);
        return RibbonTestGraphs.Direct(graph with
        {
            AutoDestroyWhenIdle = false,
            Nodes = [.. graph.Nodes.Select(node => node.ChildGraph is { } local && local.Nodes.Any(inner => inner.Id == smoke.Id)
                ? node with { ChildGraph = local with { Connections = [.. local.Connections, new(owner.Id, smoke.Id, "drawMatrix", "value")] } } : node)]
        });
    }

    // #391 (Libera.Runtime.FluidOffAndOn): fluids that the CPU reads and that are off on Low. fluid-stop-grid.lfxp: both fluids of the fixture
    // above; fluid-stop-points.lfxp: a Fluid 3D whose dense cells World Fields collect.
    private static void WriteStoppingFluids(string directory)
    {
        // fluid-late.lfxp: a group with both fluids is born 0.108 s after On Start, between two frames.
        var start = Node("OnStart");
        var delay = Node("Delay", Parameter("seconds", "float", .108));
        var late = Node("SpawnableGroup") with
        {
            Name = "Late",
            ChildGraph = new GraphSnapshot([Node("LifeTime", Parameter("seconds", "float", 60d)),
                LocalFieldTestGraphs.Container(GpuParticleEditorService.WithState(Node("Fluid2D"), new GpuEditorState { Fluid2D = new Fluid2DSettings { Width = 16, Height = 16 } }),
                GpuParticleEditorService.WithState(Node("Fluid3D"), new GpuEditorState { Fluid3D = Fluid3DPresets.Create(Fluid3DModel.Smoke, 16) }))], [])
        };
        File.WriteAllBytes(Path.Combine(directory, "fluid-late.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(
            new GraphSnapshot([start, delay, late], [new(start.Id, delay.Id, "signal", "then"), new(delay.Id, late.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false }))));
        var growing = GrowingFluid();
        File.WriteAllBytes(Path.Combine(directory, "fluid-growing.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(growing)));
        File.WriteAllText(Path.Combine(directory, "fluid-growing.txt"), growing.Nodes.Single(node => node.Name == "Leaf").Id.ToString("D"));
        var placed = StandingFluids();
        File.WriteAllBytes(Path.Combine(directory, "fluid-placed.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(placed)));
        File.WriteAllText(Path.Combine(directory, "fluid-placed.txt"),
            string.Join(' ', new[] { "Flat", "Volume", "Origin" }.Select(name => placed.Nodes.Single(node => node.Name == name).Id.ToString("D"))));
        foreach (var (name, source) in new[] { ("grid", RibbonTestGraphs.Direct(FluidFieldFixture())), ("points", ParticleSamples.Create("Fluid3DWorldField")) })
        {
            var graph = source;
            foreach (var row in DrawLevelsTree.Walk(DrawLevelsTree.Build(graph)).Where(place => place.Row.Kind == DrawLevelsRowKind.Fluid).Select(place => place.Row.Node.Id).ToArray())
                graph = DrawLevelsEdits.SetTierOn(graph, row, 0, false);
            File.WriteAllBytes(Path.Combine(directory, $"fluid-stop-{name}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        }
        // #549 particles-stop-points.lfxp: four GPU particles, born once and set to Stop and off on Low; the Crystal beside them counts itself
        // and their one point. When they are on again none is born, so a second one then is old. The .txt has the Crystal's id.
        var particles = GpuKi();
        var crystal = Staying(Crystal()).Nodes.Single(node => node.Name == "Crystal");
        var both = OwnerPlaced(WithField(particles with { Nodes = [.. particles.Nodes, crystal], AutoDestroyWhenIdle = false },
            WithFlag(Field("WorldFieldCollectParticles", "Ki", ["Ki"], ("radius", 4.5d)), excludeSelf: false)));
        WriteStoppingParticles(directory, "points", both, crystal.Id);
        // particles-stop-grid.lfxp: the same for a Particle Field, which the CPU's ReadDensity reads (its influence is above zero while the three
        // GPU particles are on).
        var density = Fields([Kind(WorldFieldTable.GatherKind, "Density", ("system", "Sparks"), ("channel", 0d), ("extent", new[] { 4d, 4, 4 }), ("cell", 1d),
            ("fullDensity", 2d))]);
        density = Reader("ReadDensity", density, "Density", ("force", "x"), ("force", "y"), ("force", "z"), ("influence", null));
        density = OwnerPlaced(Staying(density with { Nodes = [.. density.Nodes, GatherSparks()], AutoDestroyWhenIdle = false }));
        WriteStoppingParticles(directory, "grid", density, density.Nodes.Single(node => node.Name == "ReadDensity").Id);
        // particles-stop-sets.lfxp: the same for Point Sets. The 16 particles of the GPU's Swarm are the points of one set, their chain the lines of
        // another and the event that each fires in every step a third. The CPU's ReadSets and the GPU's WatchSets (its only particle) have the three
        // numbers of points as red, green and blue.
        var sets = ParticleSamples.GpuPointSetSources();
        var echo = sets.Nodes.Single(node => node.Name == "Echo").Id;
        const string fired = "Swarm events";
        var events = Node(PointSetTable.EventsKind, Parameter("system", "string", ParticleSamples.GpuPointSetSwarm), Parameter("events", "string", "emitted"));
        var eventsOut = Node(PointSetTable.OutputKind, Parameter("name", "string", fired));
        var readSets = System("ReadSets", (_, _, _, _) => { }, (_, output, nodes, edges) =>
        {
            var points = Node("PointSetInfo", Parameter("pointSet", "string", ParticleSamples.GpuPointSetPoints));
            var lines = Node("PointSetInfo", Parameter("pointSet", "string", ParticleSamples.GpuPointSetLines));
            var emitted = Node("PointSetInfo", Parameter("pointSet", "string", fired));
            var rgba = Node("ComposeVector4");
            var color = Node("Vector4ToColor");
            nodes.AddRange([points, lines, emitted, rgba, color]);
            edges.AddRange([new(points.Id, rgba.Id, "r", "pointCount"), new(lines.Id, rgba.Id, "g", "pointCount"),
                new(emitted.Id, rgba.Id, "b", "pointCount"), new(rgba.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);
        });
        sets = Staying(sets with
        {
            Nodes = [.. sets.Nodes.Where(node => node.Name != "Echo").Select(node => node.Name switch
            {
                ParticleSamples.GpuPointSetCopy => WithUpdate(node, 1, $$"""
                    @Color = float4(pointSetCount("{{ParticleSamples.GpuPointSetPoints}}:points"), pointSetCount("{{ParticleSamples.GpuPointSetLines}}:points"),
                        pointSetCount("{{fired}}:points"), 1);
                    @Velocity = float3(0, 0, 0);
                    """) with { Name = "WatchSets" },
                ParticleSamples.GpuPointSetSwarm => WithUpdate(node, 16, "let fired = emitEvent(1); @Velocity = float3(0, 0, 0);"),
                "Attribute Graph" => node with
                {
                    ChildGraph = node.ChildGraph! with
                    {
                        Nodes = [.. node.ChildGraph.Nodes, events, eventsOut],
                        Connections = [.. node.ChildGraph.Connections, new(events.Id, eventsOut.Id, "model", "points")]
                    }
                },
                _ => node
            }), readSets],
            Connections = [.. sets.Connections.Where(edge => edge.SourceNodeId != echo && edge.TargetNodeId != echo)], AutoDestroyWhenIdle = false
        });
        WriteStoppingParticles(directory, "sets", sets, readSets.Id, ParticleSamples.GpuPointSetSwarm);
    }

    // A GPU Particle with another Update and as many particles.
    private static GraphNodeSnapshot WithUpdate(GraphNodeSnapshot system, int particles, string update)
    {
        var state = GpuParticleEditorService.ReadState(system);
        state = state with
        {
            Program = state.Program with
            {
                Capacity = particles == 1 ? 1u : state.Program.Capacity, InitialBurst = (uint)particles,
                Kernels = [state.Program.Kernels[0], GpuDsl.Compile(update, "update", KernelStage.Update)]
            }
        };
        return system with
        {
            ChildGraph = new GraphSnapshot([ParticleEmission.Create(system.Id, 0, particles)], []),
            Parameters = [.. system.Parameters!.Where(item => item.Id != GpuParticleEditorService.ParameterId),
                new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]
        };
    }

    // The effect with its GPU Particle set to Stop and off on Low, and the id of the CPU system that a test reads.
    private static void WriteStoppingParticles(string directory, string name, GraphSnapshot graph, Guid reader, string? system = null)
    {
        // Only what draws has a row in Quality Profiles: the renderer card that a new GPU Particle has.
        graph = RibbonTestGraphs.Direct(graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Kind.Value != "GpuParticle" ? node
                : node with { ChildGraph = GpuRenderGraph.Synchronize(node.ChildGraph, GpuParticleEditorService.ReadState(node), node.Id) })]
        });
        var gpu = DrawLevelsTree.Walk(DrawLevelsTree.Build(graph)).Select(place => place.Row.Node).First(node => node.Kind.Value == "GpuParticle" && (system is null || node.Name == system));
        graph = DrawLevelsEdits.SetTierOn(DrawLevelsEdits.SetStop(graph, gpu.Id, true), gpu.Id, 0, false);
        File.WriteAllBytes(Path.Combine(directory, $"particles-stop-{name}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllText(Path.Combine(directory, $"particles-stop-{name}.txt"), $"{reader:D}");
    }

    private static void Fluid(GraphSnapshot graph, string kind, out GraphNodeSnapshot node) =>
        node = LocalFieldTestGraphs.LocalGraph(graph)!.Nodes.Single(item => item.Kind.Value == kind);

    private static GraphSnapshot TaggedFluid2D()
    {
        var fluid = Node("Fluid2D") with
        {
            Parameters = GraphLayers.WithTags([
                new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(
                    new GpuEditorState { Fluid2D = new Fluid2DSettings() }, GpuParticleEditorService.Json)),
                Parameter(WorldFieldTable.WriteParameter, "bool", true)], ["Libera.Ink"])
        };
        return GraphLayers.Ensure(new GraphSnapshot([LocalFieldTestGraphs.Container(fluid)], []), GraphLayer.Field, out _);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetFluidSource(ulong host, uint source,
        [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string[] tags, uint tagCount, double[] domainToEffect,
        double[] boxMin, double[] boxSize, uint[] dims, float[] cells);
}
