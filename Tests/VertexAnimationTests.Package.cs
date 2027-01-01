using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Files;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #351 stage 4: a Vertex Animation in the package, its pin on the Render Output, and what is refused.
internal static partial class VertexAnimationTests
{
    /// <summary>
    /// The effect of the engine tests (vertex-animation.lfxp): the breaking box, one second long. At 2.5 s the Direct Draw at x = -4.5 is half
    /// broken; the particle at -1.5, which lives for ever, was born at 0.25 s and is at a quarter; the pin of the one at 1.5 holds
    /// 0.75; the one at 4.5 does not loop and stays broken.
    /// </summary>
    internal static GraphSnapshot Moving()
    {
        var root = new GraphBuilder();
        var model = GltfAnimatedModel.Read(GltfFile.Read(Crate()));
        Guid Card(string name, string loop)
        {
            var id = root.Add(VertexAnimationCard.NodeKind, name, (VertexAnimationCard.LoopParameter, "string", loop));
            root.Replace(id, VertexAnimationCard.With(root.Node(id), model, "00", PreviewNativeLibrary.ResolveLibraryPath()));
            return id;
        }
        Guid loops = Card("Again and again", "on"), once = Card("Once", "off");
        void Direct(string name, double x, Guid card, GraphSnapshot child, string pin)
        {
            var place = root.Add("Transform", name + " place", ("position", "vector3", new[] { x, 0, 0 }));
            var draw = root.AddChild(DirectDrawSchema.KindName, name, child);
            root.Wire(place, draw, "drawMatrix", GraphNodeDefinition.Find(root.Node(place).Kind)!.OutputPorts?.FirstOrDefault()?.Id);
            root.Wire(card, draw, pin, "value");
        }
        Direct("Own time", -4.5, loops, DirectDrawSchema.CreateModelChild(out var own, out _), own);
        Direct("Wired", 1.5, loops, Wired(DirectDrawSchema.CreateModelChild(out var wired, out _), .75), wired);
        Direct("Without a loop", 4.5, once, DirectDrawSchema.CreateModelChild(out var end, out _), end);

        var spawn = new GraphBuilder();
        var born = spawn.Add("CpuParticleStageEvent", "Spawn");
        var made = spawn.Add("CpuParticleAttributesOutput", "Born");
        spawn.Wire(born, made, "signal", "then");
        spawn.Wire(spawn.Add("FloatX3", "Place", ("value", "vector3", new[] { -1.5, 0, 0 })), made, "position");
        spawn.Wire(spawn.Add("Float", "Never dies", ("value", "float", 1e9)), made, "life");
        var update = new GraphBuilder();
        update.Wire(update.Add("CpuParticleStageEvent", "Update"), update.Add("CpuParticleAttributesOutput", "Stays"), "signal", "then");
        var child = DirectDrawSchema.CreateModelChild(out var pin, out _);
        var particle = new GraphBuilder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 4, 0).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var stages = particle.Graph;
        var system = root.AddChild("CpuParticle", "Particle", stages with { Nodes = [.. stages.Nodes, .. child.Nodes], Connections = [.. stages.Connections, .. child.Connections] },
            ("capacity", "int", 1));
        root.Wire(loops, system, pin, "value");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // The renderer of a child with a value on its pin Animation.
    private static GraphSnapshot Wired(GraphSnapshot child, double value)
    {
        var renderer = child.Nodes.Single(node => VertexAnimationPins.Supports(node.Kind));
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var number = new GraphBuilder();
        var place = number.Add("Float", "Place", ("value", "float", value));
        var changed = renderer with { ChildGraph = graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Id == output.Id ? node with { Parameters = VertexAnimationPins.With(node.Parameters, true) } : node), number.Node(place)],
            Connections = [.. graph.Connections, new(place, output.Id, VertexAnimationPins.PinId)]
        } };
        return child with { Nodes = [.. child.Nodes.Select(node => node.Id == renderer.Id ? changed : node)] };
    }

    private static void Says(string message, Action action)
    {
        try { action(); }
        catch (InvalidDataException exception)
        {
            Require(exception.Message.Contains(message, StringComparison.Ordinal), $"'{exception.Message}' does not say '{message}'");
            return;
        }
        throw new InvalidOperationException("not refused: " + message);
    }

    private static void Package()
    {
        var root = Moving();
        GraphValidator.ValidateDocument(root);
        var package = SpawnableGroupPackage.Compile(root);
        var configurations = package.Templates.Select(template => template.RenderConfiguration).Append(package.RootRenderConfiguration)
            .Where(json => json.Length > 0).Select(json => JsonDocument.Parse(json).RootElement).ToArray();
        var draws = configurations.Where(json => json.TryGetProperty("cpuParticles", out _)).SelectMany(json => json.GetProperty("cpuParticles").EnumerateArray()).ToArray();
        Require(draws.Length == 4 && draws.All(draw => draw.GetProperty("animationOffset").GetInt32() > 0 && !draw.TryGetProperty("gpuRenderGraph", out _)), "every draw says where its place in the animation is");
        // Twice the same frames and once others: two entries, and each comes back.
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var text = Encoding.Latin1.GetString(bytes);
        var cards = root.Nodes.Where(node => VertexAnimationPins.Is(node.Kind)).ToArray();
        foreach (var card in cards)
        {
            var frames = Encoding.Latin1.GetString(VertexAnimationCard.Data(card)!);
            var first = text.IndexOf(frames, StringComparison.Ordinal);
            Require(first > 0 && text.IndexOf(frames, first + 1, StringComparison.Ordinal) < 0 && !text.Contains(Convert.ToBase64String(VertexAnimationPins.Frames(card)), StringComparison.Ordinal), "the package has the frames of a card once, as bytes");
        }
        var again = SpawnableGroupPackageBinary.Deserialize(bytes);
        Require(SpawnablePackageBinaryTests.SameRender(again.RootRenderConfiguration, package.RootRenderConfiguration) && SpawnableGroupPackageBinary.Serialize(again).AsSpan().SequenceEqual(bytes), "a package is read as it was written");

        foreach (var engine in new[] { "Unreal", "Unity", "Godot" }) EffectBinary.Compile(root, engine);
        Opened(bytes, cards);

        GraphSnapshot With(Func<GraphNodeSnapshot, bool> which, Func<GraphNodeSnapshot, GraphNodeSnapshot> change) => root with { Nodes = [.. root.Nodes.Select(node => which(node) ? change(node) : node)] };
        Says("'Once' has no animation yet", () => SpawnableGroupPackage.Compile(With(node => node.Name == "Once", node => node with { Parameters = [] })));

        // An Engine Material has no code that moves the vertices.
        var direct = root.Nodes.Single(node => node.Name == "Own time");
        var material = direct.ChildGraph!.Nodes.Single(node => GraphNodeDefinition.Find(node.Kind)!.TypeName == "CpuParticleInputMaterial");
        var engineMaterial = new GraphBuilder();
        var chosen = engineMaterial.Add("EngineMaterial", "Metal", ("materialSchema", "string", RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, "/Game/Metal.Metal", "Metal", [])])));
        Says("cannot move a Vertex Animation yet", () => SpawnableGroupPackage.Compile(root with
        {
            Nodes = [.. root.Nodes, engineMaterial.Node(chosen)],
            Connections = [.. root.Connections, new(chosen, direct.Id, CpuParticleSchema.PortId(material.Id), "value")]
        }));

        // Without a Vertex Animation the pin and its wire are not compiled.
        var box = new GraphBuilder();
        var still = box.Add("EngineModel", "Cube", ("assetPath", "string", DirectDrawTests.Cube));
        var wired = root.Nodes.Single(node => node.Name == "Wired");
        var other = SpawnableGroupPackage.Compile(root with
        {
            Nodes = [.. root.Nodes, box.Node(still)],
            Connections = [.. root.Connections.Select(edge => edge.TargetNodeId == wired.Id && cards.Any(card => card.Id == edge.SourceNodeId) ? edge with { SourceNodeId = still } : edge)]
        });
        var offsets = Encoding.UTF8.GetString([.. other.Templates.SelectMany(template => template.RenderConfiguration), .. other.RootRenderConfiguration]).Split("\"animationOffset\"").Length - 1;
        Require(offsets == 3, $"an engine's model has no place in an animation: {offsets}");
    }

    // A host gives the frames of its package by their key, and nothing for another one.
    private static void Opened(byte[] package, GraphNodeSnapshot[] cards)
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var open = Export<OpenAnimation>("libera_spawnable_host_vertex_animation");
        var release = Export<ReleaseAnimation>("libera_vertex_animation_release");
        Require(Export<CreateHost>("libera_spawnable_host_create")(package, (ulong)package.Length, 8, 64 * 1024 * 1024, 1024, 10000, out var host) == 0, "the host is made");
        foreach (var card in cards)
        {
            var key = SpawnableGroupPackageBinary.LibraryKey(SpawnableGroupPackageBinary.LibraryVertexAnimation, VertexAnimationPins.Frames(card));
            Require(open(host, key, out var animation) == 0 && animation != 0, "a host has the frames of a card");
            var info = new uint[24];
            Require(Export<AnimationInfo>("libera_vertex_animation_info")(animation, info) == 0 && info[3] == 8 && info[4] > 1, "the frames of the box");
            release(animation);
            key[0] ^= 1;
            Require(open(host, key, out animation) != 0 && animation == 0, "a host has no frames for another key");
        }
        Export<ReleaseHost>("libera_spawnable_host_release")(host);
    }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] bytes, ulong size, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReleaseHost(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int OpenAnimation(ulong host, byte[] key, out nint animation);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AnimationInfo(nint animation, [Out] uint[] info);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void ReleaseAnimation(nint animation);

    // The pin is there while the renderer draws a Vertex Animation, and stays while it is wired.
    private static void Pin()
    {
        var root = Moving();
        bool Shown(GraphSnapshot document, string name)
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            graph.InitializeFromSnapshot(document);
            var owner = document.Nodes.Single(node => node.Name == name);
            graph.EnterScopeGraph([owner.Id, owner.ChildGraph!.Nodes.Single(node => VertexAnimationPins.Supports(node.Kind)).Id]);
            var output = graph.Nodes.Single(node => node.BaseDefinition.Kind.Value == RenderGraphSchema.OutputKind);
            var shown = output.Definition.InputPorts!.Any(port => port.Id == VertexAnimationPins.PinId);
            Require(shown == VertexAnimationPins.Shown(output.Parameters), "the pin and its parameter agree");
            Require(!graph.History.CanUndo, "opening a graph is nothing to undo");
            return shown;
        }
        var models = root.Nodes.Where(node => VertexAnimationPins.Is(node.Kind)).Select(node => node.Id).ToHashSet();
        var without = root with { Connections = [.. root.Connections.Where(edge => !models.Contains(edge.SourceNodeId))] };
        Require(Shown(root, "Own time") && Shown(root, "Particle") && Shown(root, "Wired"), "a renderer of a Vertex Animation has the pin");
        Require(!Shown(without, "Own time") && !Shown(without, "Particle"), "another renderer has none");
        Require(Shown(without, "Wired"), "a wired pin stays");
    }

    // A file written by a real tool: Godot's own writer (Tools/write-animated-glb.gd). Every plate hangs on the one before.
    private static void WavingStrip()
    {
        var path = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures", "VertexAnimation", "WavingStrip.glb");
        var model = GltfAnimatedModel.Read(GltfFile.Read(File.ReadAllBytes(path)));
        Require(model.Clips.Count == 1 && model.Clips[0].Name == "Wave" && model.Meshes.Count == 6, "the file has its wave and six plates");
        var info = Compare("waving strip", model, pieces: true, slack: 1e-4f);
        Require(info is { Loop: true, Frames: 15, PieceCount: 6, Vertices: 24 } && Math.Abs(info.Seconds - .5f) < 1e-3f, "the wave of the strip: " + info);
        // The hinge stays, the end swings: its height is the sum of the turns of all six plates.
        using var file = VertexAnimationFile.Read(VertexAnimationFile.Make(VertexAnimationSampler.Sample(model, model.Clips[0], 30, null), new byte[32], _library), _library);
        float Height(int frame, bool end) => Enumerable.Range(0, info.Vertices).Select(vertex => file.Pose(frame).Vertices[(vertex * 18)..(vertex * 18 + 3)])
            .OrderBy(place => end ? place[2] : -place[2]).First()[1];
        Require(Math.Abs(Height(2, true) + .044f) < .003f && Math.Abs(Height(10, true) - .044f) < .003f, $"the end of the strip: {Height(2, true)}, {Height(10, true)}");
        Require(Math.Abs(Height(2, false)) < 1e-4f && Math.Abs(Height(10, false)) < 1e-4f, "the hinge of the first plate");
    }

    // The sample CpuButterflies (Tools/write-butterfly-glb.gd): the curves of its Update go by the rounds of the file.
    private static void Butterfly()
    {
        // The three rounds of the file, in beats of 1 / 10.5 s (ROUNDS of the script): it rises, turns and flies on, glides, and ends.
        var rounds = new List<(double Up, double Glide, double End)>();
        foreach (var (up, on, glide) in new[] { (5, 3.1, 5.85), (3.95, 4.1, 3.9), (6, 2.25, 8.45) })
        {
            var start = rounds.Count == 0 ? 0 : rounds[^1].End;
            rounds.Add((start, start + (up + on) / 10.5, start + (up + on + glide) / 10.5));
        }
        var model = GltfAnimatedModel.Read(GltfFile.Read(File.ReadAllBytes(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "Butterfly.glb"))));
        Require(model.Clips.Count == 1 && model.Clips[0].Name == "Fly" && model.Meshes.Count == 6, "the file has its flight and six parts");
        var info = Compare("butterfly", model, pieces: true, rate: 120, slack: 1e-3f);
        Require(info is { Loop: true, PieceCount: 6 } && Math.Abs(info.Seconds - rounds[^1].End) < 1e-3, "three rounds of flight: " + info);
        using var file = VertexAnimationFile.Read(VertexAnimationFile.Make(VertexAnimationSampler.Sample(model, model.Clips[0], 120, null), new byte[32], _library), _library);
        // The tips of both wings, and the body between them, at a second of the file.
        (float Right, float Left, float Body) At(double second)
        {
            var vertices = file.Pose((float)(second * info.FrameRate)).Vertices;
            var places = Enumerable.Range(0, info.Vertices).Select(vertex => (X: vertices[vertex * 18], Y: vertices[vertex * 18 + 1])).ToArray();
            return (places.MaxBy(place => place.X).Y, places.MinBy(place => place.X).Y, places.Where(place => Math.Abs(place.X) < .012f).Average(place => place.Y));
        }
        foreach (var round in rounds)
        {
            var (high, low, glide) = (At(round.Up), At(round.Up + .5 / 10.5), At((round.Glide + round.End) / 2));
            Require(Math.Abs(high.Right - high.Left) < .02f && Math.Abs(low.Right - low.Left) < .02f, $"both wings beat together: {high}, {low}");
            var (down, back) = (At(round.Up + .2 / 10.5).Body, At(round.Up + .7 / 10.5).Body);
            Require(back > down + .02f, $"the stroke down throws the body up, so it is highest while the wings come up: {down}, {back}");
            Require(glide.Right > glide.Body + .03f && Math.Abs(At(round.End - .15).Body - glide.Body) < 5e-3f, $"a glide holds the wings in a V: {glide}, {At(round.End - .15)}");
        }
        SpawnableGroupPackage.Compile(BundledSamples.Open("CpuButterflies"));
    }
}
