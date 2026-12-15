using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Sprite;

// #215/#227 (docs/design/shared-libraries.md): the library store, Sprite Animation links and their compile-time
// resolution, and the package library block (content stored once, references expanded on read).
internal static class SharedLibraryTests
{
    private static void Require(bool value, string message) { if (!value) throw new InvalidOperationException(message); }

    private static void Throws<T>(Action action, string message) where T : Exception
    {
        try { action(); }
        catch (T) { return; }
        throw new InvalidOperationException(message);
    }

    internal static SpriteAnimationData Sequence(int cells, double fps)
    {
        var list = Enumerable.Range(0, cells).Select(index => new SpriteAnimationCell(Guid.NewGuid(), $"Cell {index}", index * 16, 0, 16, 16)).ToList();
        return new SpriteAnimationData
        {
            TextureWidth = 16 * cells, TextureHeight = 16, Fps = fps, Loop = true, Cells = list,
            Frames = list.Select(cell => new SpriteAnimationFrame(Guid.NewGuid(), cell.Id, 1)).ToList(),
            StartFrame = 0, EndFrame = cells - 1
        };
    }

    internal static GraphNodeSnapshot SpriteDraw(SpriteAnimationData animation, SpriteLibraryLink? link)
    {
        var definition = GraphNodeDefinition.All.First(d => CpuParticleSchema.Name(d.Kind) == "CpuParticleSpriteDraw");
        var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Sprite", 0, 0, definition.PortType, definition.PortCategory, Parameters: []);
        return SpriteAnimationLibrary.WithLink(node, link, animation, null);
    }

    public static void Run()
    {
        var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT") is { Length: > 0 } data
            ? Path.Combine(Path.GetFullPath(data), "shared-libraries-" + Guid.NewGuid().ToString("N"))
            : throw new ArgumentException("Set an isolated LIBERAFX_DATA_ROOT.");
        Store(root);
        Resolution(root);
        PackageBlock();
        Console.WriteLine("Shared library checks passed.");
    }

    private static void Store(string root)
    {
        var store = SpriteAnimationLibrary.Store(root);
        var created = store.Create(SpriteAnimationLibrary.New("Fire flap", Sequence(4, 12), null));
        Require(File.Exists(Path.Combine(root, created.Id.ToString("N") + SpriteAnimationLibrary.FileExtension)),
            "A library asset is one file named by its ID.");
        var saved = store.Save(created with { Name = "Fire flap", Animation = Sequence(6, 24) }, 1);
        Require(saved.Revision == 2 && store.Load(created.Id).Animation!.Frames.Count == 6, "Save writes the next revision.");
        Require(store.LoadRevision(created.Id, 1).Animation!.Frames.Count == 4, "The previous revision is archived.");
        Throws<InvalidOperationException>(() => store.Save(saved, 1), "A save against an old revision is refused.");
        store.SetLocked(created.Id, true);
        Throws<InvalidOperationException>(() => store.Save(saved, 2), "A locked asset is read-only.");
        store.SetLocked(created.Id, false);
        Throws<InvalidDataException>(() => store.Create(SpriteAnimationLibrary.New("Both", Sequence(2, 8), new SpriteCompositionData())),
            "An asset holds a sequence or a composition, not both.");
        var assets = store.LoadAll(out var warnings);
        Require(assets.Count == 1 && warnings.Count == 0, "LoadAll lists the asset (archives and locks are not assets).");
    }

