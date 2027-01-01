using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>#346, #347: which way a particle faces is decided in its Render Graph alone; the bundled orientations are groups beside the author's own.</summary>
internal static partial class RenderGraphOrientationTests
{
    private static readonly double[] Position = [1, 2, -3];
    private static readonly double[][] Velocities = [[0, 0, 0], [3, -4, 1.5], [0, 12, 0], [.2, 0, 0]];

    // The outputs of a Render Graph by name, calculated by Core: a particle of 2 x 3 seen from (4, 5, 9) along Z.
    private static Dictionary<string, double[]> Calculate(GraphNodeSnapshot renderer, double[] velocity, double rotation)
    {
        var compiled = RenderGraphCompilation.Compile(renderer with { ChildGraph = GroupExposedItems.Materialize(renderer.ChildGraph!) });
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            Require(Export<ValueLogicTests.GraphCreate>("libera_render_graph_create")(compiled.Binary, (ulong)compiled.Binary.Length, out var graph) == 0, "The Render Graph loads.");
            try
            {
                Require(Export<GraphView>("libera_render_graph_set_view")(graph, [1, 0, 0, 4, 0, 1, 0, 5, 0, 0, 1, 9, 0, 0, 0, 1], [0, Math.PI / 2, 1, .1]) == 0, "The view is taken.");
                // position, velocity, color, size, age, life, id, rotation, orientation
                double[] values = [.. Position, .. velocity, 1, 1, 1, 1, 2, 3, .5, 1, 0, rotation, 0, 0, 0, 1];
                var (particle, output) = (new byte[192], new double[compiled.Stride]);
                Buffer.BlockCopy(values, 0, particle, 0, values.Length * sizeof(double));
                Require(Export<ValueLogicTests.GraphEvaluate>("libera_render_graph_evaluate")(graph, particle, 1, IntPtr.Zero, 0, output) == 0, "The Render Graph runs.");
                return compiled.Outputs.ToDictionary(item => item.Id, item => output[item.Offset..(item.Offset + item.Width)]);
            }
            finally { Export<ValueLogicTests.GraphDestroy>("libera_render_graph_destroy")(graph); }
        }
        finally { NativeLibrary.Free(library); }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphView(IntPtr graph, double[] cameraToWorld, double[] projection);

    // A new Render Graph with a bundled group, its outputs wired to the pins of the same name.
    private static GraphSnapshot With(string typeName, Guid module, params (string, object)[] settings) =>
        Wired(RenderGraphSchema.CreateDefault(Definition(typeName).Kind), StandardModuleInstance.Create(module, Guid.NewGuid(), null, 0, 0, settings));

