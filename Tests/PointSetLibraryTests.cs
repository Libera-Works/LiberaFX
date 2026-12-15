using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Dependencies;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

// #215 (docs/design/shared-libraries.md §5.2/§5.3): Point Set libraries. The store and the fragment rules, External
// Points with From = Library (resolution and lowering), the package library block (stored once, kind 13 in the table),
// dependency edges, the native hard path (same particles as the effect's own set) and the soft path (the instance does
// not start until the engine registers the .lfxlib file).
internal static class PointSetLibraryTests
{
    private static void Require(bool value, string message) { if (!value) throw new InvalidOperationException(message); }

    private static void Throws(Action action, string expected)
    {
        try { action(); }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException)
        {
            Require(exception.Message.Contains(expected, StringComparison.Ordinal), $"Expected '{expected}', got '{exception.Message}'.");
            return;
        }
        throw new InvalidOperationException($"Expected an error with '{expected}'.");
    }

    /// <summary>
    /// The effect with its Point Set Output <paramref name="setName"/> (the only one when null) read from a library: the
    /// output's upstream nodes become the asset and an External Points card (From = Library) takes their place.
    /// </summary>
    internal static GraphSnapshot Library(GraphSnapshot root, string? setName, bool soft, out PointSetLibraryAsset asset, string assetName = "Shapes")
    {
        var layer = GraphLayers.Find(root, GraphLayer.Attribute)!;
        var graph = layer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind && (setName is null || PointSetTable.OutputName(node) == setName));
        asset = PointSetLibrary.FromOutput(graph, output.Id, assetName);
        var upstream = new HashSet<Guid>();
        var pending = new Stack<Guid>(graph.Connections.Where(edge => edge.TargetNodeId == output.Id).Select(edge => edge.SourceNodeId));
        while (pending.Count > 0)
        {
            var id = pending.Pop();
            if (!upstream.Add(id)) continue;
            foreach (var edge in graph.Connections.Where(edge => edge.TargetNodeId == id)) pending.Push(edge.SourceNodeId);
        }
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.ExternalPointsKind))!;
        var card = PointSetLibrary.WithLink(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Library points", output.X - 240, output.Y,
            definition.PortType, definition.PortCategory, Parameters: []), asset, PointSetTable.OutputName(output), soft);
        var child = graph with
        {
            Nodes = [.. graph.Nodes.Where(node => !upstream.Contains(node.Id)), card],
            Connections = [.. graph.Connections.Where(edge => !upstream.Contains(edge.TargetNodeId) && edge.TargetNodeId != output.Id),
                new GraphConnectionSnapshot(card.Id, output.Id, "model", "points")]
        };
        return root with { Nodes = root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    public static void Run()
    {
        Store();
        Fragments();
        var graph = ParticleSamples.Create("CpuMeshSurface");
        var hard = Library(graph, null, soft: false, out var asset);
        Compilation(graph, hard, asset);
        Dependencies(hard, asset);
        Native(graph, hard, asset);
        EditorFlow(graph);
        Console.WriteLine("Point Set libraries: store, fragment rules, resolution, lowering, library block (stored once), dependency edges, native hard path and soft registration passed.");
    }

    private static void Store()
    {
        var directory = Path.Combine(Path.GetTempPath(), "liberafx-points-library-" + Guid.NewGuid().ToString("N"));
        try
        {
            var store = PointSetLibrary.Store(directory);
            var graph = ParticleSamples.Create("CpuMeshSurface");
            var attributes = GraphLayers.Find(graph, GraphLayer.Attribute)!.ChildGraph!;
            var output = attributes.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind);
            var asset = store.Create(PointSetLibrary.FromOutput(attributes, output.Id, "Chandelier"));
            Require(store.Load(asset.Id).Outputs.SequenceEqual([PointSetTable.OutputName(output)]), "The asset keeps the output's name.");
            Require(File.Exists(Path.Combine(directory, asset.Id.ToString("N") + PointSetLibrary.FileExtension)), "One .lfxpoints file per asset.");
            var renamed = asset.Graph with
            {
                Nodes = asset.Graph.Nodes.Select(node => node.Kind.Value == PointSetTable.OutputKind ? Named(node, "Candles") : node).ToArray()
            };
            var second = store.Save(asset with { Graph = renamed }, 1);
            Require(second.Revision == 2 && store.LoadRevision(asset.Id, 1).Outputs.Single() == PointSetTable.OutputName(output), "Saves archive the previous revision.");
            store.SetLocked(asset.Id, true);
            Throws(() => store.Save(second, 2), "locked");
            Throws(() => store.Create(PointSetLibrary.FromOutput(attributes, output.Id, "Bad/Name")), "without '/'");
        }
        finally { if (Directory.Exists(directory)) Directory.Delete(directory, true); }
    }

    private static void Fragments()
    {
        // Instance-dependent sources stay in the effect.
        var particles = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.ParticlesKind))!;
        var outputDefinition = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.OutputKind))!;
        var source = new GraphNodeSnapshot(Guid.NewGuid(), particles.Kind, "Particles", 0, 0, particles.PortType, particles.PortCategory, Parameters: []);
        var output = new GraphNodeSnapshot(Guid.NewGuid(), outputDefinition.Kind, "Live", 0, 0, outputDefinition.PortType, outputDefinition.PortCategory, Parameters: []);
        Throws(() => PointSetLibrary.ValidateGraph(new GraphSnapshot([source, output], [new(source.Id, output.Id, "model", "points")])),
            "stay in the effect");
        Throws(() => PointSetLibrary.ValidateGraph(new GraphSnapshot([], [])), "1 to 64");
        var many = Enumerable.Range(0, PointSetLibrary.MaximumOutputs + 1).Select(index => Named(output with { Id = Guid.NewGuid() }, $"S{index}")).ToArray();
        Throws(() => PointSetLibrary.ValidateGraph(new GraphSnapshot(many, [])), "1 to 64");
        Throws(() => PointSetLibrary.ValidateGraph(new GraphSnapshot([output], [])), "has no source");
    }

    private static void Compilation(GraphSnapshot graph, GraphSnapshot hard, PointSetLibraryAsset asset)
    {
        // Lowering: the card becomes the library's nodes, marked with their library; the set compiles like the effect's own.
        var own = PointSetTable.Extract(graph).Sets.Single();
        var read = PointSetTable.Extract(hard).Sets.Single();
        Require(read.Library is { Soft: false } use && use.Id == asset.Id && use.Name == "Shapes", "The set knows its library.");
        Require(read.ProceduralModel.SequenceEqual(own.ProceduralModel) && read.Name == own.Name, "The library set compiles like the effect's own.");
        // Resolution: the latest revision replaces the copy; null keeps it; a missing asset is an error.
        var card = References(hard).Single();
        Require(PointSetLibrary.ReadLink(card)!.Revision == 1, "The copy is revision 1.");
        var newer = asset with { Revision = 7 };
        var resolved = PointSetLibrary.Resolve(hard, id => id == asset.Id ? newer : null);
        Require(PointSetLibrary.ReadLink(References(resolved).Single())!.Revision == 7, "Resolution takes the latest revision.");
        Require(ReferenceEquals(PointSetLibrary.Resolve(hard, _ => null), hard), "Without the asset the copy stays.");
        Throws(() => PointSetLibrary.Resolve(hard, PointSetLibrary.Loader([Path.GetTempPath()])), "was not found");
        // The package: the table names the source by key (kind 13) and the library block holds it once, however many read it.
        var twice = Twice(hard);
        var package = SpawnableGroupPackage.Compile(twice);
        Require(package.PointSetLibraries.Count == 1 && !package.PointSetLibraries[0].Soft && package.PointSetLibraries[0].Id == asset.Id,
            "Two readers of one library store its source once.");
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var payload = package.PointSetLibraries[0].Payload;
        Require(Count(bytes, payload) == 1, "The source bytes are in the package once.");
        var read2 = SpawnableGroupPackageBinary.Deserialize(bytes);
        Require(read2.PointSetLibraries.Single().Payload.SequenceEqual(payload), "The C# reader keeps the library source.");
        Require(SpawnableGroupPackageBinary.Serialize(read2).SequenceEqual(bytes), "Read and written again, the package is the same.");
        // Soft: the block names the key only; the .lfxlib file carries the source.
        var soft = SpawnableGroupPackage.Compile(SetLoad(hard, "soft"));
        var softBytes = SpawnableGroupPackageBinary.Serialize(soft);
        Require(soft.PointSetLibraries.Single().Soft && Count(softBytes, payload) == 0, "A soft library is not in the package.");
        var container = PointSetLibrary.WriteContainer(asset.Id, asset.Name, asset.Revision, soft.PointSetLibraries[0].Payload);
        var back = PointSetLibrary.ReadContainer(container);
        Require(back.Id == asset.Id && back.Name == asset.Name && back.Payload.SequenceEqual(payload), "The .lfxlib file round-trips.");
        Throws(() => PointSetLibrary.ReadContainer(container[..^1]), "payload");
        // Export writes one file per soft library beside each engine's package.
        var engine = new EngineDefinition("unreal", "Unreal", "unreal", "path");
        var files = LiberaFx.Services.Assets.EnginePackageExport.SoftLibraries(soft, engine);
        Require(files.Single().FileName == $"Shapes.{engine.FileSuffix}{PointSetLibrary.ContainerExtension}" &&
            PointSetLibrary.ReadContainer(files[0].Bytes).Payload.SequenceEqual(payload), "Export names the library file by library and engine.");
        Require(LiberaFx.Services.Assets.EnginePackageExport.SoftLibraries(package, engine).Count == 0, "Hard libraries need no file.");
        var softRead = SpawnableGroupPackageBinary.Deserialize(softBytes);
        Require(softRead.PointSetLibraries.Single() is { Soft: true, Payload.Length: 0 }, "The reader sees the soft key.");
        Require(SpawnableGroupPackageBinary.Serialize(softRead).SequenceEqual(softBytes), "A soft package reads and writes the same.");
    }

    private static IEnumerable<GraphNodeSnapshot> References(GraphSnapshot root) =>
        GraphLayers.Find(root, GraphLayer.Attribute)!.ChildGraph!.Nodes.Where(PointSetLibrary.IsLibrary);

    private static GraphSnapshot SetLoad(GraphSnapshot root, string load)
    {
        var layer = GraphLayers.Find(root, GraphLayer.Attribute)!;
        var child = layer.ChildGraph! with
        {
            Nodes = layer.ChildGraph!.Nodes.Select(node => PointSetLibrary.IsLibrary(node)
                ? node with { Parameters = (node.Parameters ?? []).Where(p => p.Id != PointSetLibrary.LoadParameter)
                    .Append(new NodeParameterSnapshot(PointSetLibrary.LoadParameter, "string", JsonSerializer.SerializeToElement(load))).ToArray() }
                : node).ToArray()
        };
        return root with { Nodes = root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    // A second Point Set Output reading the same library output.
    private static GraphSnapshot Twice(GraphSnapshot root)
    {
        var layer = GraphLayers.Find(root, GraphLayer.Attribute)!;
        var graph = layer.ChildGraph!;
        var card = graph.Nodes.Single(PointSetLibrary.IsLibrary);
        var output = graph.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind);
        var card2 = card with { Id = Guid.NewGuid() };
        var output2 = Named(output with { Id = Guid.NewGuid() }, PointSetTable.OutputName(output) + " 2");
        var child = graph with
        {
            Nodes = [.. graph.Nodes, card2, output2],
            Connections = [.. graph.Connections, new GraphConnectionSnapshot(card2.Id, output2.Id, "model", "points")]
        };
        return root with { Nodes = root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    private static GraphNodeSnapshot Named(GraphNodeSnapshot output, string name) => output with
    {
        Parameters = (output.Parameters ?? []).Where(p => p.Id != "name")
            .Append(new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement(name))).ToArray()
    };

    private static int Count(byte[] haystack, byte[] needle)
    {
        var count = 0;
        for (var index = haystack.AsSpan().IndexOf(needle); index >= 0;)
        {
            count++;
            var next = haystack.AsSpan(index + 1).IndexOf(needle);
            index = next < 0 ? -1 : index + 1 + next;
        }
        return count;
    }

    private static void Dependencies(GraphSnapshot hard, PointSetLibraryAsset asset)
    {
        var entries = PackageDependency.From(hard, null);
        Require(entries.Any(entry => entry.Kind == PackageDependencyKind.Library && entry.Id == asset.Id &&
            entry.Strength == LiberaFx.Models.Dependencies.DependencyStrength.Hard), "A hard reader lists the library as a hard entry.");
        var soft = PackageDependency.From(SetLoad(hard, "soft"), null);
        Require(soft.Any(entry => entry.Kind == PackageDependencyKind.Library && entry.Id == asset.Id &&
            entry.Strength == LiberaFx.Models.Dependencies.DependencyStrength.Soft), "A soft reader lists the library as a soft entry.");
    }

    private static void Native(GraphSnapshot graph, GraphSnapshot hard, PointSetLibraryAsset asset)
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var count = Export<CountParticles>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            var register = Export<Register>("libera_library_register");
            var unregister = Export<Unregister>("libera_library_unregister");
            var system = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToByteArray(true);

            float[] Positions(byte[] bytes)
            {
                Require(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host) == 0, "The host starts.");
                var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    Require(advance(host, 0, 0) == 0, "The host advances.");
                    Require(count(host, system, out var alive) == 0 && alive > 0, "The burst spawns.");
                    var values = new List<float>();
                    for (uint index = 0; index < alive; index++)
                    {
                        Require(particle(host, system, index, memory) == 0, "Particle read.");
                        for (var lane = 0; lane < 3; lane++) values.Add((float)CpuParticleSnapshotLayout.Lane(memory, lane));
                    }
                    return [.. values];
                }
                finally { Marshal.FreeHGlobal(memory); release(host); }
            }

            var own = Positions(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            var fromLibrary = Positions(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(hard)));
            Require(own.SequenceEqual(fromLibrary), "A hard library set gives the same particles as the effect's own set.");
            // Soft: NOT_READY (7) until the library file is registered; the same particles once it is.
            var soft = SpawnableGroupPackage.Compile(SetLoad(hard, "soft"));
            var softBytes = SpawnableGroupPackageBinary.Serialize(soft);
            Require(create(softBytes, (ulong)softBytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out _) == 7,
                "An instance does not start before its soft library is registered.");
            var file = PointSetLibrary.WriteContainer(asset.Id, asset.Name, asset.Revision, soft.PointSetLibraries[0].Payload);
            var key = new byte[16];
            Require(register(file, (ulong)file.Length, key) == 0 && key.SequenceEqual(soft.PointSetLibraries[0].Key), "Register gives the content key.");
            Require(Positions(softBytes).SequenceEqual(own), "Registered, the soft library gives the same particles.");
            Require(unregister(key) == 0 && unregister(key) != 0, "Unregister undoes one registration.");
            Require(create(softBytes, (ulong)softBytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out _) == 7,
                "Unregistered, new instances wait again.");
            var corrupt = (byte[])file.Clone();
            corrupt[0] = (byte)'X';
            Require(register(corrupt, (ulong)corrupt.Length, key) == 2, "A damaged library file is refused.");
        }
        finally { NativeLibrary.Free(library); }
    }

    // Save as Point Set library, Use library, Make local in an Attribute graph: one undoable edit each, same compiled set.
    private static void EditorFlow(GraphSnapshot effect)
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT") is not { Length: > 0 } data) return;
        var store = PointSetLibrary.Store(Path.Combine(Path.GetFullPath(data), "points-library-" + Guid.NewGuid().ToString("N")));
        var graph = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager()) { AutoDestroyWhenIdle = false };
        graph.History.Execute(new LiberaFx.Models.Commands.ReplaceGraphSnapshotCommand(graph, graph.CreateSnapshot(), effect));
        Require(graph.EnterLayer(GraphLayer.Attribute), "The Attribute graph opens.");
        var own = PointSetTable.Extract(graph.CreateSnapshot()).Sets.Single();
        var output = graph.Nodes.Single(node => node.Definition.Kind.Value == PointSetTable.OutputKind);
        var before = graph.CreateSnapshot();
        var asset = graph.SavePointSetLibrary(output, "Shapes", store);
        var card = graph.Nodes.Single(node => node.Definition.Kind.Value == PointSetTable.ExternalPointsKind);
        Require(graph.PointSetLibraryLinkOf(card) is { Soft: false } link && link.Id == asset.Id && store.Exists(asset.Id),
            "Save as Point Set library writes the asset and reads it through External Points.");
        var saved = PointSetTable.Extract(graph.CreateSnapshot()).Sets.Single();
        Require(saved.ProceduralModel.SequenceEqual(own.ProceduralModel) && saved.Library?.Id == asset.Id, "The effect compiles the same set.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) && graph.History.Redo(),
            "Save as Point Set library is one undoable edit.");
        card = graph.Nodes.Single(node => node.Definition.Kind.Value == PointSetTable.ExternalPointsKind);
        graph.UsePointSetLibrary(card, asset, asset.Outputs[0], soft: true);
        Require(graph.PointSetLibraryLinkOf(graph.Nodes.Single(node => node.Id == card.Id))!.Soft, "Use library sets the load.");
        graph.MakePointSetLibraryLocal(graph.Nodes.Single(node => node.Id == card.Id));
        var local = graph.CreateSnapshot();
        Require(!local.Nodes.Any(PointSetLibrary.IsLibrary) && local.Nodes.All(node => PointSetLibrary.Use(node) is null),
            "Make local leaves the effect's own nodes.");
        var back = PointSetTable.Extract(graph.CreateSnapshot()).Sets.Single();
        Require(back.ProceduralModel.SequenceEqual(own.ProceduralModel) && back.Library is null, "Made local, the set is the effect's own again.");
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CountParticles(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Register(byte[] data, ulong bytes, byte[] key);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Unregister(byte[] key);
}
