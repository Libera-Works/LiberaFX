using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #175 box 7 visual checks (docs/design/visual-checks.md): ParticleSamples.DecalSoftVisualCheck compiled for the engine
// captures (Tests/Engines/decal_box.py, soft_sprites.py and sprite_order.py).
// --visual-check-fixtures DIR writes visual-check.lfxp and visual-check.txt ("turn <degrees>").
internal static class VisualCheckFixtures
{
    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        // As a saved effect has one: Unreal makes files of its pictures only with an id, and the mobile renderer needs the files (#391).
        var graph = ParticleSamples.DecalSoftVisualCheck() with { AssetId = Guid.Parse("39100000-0000-4000-8000-000000000175") };
        GraphValidator.ValidateDocument(graph);
        File.WriteAllBytes(Path.Combine(directory, "visual-check.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllLines(Path.Combine(directory, "visual-check.txt"),
            [$"turn {ParticleSamples.VisualCheckTurn.ToString(System.Globalization.CultureInfo.InvariantCulture)}"]);
        // #226 the sort row's GPU Particles, "Gpu <id>" (Unity binds each GPU program by node id).
        File.WriteAllLines(Path.Combine(directory, "visual-check.nodes.txt"),
            graph.Nodes.Where(node => node.Kind.Value == "GpuParticle").Select(node => $"Gpu {node.Id:D}"));
        File.WriteAllBytes(Path.Combine(directory, "decal-box.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(DecalBoxes())));
        var gpuPicture = GpuDecalPicture(out var pictureDecal);
        File.WriteAllBytes(Path.Combine(directory, "decal-picture-gpu.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(gpuPicture)));
        File.WriteAllLines(Path.Combine(directory, "decal-picture-gpu.nodes.txt"), [$"Decals {pictureDecal:D}"]);
        // #647 Max angle 45, on the CPU and on the GPU (Tests/Engines/decal_angle.py).
        File.WriteAllBytes(Path.Combine(directory, "decal-angle-cpu.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(DecalFixtures.Steep(45))));
        foreach (var lean in new[] { 0, 20, 55 })
            File.WriteAllBytes(Path.Combine(directory, $"decal-angle-gpu-{lean}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(GpuDecal([2, 3, 2], 45, out _, lean))));
        File.WriteAllBytes(Path.Combine(directory, "decal-bright.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(DecalFixtures.Grey(2))));
        // Tests/Engines/decal_glow.py: with an Engine Material, whose Color may be brighter than white.
        foreach (var (name, decal) in new[] { ("cpu-1", DecalFixtures.Grey(1)), ("cpu-2", DecalFixtures.Grey(2)), ("gpu-1", GpuDecal([2, 1, 2], DecalRenderer.DefaultMaxAngle, out _)),
                     ("gpu-2", GpuDecal([2, 1, 2], DecalRenderer.DefaultMaxAngle, out _, light: 2)) })
            File.WriteAllBytes(Path.Combine(directory, $"decal-glow-{name}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(WithDecalMaterial(decal, "/Game/LiberaTests/DecalGlow.DecalGlow"))));
        ProjectRendererFixture.Write(directory);
        LightsFixture.Write(directory);
        // The twin sprites live (one particle each) on the native runtime.
        var library = System.Runtime.InteropServices.NativeLibrary.Load(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => System.Runtime.InteropServices.Marshal.GetDelegateForFunctionPointer<T>(System.Runtime.InteropServices.NativeLibrary.GetExport(library, name));
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        try
        {
            for (var frame = 0; frame <= 30; ++frame) Check(Export<Advance>("libera_spawnable_host_advance")(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
            foreach (var name in new[] { ParticleSamples.VisualCheckSoftName, ParticleSamples.VisualCheckHardName,
                         ParticleSamples.VisualCheckBuiltInSoftName, ParticleSamples.VisualCheckBuiltInHardName,
                         ParticleSamples.VisualCheckBuiltInFadeName })
            {
                Check(Export<Count>("libera_spawnable_host_cpu_particle_count")(host, graph.Nodes.Single(node => node.Name == name).Id.ToByteArray(true), out var alive));
                if (alive != 1) throw new InvalidOperationException($"{name}: {alive} particles alive, expected 1.");
            }
            // #226 every CPU sort pair keeps its two particles.
            foreach (var (_, gpu, mode, method) in ParticleSamples.VisualCheckSortRow.Where(item => !item.Gpu))
            {
                var name = $"Sort CPU {mode} {method}";
                Check(Export<Count>("libera_spawnable_host_cpu_particle_count")(host, graph.Nodes.Single(node => node.Name == name).Id.ToByteArray(true), out var alive));
                if (alive != 2) throw new InvalidOperationException($"{name}: {alive} particles alive, expected 2.");
            }
        }
        finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }
        Console.WriteLine($"Visual check fixtures written to {directory}.");
        }

    // #282 decal-box.lfxp (Godot decal_box_smoke): two Direct Decals of 6 x 1 x 3 m, turned 30 degrees about Y. Their
    // middle lies 0.3 m under the ground. The one at effect x = -4 has no material, the one at x = 4 has an Engine Material.
    private static GraphSnapshot DecalBoxes()
    {
        static GraphNodeSnapshot Make(string typeName, params (string Id, string Type, object Value)[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: [.. parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value)))]);
        }
        var nodes = new List<GraphNodeSnapshot>();
        var wires = new List<GraphConnectionSnapshot>();
        foreach (var skinned in new[] { false, true })
        {
            var child = DirectDrawSchema.CreateDecalChild(out var card, out var materialPin);
            var size = Make("FloatX3", ("value", "vector3", new[] { 6.0, 1, 3 }));
            var render = child.Nodes.Single(node => node.Id == card).ChildGraph!;
            var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
            render = render with
            {
                Nodes = [.. render.Nodes, size],
                Connections = [.. render.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"), new(size.Id, output.Id, "size")]
            };
            child = child with { Nodes = child.Nodes.Select(node => node.Id == card ? node with { ChildGraph = render } : node).ToArray() };
            var direct = GraphNodeDefinition.Find(DirectDrawSchema.Kind)!;
            var decal = DirectDrawAuthoring.WithFade(new GraphNodeSnapshot(Guid.NewGuid(), direct.Kind, skinned ? "Skinned" : "Plain", 0, 0,
                direct.PortType, direct.PortCategory, ChildGraph: child), 1e6, skinned ? [1, 1, 1] : [1, .1, .1]);
            var place = Make("Transform", ("position", "vector3", new[] { skinned ? 4.0 : -4, -.3, 0 }), ("rotation", "vector3", new[] { 0.0, 30, 0 }));
            nodes.AddRange([decal, place]);
            wires.Add(new(place.Id, decal.Id, "drawMatrix", "value"));
            if (!skinned) continue;
            var material = Make("EngineMaterial", ("materialSchema", "string",
                RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, "/Game/LiberaTests/DecalBox.DecalBox", "Decal box", [])])));
            nodes.Add(material);
            wires.Add(new(material.Id, decal.Id, materialPin, "value"));
        }
        return new GraphSnapshot(nodes, wires);
    }

    // #438 decal-picture-gpu.lfxp: one GPU decal of 6 x 1 x 3 m at the origin, not turned, with the Engine Material of decal-box.lfxp.
    private static GraphSnapshot GpuDecalPicture(out Guid particle)
    {
        return WithDecalMaterial(GpuDecal([6, 1, 3], DecalRenderer.DefaultMaxAngle, out particle), "/Game/LiberaTests/DecalBox.DecalBox");
    }

    // The one Decal Renderer of the graph, of a Direct Draw or a GPU particle, draws with this Engine Material.
    private static GraphSnapshot WithDecalMaterial(GraphSnapshot graph, string identity)
    {
        var (owner, card) = graph.Nodes.SelectMany(node => (node.ChildGraph?.Nodes ?? []).Select(child => (node, child)))
            .Single(pair => GraphNodeDefinition.Find(pair.child.Kind)?.TypeName is "CpuParticleDecalRenderer" or "GpuParticleDecalRenderer");
        var material = MakeNode("EngineMaterial", "materialSchema", "string",
            RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, identity, "Decal", [])]));
        return graph with
        {
            Nodes = [.. graph.Nodes, material],
            Connections = [.. graph.Connections, new(material.Id, owner.Id, RendererInputs.OuterPin(owner.ChildGraph!, card.Id, RendererInputs.MaterialPort)!, "value")]
        };
    }

    private static GraphNodeSnapshot MakeNode(string typeName, string id, string type, object value)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(id, type, JsonSerializer.SerializeToElement(value))]);
    }

    // One white decal of a GPU particle at the origin, size metres large, leaning forward by lean degrees.
    private static GraphSnapshot GpuDecal(double[] size, double maxAngle, out Guid particle, double lean = 0, double light = 1)
    {
        var (sine, cosine) = Math.SinCos(lean * Math.PI / 180);
        var graph = ParticleEmission.Complete(GpuDecalRowFixture.Create());
        // One alone: the light of two at a place adds up.
        var source = CardEmission.With(graph.Nodes.Single(node => node.Kind == GpuParticleEditorService.Kind), 0, 1);
        var state = GpuParticleEditorService.ReadState(source);
        var child = GpuRenderGraph.Synchronize(source.ChildGraph, state, source.Id);
        var card = RenderGraphSchema.WithDefault(child.Nodes.Single(node => GpuRenderGraph.IsRenderer(node.Kind)));
        var render = card.ChildGraph!;
        var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        (string Port, GraphNodeSnapshot Node)[] constants = [("position", MakeNode("FloatX3", "value", "vector3", new[] { 0.0, 0, 0 })),
            ("yAxis", MakeNode("FloatX3", "value", "vector3", new[] { 0, cosine, sine })), ("zAxis", MakeNode("FloatX3", "value", "vector3", new[] { 0, -sine, cosine })),
            ("size", MakeNode("FloatX3", "value", "vector3", size)), ("color", MakeNode("Color", "value", "color", new[] { light, light, light, 1 }))];
        card = card with
        {
            Parameters = [.. (card.Parameters ?? []).Where(item => item.Id != "maxAngle"), new("maxAngle", "float", JsonSerializer.SerializeToElement(maxAngle))],
            ChildGraph = render with
            {
                Nodes = [.. render.Nodes, .. constants.Select(item => item.Node)],
                Connections = [.. render.Connections.Where(edge => edge.TargetNodeId != output.Id || constants.All(item => item.Port != edge.TargetPortId)),
                    .. constants.Select(item => new GraphConnectionSnapshot(item.Node.Id, output.Id, item.Port))]
            }
        };
        child = child with { Nodes = [.. child.Nodes.Select(node => node.Id == card.Id ? card : node)] };
        var gpu = source with { ChildGraph = child };
        particle = gpu.Id;
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == gpu.Id ? gpu : node)] };
    }

    private static void Check(int result) { if (result != 0) throw new InvalidOperationException($"Native call failed: {result}."); }
    [System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [System.Runtime.InteropServices.UnmanagedFunctionPointer(System.Runtime.InteropServices.CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
}
