using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

/// <summary>
/// #192: an Engine Mesh of the Attribute Graph is the first step of a Procedural Model that is drawn, and of one that is a
/// Point Set again: the graph, its refusals, and the package in the runtime.
/// </summary>
internal static class ModelInPlanTests
{
    private const string Asset = "/Game/Rock";

    public static void Run()
    {
        Refusals();
        Playback();
        NeonLetters();
        Console.WriteLine("Models that start from a Point Set passed: chains, circles, refusals, letters as tubes, an engine mesh that comes late and changes.");
    }

    private static JsonElement Json(object value) => JsonSerializer.SerializeToElement(value);
    private static NodeParameterSnapshot Text(string id, string value) => new(id, "string", Json(value));

    private static GraphNodeSnapshot Node(string kind, string name, params NodeParameterSnapshot[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, Parameters: values);
    }

    /// <summary>A Procedural Model that starts from the Point Set <paramref name="set"/> and goes through <paramref name="steps"/>.</summary>
    internal static GraphNodeSnapshot From(string set, string name, params GraphNodeSnapshot[] steps)
    {
        GraphNodeSnapshot[] line = [Node(ProceduralGeometryGraph.MeshKind, "Start", Text("pointSet", set)), .. steps, Node(ProceduralGeometryGraph.ResultKind, "Result")];
        return Node("ProceduralModel", name) with
        {
            ChildGraph = new(line, [.. line.Skip(1).Select((node, index) => new GraphConnectionSnapshot(line[index].Id, node.Id, "geometry", "value"))])
        };
    }

    private static GraphNodeSnapshot Row(int count) => Node("GeometryArray", "Row", new NodeParameterSnapshot("count", "int", Json(count)),
        new(ProceduralGraph.ParameterId(ProceduralResourceSchema.ModelParameterName(10, 0)!), "float", Json(5f)));
    private static GraphNodeSnapshot Mesh(string kind = PointSetTable.EngineMeshKind) => Node(kind, "Mesh", Text("mesh", Asset));

    /// <summary>An effect that draws <paramref name="model"/>, with one Point Set for each source, in this order. A <see cref="JoinedLines"/> with cards in its child graph has them on its inputs.</summary>
    internal static GraphSnapshot Effect(GraphNodeSnapshot model, params (string Name, GraphNodeSnapshot Source)[] sets)
    {
        var petals = BundledSamples.Open("DirectPetals");
        var layer = GraphLayers.Find(LiberaFx.Tests.MeshSurfaceFixture.Create(), GraphLayer.Attribute)!;
        var outputs = sets.Select(set => Node(PointSetTable.OutputKind, set.Name, Text("name", set.Name))).ToArray();
        var joined = sets.Where(set => set.Source.Kind.Value == JoinedLines.JoinKind).Select(set => set.Source).ToArray();
        layer = layer with
        {
            ChildGraph = new([.. sets.Select(set => joined.Contains(set.Source) ? set.Source with { ChildGraph = null } : set.Source), .. joined.SelectMany(join => join.ChildGraph!.Nodes), .. outputs],
                [.. joined.SelectMany(join => join.ChildGraph!.Nodes.Select((card, index) => new GraphConnectionSnapshot(card.Id, join.Id, $"lines{index + 1}", "points"))), .. sets.Select((set, index) => new GraphConnectionSnapshot(set.Source.Id, outputs[index].Id, "model",
                GraphNodeDefinition.Find(set.Source.Kind)!.OutputPorts?.FirstOrDefault()?.Id ?? "value"))])
        };
        // The wires go to pins of the flower.
        var drawn = petals.Nodes.Single(node => ProceduralGraph.IsModel(node.Kind)).Id;
        return petals with { Connections = [.. petals.Connections.Where(edge => edge.TargetNodeId != drawn)], Nodes = [.. petals.Nodes.Select(node => ProceduralGraph.IsModel(node.Kind) ? node with { Name = model.Name, ChildGraph = model.ChildGraph } : node), layer] };
    }