    private static GraphSnapshot Wired(GraphSnapshot graph, StandardModuleInstance placed)
    {
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var pins = placed.Node.ChildGraph!.Nodes.Where(node => GroupBoundarySchema.IsOutput(node.Kind)).ToDictionary(node => Pin(node.Name), node => placed.Out(node.Name));
        return graph with
        {
            Nodes = [.. graph.Nodes, placed.Node],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || !pins.ContainsKey(edge.TargetPortId!)),
                .. pins.Select(pin => new GraphConnectionSnapshot(placed.Node.Id, output.Id, pin.Key, pin.Value))]
        };
    }

    private static string? Out(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)?.OutputPorts?.FirstOrDefault()?.Id;

    private static string Pin(string name) => char.ToLowerInvariant(name[0]) + name[1..].Replace(" ", "", StringComparison.Ordinal);

    private static void Same(double[] value, double[] wanted, string what) =>
        Require(value.Zip(wanted).All(pair => Math.Abs(pair.First - pair.Second) < 1e-5), $"{what}: ({string.Join(", ", value)}), not ({string.Join(", ", wanted)}).");

    private static void VerifyGroups()
    {
        const string cpu = "CpuParticleSpriteDraw", model = "CpuParticleModelDraw";
        foreach (var velocity in Velocities)
            foreach (var rotation in new[] { 0, .7 })
            {
                // The same picture as the plain nodes that the samples have, which are those of the preset there was.
                var wanted = Calculate(Renderer(cpu, ParticleSamples.AlongVelocity(Definition(cpu).Kind, .4)), velocity, rotation);
                var middle = Calculate(Renderer(cpu, With(cpu, CpuParticleModuleLibrary.StretchBySpeedId, ("Length per m/s", .4))), velocity, rotation);
                foreach (var pin in new[] { "right", "up", "size", "position", "color" }) Same(middle[pin], wanted[pin], $"Stretch by Speed, {pin}");
                var front = Calculate(Renderer(cpu, With(cpu, CpuParticleModuleLibrary.StretchBySpeedId, ("Length per m/s", .4), ("Front End", 1d))), velocity, rotation);
                foreach (var pin in new[] { "right", "up", "size" }) Same(front[pin], wanted[pin], $"Stretch by Speed with its front end there, {pin}");
                Same([.. front["position"].Zip(front["up"], (at, up) => at + up * front["size"][1] / 2)], Position, "The front end is at the particle");

                var flat = Calculate(Renderer(cpu, With(cpu, CpuParticleModuleLibrary.FlatOnGroundId)), velocity, rotation);
                var (cos, sin) = (Math.Cos(rotation), Math.Sin(rotation));
                Same([flat["right"][1], flat["up"][1]], [0, 0], "Flat on Ground is level");
                Same([flat["right"][0], Math.Abs(flat["right"][2]), flat["up"][2], Math.Abs(flat["up"][0])], [cos, sin, cos, sin], "Flat on Ground turns with Rotation");
                Same(flat["position"], Position, "Flat on Ground stays at the particle");

                double[] target = [4, 3, 0];
                var looks = Calculate(Renderer(model, With(model, CpuParticleModuleLibrary.ModelLookAtId, ("Target", target))), velocity, rotation);
                var way = target.Zip(Position, (a, b) => a - b).ToArray();
                var far = Math.Sqrt(way.Sum(lane => lane * lane));
                Same(looks["zAxis"], [.. way.Select(lane => lane / far)], "The Z of the model points at the target");
                Require(looks["yAxis"][1] > 0 && Math.Abs(looks["xAxis"][1]) < 1e-5, "The model stays upright.");
            }
        foreach (var (typeName, module) in new[] { ("GpuParticleSpriteRenderer", CpuParticleModuleLibrary.StretchBySpeedId), ("GpuParticleSpriteRenderer", CpuParticleModuleLibrary.FlatOnGroundId),
                     ("GpuParticleModelRenderer", CpuParticleModuleLibrary.ModelLookAtId) })
            GpuRenderGraph.Compile(Renderer(typeName, With(typeName, module)), new GpuEditorState());

        // Own nodes before and behind it stay in the calculation: the size times 3 before it, times 2 behind it, and a place 1 m higher.
        var placed = StandardModuleInstance.Create(CpuParticleModuleLibrary.StretchBySpeedId, Guid.NewGuid(), null, 0, 0, ("Length per m/s", .4));
        foreach (var typeName in new[] { cpu, "GpuParticleSpriteRenderer" })
        {
            var graph = Wired(RenderGraphSchema.CreateDefault(Definition(typeName).Kind), placed);
            var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
            var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
            GraphNodeSnapshot Own(string kind, string type, double[] value) => Node(kind) with { Parameters = [new("b", type, JsonSerializer.SerializeToElement(value))] };
            var (before, behind, higher) = (Own("MultiplyVector2", "vector2", [3, 3]), Own("MultiplyVector2", "vector2", [2, 2]), Own("AddVector3", "vector3", [0, 1, 0]));
            graph = graph with
            {
                Nodes = [.. graph.Nodes, before, behind, higher],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"),
                    new(particle.Id, before.Id, "a", "size"), new(before.Id, placed.Node.Id, placed.In("Size"), Out(before)), new(placed.Node.Id, behind.Id, "a", placed.Out("Size")), new(behind.Id, output.Id, "size", Out(behind)),
                    new(particle.Id, higher.Id, "a", "position"), new(higher.Id, placed.Node.Id, placed.In("Position"), Out(higher))]
            };
            if (typeName != cpu) { GpuRenderGraph.Compile(Renderer(typeName, graph), new GpuEditorState()); continue; }
            var made = Calculate(Renderer(typeName, graph), [3, -4, 0], 0);
            Same(made["size"], [2 * 6, 3 * 6 * (1 + 5 * .4)], "Own nodes before and behind the group count");
            Same(made["position"], [Position[0], Position[1] + 1, Position[2]], "An own place before the group counts");
        }
    }

    // An author's orientation with Facing inside.
    private static GraphSnapshot OwnOrientation()
    {
        var (particle, facing, roll) = (Node(RenderGraphSchema.ParticleKind), Node(RenderGraphOrientationLowering.FacingKind), Node(RenderGraphOrientationLowering.RollAxesKind));
        var (right, up) = (Node("GroupOutputVector3") with { Name = "Right" }, Node("GroupOutputVector3") with { Name = "Up" });
        return new([particle, facing, roll, right, up], [new(facing.Id, roll.Id, "right", "right"), new(facing.Id, roll.Id, "up", "up"), new(particle.Id, roll.Id, "angle", "rotation"),
            new(roll.Id, right.Id, null, "right"), new(roll.Id, up.Id, null, "up")]);
    }

    private static void VerifyAuthorsGroup()
    {
        const string cpu = "CpuParticleSpriteDraw";
        StandardModuleInstance Placed() => StandardModuleInstance.Create(new GroupAsset(1, Guid.NewGuid(), "My billboard", 1, false, OwnOrientation()), Guid.NewGuid(), null, 0, 0);
        var wanted = Calculate(Renderer(cpu), [3, -4, 1.5], .7);
        var made = Calculate(Renderer(cpu, Wired(RenderGraphSchema.CreateDefault(Definition(cpu).Kind), Placed())), [3, -4, 1.5], .7);
        foreach (var pin in new[] { "right", "up" }) Same(made[pin], wanted[pin], "An author's group with Facing inside, " + pin);
        GpuRenderGraph.Compile(Renderer("GpuParticleSpriteRenderer", Wired(RenderGraphSchema.CreateDefault(Definition("GpuParticleSpriteRenderer").Kind), Placed())), new GpuEditorState());
    }

    private static void VerifyNodeList()
    {
        var folder = Path.Combine(Path.GetTempPath(), $"lfx-orientation-{Guid.NewGuid():N}");
        try
        {
            var profiles = new TeamProfilesService(Path.Combine(folder, "profiles.json"));
            Require(profiles.Save(null, "Own groups", Path.Combine(folder, "groups")), profiles.Status);
            var library = new GroupAssetLibrary(Path.Combine(folder, "groups"));
            var own = library.Create("My billboard", OwnOrientation()).Id;
            var facing = Node(RenderGraphOrientationLowering.RibbonFacingKind);
            var normal = Node("GroupOutputVector3") with { Name = "Normal" };
            var ownRibbon = library.Create("My ribbon", new([facing, normal], [new(facing.Id, normal.Id, null, "normal")])).Id;
            var (reader, along) = (Node(RenderGraphSchema.ParticleKind), Node("GroupOutputVector3") with { Name = "Along" });
            var ownTangent = library.Create("My tangent", new([reader, along], [new(reader.Id, along.Id, null, "tangent")])).Id;
            using var catalog = new GroupAssetCatalog(profiles);
            Guid[] bundled = [CpuParticleModuleLibrary.FlatOnGroundId, CpuParticleModuleLibrary.StretchBySpeedId, CpuParticleModuleLibrary.ModelLookAtId];
            var seen = new HashSet<string>();
            foreach (var (sample, typeNames) in new[] { ("CpuFountain", new[] { "CpuParticleSpriteDraw" }), ("GpuCurl100k", ["GpuParticleSpriteRenderer"]), (ParticleSamples.RibbonFacingName, [RibbonRendererSchema.CpuKindName]) })
            {
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), catalog);
                graph.InitializeFromSnapshot(ParticleSamples.Create(sample));
                var system = graph.Nodes.First(node => node.ChildGraph?.Nodes.Any(child => typeNames.Contains(GraphNodeDefinition.Find(child.Kind)?.TypeName)) == true);
                Require(graph.EnterGraph(system) && graph.EnterGraph(graph.Nodes.First(node => typeNames.Contains(node.Definition.TypeName))), sample + ": the Render Graph opens.");
                var ribbon = typeNames.Contains(RibbonRendererSchema.CpuKindName);
                var entries = NodeCatalogViewModel.BuildEntries(graph, catalog, null);
                bool Offers(Guid id) => entries.Single(entry => entry.GroupAssetId == id).CanCreate;
                Require(Offers(own) && bundled.All(Offers), sample + ": an author's saved group stands in the list beside the bundled ones.");
                Require(Offers(ownRibbon) == ribbon && Offers(ownTangent) == ribbon, sample + ": what only a ribbon's graph can have is offered only there.");
                Require(graph.CanCreateNode(Definition(RenderGraphOrientationLowering.RibbonFacingKind).Kind, out var reason) == ribbon && ribbon == (reason is null), sample + ": Ribbon Facing is offered only in a ribbon.");
                if (!ribbon)
                {
                    var refused = "";
                    try { graph.CreateGroupAssetNode(ownRibbon, 0, 0); } catch (InvalidOperationException error) { refused = error.Message; }
                    Require(refused.Contains("My ribbon", StringComparison.Ordinal), "Placing it there is refused with its name: " + refused);
                }
                // Placing one wires nothing and deletes nothing.
                var before = graph.CreateSnapshot();
                foreach (var id in bundled.Append(own)) graph.CreateGroupAssetNode(id, 0, 0);
                GraphSnapshot Open(GraphSnapshot root) => graph.GraphPath.Skip(1).Count() is 0 ? root : root.Nodes.Single(node => node.Id == system.Id).ChildGraph!.Nodes.First(node => typeNames.Contains(GraphNodeDefinition.Find(node.Kind)?.TypeName)).ChildGraph!;
                var (was, now) = (Open(before), Open(graph.CreateSnapshot()));
                Require(now.Nodes.Count == was.Nodes.Count + 4 && was.Nodes.All(node => now.Nodes.Any(item => item.Id == node.Id)) && now.Connections.Count == was.Connections.Count,
                    sample + ": a placed group leaves every node and wire as it was.");
                seen.Add(sample);
            }
            Require(seen.Count == 3, "All three kinds of renderers were asked.");
        }
        finally { Directory.Delete(folder, true); }
    }
}