    private static void Resolution(string root)
    {
        var store = SpriteAnimationLibrary.Store(root);
        var asset = store.Create(SpriteAnimationLibrary.New("Hit ring", Sequence(3, 10), null));
        var updated = store.Save(asset with { Animation = Sequence(5, 30) }, 1);
        // The renderer still holds revision 1's copy; compilation takes the latest revision.
        var draw = SpriteDraw(asset.Animation!, new(asset.Id, 1));
        var local = SpriteDraw(Sequence(2, 8), null);
        var graph = new GraphSnapshot([draw, local], []);
        var references = SpriteAnimationLibrary.References(graph).ToArray();
        Require(references.Length == 1 && references[0].NodeId == draw.Id && references[0].Link.Id == asset.Id,
            "Only the linked renderer is a library reference.");
        var resolved = SpriteAnimationLibrary.Resolve(graph, SpriteAnimationLibrary.Loader([root]));
        var node = resolved.Nodes.Single(n => n.Id == draw.Id);
        var data = SpriteAnimationData.Deserialize(node.Parameters!.Single(p => p.Id == "spriteData").Value)!;
        Require(data.Frames.Count == 5 && data.Fps == 30 && SpriteAnimationLibrary.ReadLink(node.Parameters)!.Revision == updated.Revision,
            "A linked renderer compiles with the latest library revision.");
        Require(ReferenceEquals(resolved.Nodes.Single(n => n.Id == local.Id), local), "A local animation is left as it is.");
        Throws<InvalidDataException>(() => SpriteAnimationLibrary.Resolve(
                new GraphSnapshot([SpriteDraw(asset.Animation!, new(Guid.NewGuid(), 1))], []),
                SpriteAnimationLibrary.Loader([root])),
            "A missing library asset stops the build.");
        // #203: the link is a hard reference to the library asset, kept in the package's dependency table (kind 5).
        var table = PackageDependency.From(graph);
        Require(table.Count(item => item.Kind == PackageDependencyKind.Library) == 1 &&
            table.Single(item => item.Kind == PackageDependencyKind.Library) is { Strength: LiberaFx.Models.Dependencies.DependencyStrength.Hard } library &&
            library.Id == asset.Id && library.Category == LiberaFx.Models.Dependencies.DependencyChannelCategory.None,
            "A linked Sprite Animation is a hard library entry of the dependency table.");
        // Inside a container too.
        var containerDefinition = GraphNodeDefinition.All.First(d => CpuParticleSchema.IsContainer(d.Kind));
        var container = new GraphNodeSnapshot(Guid.NewGuid(), containerDefinition.Kind, "Particles", 0, 0,
            containerDefinition.PortType, containerDefinition.PortCategory, ChildGraph: graph);
        var nested = SpriteAnimationLibrary.Resolve(new GraphSnapshot([container], []), SpriteAnimationLibrary.Loader([root]));
        Require(SpriteAnimationData.Deserialize(nested.Nodes[0].ChildGraph!.Nodes.Single(n => n.Id == draw.Id).Parameters!
            .Single(p => p.Id == "spriteData").Value)!.Frames.Count == 5, "Links inside child graphs are resolved.");
    }

    private static void PackageBlock()
    {
        var timeline = ParticleSpriteAnimation.Compile(Sequence(4, 12), null)!;
        var animation = JsonSerializer.Serialize(timeline);
        var cpu = Encoding.UTF8.GetBytes($"{{\"type\":\"render_config\",\"cpuParticles\":[{{\"name\":\"spriteAnimation\",\"spriteAnimation\":{animation}}},{{\"spriteAnimation\" : {animation}}}]}}");
        var gpu = Encoding.UTF8.GetBytes($"{{\"version\":1,\"programs\":[{{\"rendererBindings\":[{{\"spriteAnimation\":{animation},\"note\":\"{{\\\"$library\\\":\\\"x\\\"}}\"}}]}}]}}");
        var collector = new SpawnableGroupPackageBinary.LibraryCollector();
        var cpuOut = collector.Extract(cpu);
        var gpuOut = collector.Extract(gpu);
        var entries = collector.Entries;
        Require(entries.Count == 1, "The same timeline in two renderers and two blobs is stored once.");
        Require(Encoding.UTF8.GetString(cpuOut).Split("{\"$library\":\"").Length == 3 && !Encoding.UTF8.GetString(cpuOut).Contains("\"values\""),
            "Every timeline becomes a reference.");
        Require(entries[0].Key.AsSpan().SequenceEqual(SpawnableGroupPackageBinary.LibraryKey(1, Encoding.UTF8.GetBytes(animation))),
            "The key is derived from the content.");
        var table = entries.ToDictionary(entry => Convert.ToHexString(entry.Key).ToLowerInvariant(), StringComparer.Ordinal);
        var used = new HashSet<string>(StringComparer.Ordinal);
        var cpuBack = SpawnableGroupPackageBinary.ExpandReferences(cpuOut, table, used);
        var gpuBack = SpawnableGroupPackageBinary.ExpandReferences(gpuOut, table, used);
        using (var expanded = JsonDocument.Parse(cpuBack))
            Require(expanded.RootElement.GetProperty("cpuParticles")[1].GetProperty("spriteAnimation").GetProperty("partCount").GetInt32() == 1,
                "Expansion gives the timeline back.");
        Require(gpuBack.AsSpan().SequenceEqual(gpu), "A string that looks like a reference is not one.");
        Require(Encoding.UTF8.GetString(cpuBack) == Encoding.UTF8.GetString(cpu).Replace("\"spriteAnimation\" : ", "\"spriteAnimation\" : "),
            "Expansion restores the original bytes.");
        Throws<InvalidDataException>(() => SpawnableGroupPackageBinary.ExpandReferences(
                Encoding.UTF8.GetBytes("{\"a\":{\"$library\":\"00000000000000000000000000000000\"}}"), table, used),
            "A reference to no entry is refused.");
    }
}