    /// <summary>
    /// engine-mesh-row.lfxp of the three "engine mesh in a Point Set" tests: the particles of the CpuMeshSurface sample start on
    /// three copies of the engine's 1 m cube, at (0, 0, 0), (2, 0, 4) and (4, 0, 8), and stay there.
    /// engine-mesh-full.lfxp: 64 x 64 copies, too many vertices for a Procedural Model: no particle, and one warning in the log.
    /// </summary>
    public static void WriteEngineFixture(string directory)
    {
        static NodeParameterSnapshot Offset(int index, float value) => new(ProceduralGraph.ParameterId(ProceduralResourceSchema.ModelParameterName(10, index)!), "float", Json(value));
        static GraphNodeSnapshot Copies(int count, float x, float z) => Node("GeometryArray", "Copies", new NodeParameterSnapshot("count", "int", Json(count)), Offset(0, x), Offset(2, z));
        WriteEngineFixture(directory, "engine-mesh-row", Copies(3, 2, 4));
        WriteEngineFixture(directory, "engine-mesh-full", Copies(64, 2, 0), Copies(64, 0, 2));
    }

    private static void WriteEngineFixture(string directory, string file, params GraphNodeSnapshot[] steps)
    {
        var graph = PointSetGpuTests.EngineMesh(LiberaFx.Tests.MeshSurfaceFixture.Create());
        var layer = GraphLayers.Find(graph, GraphLayer.Attribute)!;
        var child = layer.ChildGraph!;
        var mesh = child.Nodes.Single(node => node.Kind.Value == PointSetTable.EngineMeshKind);
        var row = From("Cube", "Row", steps);
        var cube = Node(PointSetTable.OutputKind, "Cube", Text("name", "Cube"));
        var points = GraphNodeDefinition.Find(row.Kind)!.OutputPorts?.FirstOrDefault()?.Id ?? "value";
        child = child with
        {
            Nodes = [.. child.Nodes, row, cube],
            Connections = [.. child.Connections.Select(edge => edge.SourceNodeId == mesh.Id ? edge with { SourceNodeId = row.Id, SourcePortId = points } : edge), new(mesh.Id, cube.Id, "model", "points")]
        };
        graph = PointSetEngineMeshTip.Still(graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node)] });
        File.WriteAllBytes(Path.Combine(directory, file + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllText(Path.Combine(directory, file + ".system.txt"), graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
    }

    private static void Refusals()
    {
        static void Expect(string message, GraphSnapshot graph)
        {
            try { SpawnableGroupPackage.Compile(graph); }
            catch (InvalidDataException error)
            {
                Require(error.Message == message, error.Message);
                return;
            }
            throw new InvalidOperationException("Expected: " + message);
        }
        var drawn = From("Rock", "Bent");
        Expect("'Start' needs a Point Set: choose one from the Attribute Graph.", Effect(From("", "Bent"), ("Rock", Mesh())));
        Expect("'Start' reads the Point Set 'Stone', which this effect does not have.", Effect(From("Stone", "Bent"), ("Rock", Mesh())));
        Expect("'Start' cannot start from the Point Set 'Rock': a skeleton moves it. Draw the engine's model instead; an emitter can follow it.",
            Effect(drawn, ("Rock", Mesh(PointSetTable.SkeletalMeshKind))));
        Expect("'Start' cannot start from the Point Set 'Rock': it is a spline and has no triangles. Use a Fill, a Sweep or a Revolve.",
            Effect(drawn, ("Rock", Node(PointSetTable.EngineSplineKind, "Path", Text("slot", "Path")))));
        Expect("'Start' cannot read the Point Set 'Rock': its points come from the game, and their number changes.",
            Effect(drawn, ("Rock", Node(PointSetTable.ExternalPointsKind, "Enemies", Text("slot", "Enemies")))));
        Expect("Point Set 'Rows': its Procedural Model reads 'Rows' itself.", Effect(drawn, ("Rock", Mesh()), ("Rows", From("Rows", "Rows"))));
        Expect("The Point Sets 'A' and 'B' are in a circle: each needs the other one first.",
            Effect(drawn, ("Rock", Mesh()), ("A", From("B", "A")), ("B", From("A", "B"))));
        // Not in the circle, only behind it.
        Expect("The Point Sets 'A' and 'B' are in a circle: each needs the other one first.",
            Effect(drawn, ("Rock", Mesh()), ("Behind", From("A", "Behind")), ("A", From("B", "A")), ("B", From("A", "B"))));
        // Three in a line, each before the one that it reads.
        var chain = Effect(From("Three", "Bent"), ("Three", From("Two", "Three", Row(2))), ("Two", From("Rock", "Two", Row(3))), ("Rock", Mesh()));
        SpawnableGroupPackage.Compile(chain);
        var sets = PointSetTable.Extract(chain).Sets;
        Require(sets[0].ModelReads is [1] && sets[1].ModelReads is [2] && sets[2].ModelReads.Count == 0, "Each set names the one that it reads.");
        // A Point Set of the editor's own geometry works without an engine: its bake is the model's points.
        var disk = Node("ProceduralModel", "Disk");
        disk = ProceduralGraph.WithRecipe(disk, new ProceduralRecipe { Shape = 14, SegmentsU = 1, SegmentsV = 1 });
        var own = Effect(From("Two", "Bent"), ("Two", From("Rock", "Two", Row(3))), ("Rock", disk));
        var output = GraphLayers.Find(own, GraphLayer.Attribute)!.ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind && node.Name == "Two");
        Require(PointSetBaker.Freeze(own, output, PreviewNativeLibrary.ResolveLibraryPath()).Length > 0, "A chain can be baked.");
        output = GraphLayers.Find(chain, GraphLayer.Attribute)!.ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind && node.Name == "Three");
        try
        {
            PointSetBaker.Freeze(chain, output, PreviewNativeLibrary.ResolveLibraryPath());
            throw new InvalidOperationException("The editor has no engine mesh.");
        }
        catch (InvalidDataException error)
        {
            Require(error.Message.StartsWith("Point Set 'Three' comes from the engine", StringComparison.Ordinal), error.Message);
        }
    }

    // A tetrahedron with a hard edge everywhere: three vertices for each face, each with a colour of its own.
    private static (float[] Vertices, uint[] Indices) Tetrahedron(float size)
    {
        float[][] corners = [[0, 0, 0], [size, 0, 0], [0, size, 0], [0, 0, size]];
        int[][] faces = [[0, 2, 1], [0, 3, 2], [0, 1, 3], [1, 2, 3]];
        var vertices = new List<float>();
        foreach (var face in faces)
        {
            var (a, b, c) = (corners[face[0]], corners[face[1]], corners[face[2]]);
            float[] u = [b[0] - a[0], b[1] - a[1], b[2] - a[2]], v = [c[0] - a[0], c[1] - a[1], c[2] - a[2]];
            float[] n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
            var length = MathF.Sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            foreach (var corner in face)
                vertices.AddRange([.. corners[corner], n[0] / length, n[1] / length, n[2] / length, 1, 0, 0, 1, corner / 4f, .5f, .25f, corner / 4f, corner / 4f, .5f, 1, 1]);
        }
        return ([.. vertices], [.. Enumerable.Range(0, 12).Select(index => (uint)index)]);
    }

    private static void Playback()
    {
        var turn = Node("GeometryTransform", "Lift", new NodeParameterSnapshot(ProceduralGraph.ParameterId(ProceduralResourceSchema.ModelParameterName(8, 1)!), "float", Json(10f)));
        var effect = Effect(From("Rock", "Lifted", turn), ("Rows", From("Rock", "Rows", Row(3))), ("Rock", Mesh()));
        var compiled = SpawnableGroupPackage.Compile(effect);
        var package = SpawnableGroupPackageBinary.Serialize(compiled);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var view = Marshal.AllocHGlobal(88);
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            Check(Export<CreateHost>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var message = new byte[512];
            var render = SpawnableGroupPackageBinary.DrawBlock(compiled.RootRenderConfiguration);
            Require(Export<Describe>("libera_render_describe")(render, (ulong)render.Length, 0, 0, out var description, message, (ulong)message.Length) == 0, Encoding.UTF8.GetString(message));
            var index = JsonDocument.Parse(compiled.RootRenderConfiguration).RootElement.GetProperty("proceduralResources").EnumerateArray().ToList().FindIndex(item => item.GetProperty("kind").GetString() == "ProceduralModel");
            Check(Export<CreateAdapter>("libera_procedural_adapter_create")(description, (uint)index, out var adapter));
            var frame = 0;
            float[] Drawn()
            {
                Check(Export<Advance>("libera_spawnable_host_advance")(host, frame / 50.0, frame == 0 ? 0 : 1 / 50.0));
                Check(Export<Update>("libera_procedural_adapter_update")(adapter, host, 0, frame++ / 50.0, out _));
                Check(Export<Model>("libera_procedural_adapter_model")(adapter, view));
                var floats = new float[Marshal.ReadInt32(view, 16) * 18];
                if (floats.Length > 0) Marshal.Copy(Marshal.ReadIntPtr(view), floats, 0, floats.Length);
                return floats;
            }
            float[] Set(uint set)
            {
                var freeze = Export<Freeze>("libera_spawnable_host_point_set_freeze");
                freeze(host, set, null, 0, out var floats, null, 0, out var indices, out _);
                var (values, corners) = (new float[floats], new uint[indices]);
                if (floats > 0) Check(freeze(host, set, values, floats, out _, corners, indices, out _, out _));
                return values;
            }
            void Supply(float size)
            {
                var (vertices, indices) = Tetrahedron(size);
                Check(Export<SetMesh>("libera_spawnable_host_set_point_set_mesh")(host, Asset, vertices, (uint)vertices.Length / 18, indices, (uint)indices.Length));
            }
            Require(Drawn().Length == 0 && Set(0).Length == 0, "Nothing before the engine gives the mesh.");
            Supply(1);
            var drawn = Drawn();
            var given = Tetrahedron(1).Vertices;
            Require(drawn.Length == given.Length, $"The mesh is drawn: {drawn.Length / 18} vertices.");
            for (var at = 0; at < given.Length; at++)
                if (at % 18 is not (>= 6 and <= 9)) // the tangent is made from UV0
                    Require(Math.Abs(drawn[at] - given[at] - (at % 18 == 1 ? 10 : 0)) < 1e-5, $"Vertex {at / 18}, value {at % 18}: {drawn[at]}, not {given[at]}.");
            float[] Low(float[] points) => [.. Enumerable.Range(0, 3).Select(axis => points.Chunk(BakeFile.PointChannels).Min(point => point[axis]))];
            float[] High(float[] points) => [.. Enumerable.Range(0, 3).Select(axis => points.Chunk(BakeFile.PointChannels).Max(point => point[axis]))];
            var rows = Set(0);
            Require(rows.Length == 36 * BakeFile.PointChannels && High(rows)[1] - Low(rows)[1] == 1, $"Three copies are a Point Set: {rows.Length / BakeFile.PointChannels} points.");
            Require(Low(rows)[0] == 0 && High(rows)[0] == 11, $"The first copy stays where the mesh is: {Low(rows)[0]} to {High(rows)[0]}."); // the engine tests read it so
            Drawn();
            Require(Set(0).SequenceEqual(rows), "It stays as it is.");
            Supply(2);
            Drawn();
            Require(Set(0).Length == rows.Length && High(Set(0))[1] - Low(Set(0))[1] == 2, "A mesh that is imported again is a new Point Set.");
            // Too many vertices for the three copies: their set is empty and says so once, with its name. A mesh that fits fills it again.
            string? Message()
            {
                var next = Export<NextMessage>("libera_spawnable_host_point_set_message");
                var result = next(host, null, 0, out var bytes);
                if (result == 0 && bytes == 0) return null;
                var text = new byte[bytes];
                Check(next(host, text, bytes, out bytes));
                return Encoding.UTF8.GetString(text);
            }
            Require(Message() is null, "A set that has its points says nothing.");
            var (faces, _) = Tetrahedron(1);
            var many = Enumerable.Repeat(faces, 2000).SelectMany(value => value).ToArray();
            Check(Export<SetMesh>("libera_spawnable_host_set_point_set_mesh")(host, Asset, many, 24000, [.. Enumerable.Range(0, 24000).Select(index => (uint)index)], 24000));
            Drawn();
            Drawn();
            var told = Message();
            Require(Set(0).Length == 0 && told == "The Point Set 'Rows' is empty: its Procedural Model cannot be built: with 24000 points of the Point Set 'Rock' it has too many vertices or triangles, or takes too much memory.",
                told ?? "An empty set without a message.");
            Require(Message() is null, "The message comes once.");
            Supply(1);
            Drawn();
            Require(Set(0).SequenceEqual(rows) && Message() is null, "The mesh that fits fills the set again.");
            Export<Destroy>("libera_procedural_adapter_destroy")(adapter);
            Export<Destroy>("libera_render_description_destroy")(description);
            Check(Export<Release>("libera_spawnable_host_release")(host));
        }
        finally
        {
            Marshal.FreeHGlobal(view);
            NativeLibrary.Free(library);
        }
    }

    // #116: a Sweep along the curves of a text, from the graph to the mesh that the runtime draws. LIBERA has ten curves.
    private static void NeonLetters()
    {
        var sweep = Node("GeometrySweep", "Tube", Text("path", "pointSet"), Text("pointSet", "Word"), new("radius", "float", Json(.02f)), new("segments", "int", Json(64)), new("sides", "int", Json(6)));
        var result = Node(ProceduralGeometryGraph.ResultKind, "Result");
        var model = Node("ProceduralModel", "Neon") with { ChildGraph = new([sweep, result], [new(sweep.Id, result.Id, "geometry", "value")]) };
        var compiled = SpawnableGroupPackage.Compile(Effect(model, ("Word", Node(TextPointSource.TextKind, "Word", Text("points", "curves")))));
        var package = SpawnableGroupPackageBinary.Serialize(compiled);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var view = Marshal.AllocHGlobal(88);
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            Check(Export<CreateHost>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var message = new byte[512];
            var render = SpawnableGroupPackageBinary.DrawBlock(compiled.RootRenderConfiguration);
            Require(Export<Describe>("libera_render_describe")(render, (ulong)render.Length, 0, 0, out var description, message, (ulong)message.Length) == 0, Encoding.UTF8.GetString(message));
            var index = JsonDocument.Parse(compiled.RootRenderConfiguration).RootElement.GetProperty("proceduralResources").EnumerateArray().ToList().FindIndex(item => item.GetProperty("kind").GetString() == "ProceduralModel");
            Check(Export<CreateAdapter>("libera_procedural_adapter_create")(description, (uint)index, out var adapter));
            Check(Export<Advance>("libera_spawnable_host_advance")(host, 0, 0));
            Check(Export<Update>("libera_procedural_adapter_update")(adapter, host, 0, 0, out _));
            Check(Export<Model>("libera_procedural_adapter_model")(adapter, view));
            var vertices = Marshal.ReadInt32(view, 16);
            var corners = TextPointSource.Instance.Curve(Node(TextPointSource.TextKind, "Word", Text("points", "curves")), "Word")!.Corners; // #429
            Require(corners > 30 && vertices == (10 * 65 + corners) * 7, $"Ten curves are ten tubes of 65 rings, and {corners} for the corners: {vertices} vertices.");
            var floats = new float[vertices * 18];
            Marshal.Copy(Marshal.ReadIntPtr(view), floats, 0, floats.Length);
            var points = floats.Chunk(18).ToArray();
            float Width(int axis) => points.Max(point => point[axis]) - points.Min(point => point[axis]);
            Require(Math.Abs(Width(2) - .04f * MathF.Sin(MathF.PI / 3)) < .0001f && Width(0) > 2 * Width(1) && Width(1) > .3f, $"The letters stand in the plane of the text: {Width(0)} x {Width(1)} x {Width(2)}.");
            Export<Destroy>("libera_procedural_adapter_destroy")(adapter);
            Export<Destroy>("libera_render_description_destroy")(description);
            Check(Export<Release>("libera_spawnable_host_release")(host));
        }
        finally
        {
            Marshal.FreeHGlobal(view);
            NativeLibrary.Free(library);
        }
    }

    private static void Check(int result) => Require(result == 0, $"The runtime answered {result}.");
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] bytes, ulong size, uint maxActive, ulong memory, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double frameDelta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextMessage(ulong host, byte[]? text, uint capacity, out uint bytes);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SetMesh(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string identity, float[] vertices, uint vertexCount, uint[] indices, uint indexCount);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Freeze(ulong host, uint set, float[]? values, ulong capacity, out ulong floats, uint[]? indices, ulong indexCapacity, out ulong indexCount, out uint primitive);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Describe(byte[] json, ulong size, uint includePreview, uint featureLevel, out nint description, byte[] message, ulong capacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateAdapter(nint description, uint index, out nint adapter);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Update(nint adapter, ulong host, nint scope, double time, out uint dirty);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Model(nint adapter, nint view);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void Destroy(nint handle);
}
