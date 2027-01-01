using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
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
        foreach (var point in new[] { 1, 2 }) SaveThatFails(root, point);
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

    // Groups and the other kinds keep the same promises: the first file of a save is the archive, the second one the asset.
    private static void SaveThatFails(string root, int failing)
    {
        root = Path.Combine(root, "failing-" + failing);
        var sprites = SpriteAnimationLibrary.Store(root);
        var sprite = sprites.Create(SpriteAnimationLibrary.New("Flap", Sequence(4, 12), null));
        Check(sprites.PathFor(sprite.Id), () => sprites.Save(sprite with { Animation = Sequence(6, 24) }, 1).Revision, () => sprites.LoadRevision(sprite.Id, 1).Animation!.Frames.Count == 4);
        // With a curve, whose keys have new ids after each reading.
        var groups = new GroupAssetLibrary(root);
        var graph = new GraphSnapshot([new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.FloatFCurve, "Curve", 0, 0, "Float", GraphPortCategory.Parameter)
            { Curve = FCurve.CreateDefault() }], []);
        var group = groups.Create("Curve", graph);
        Check(groups.PathFor(group.Id), () => groups.Save(group.Id, 1, "Curve", graph).Revision, () => groups.LoadRevision(group.Id, 1).Graph.Nodes.Count == 1);

        void Check(string path, Func<long> save, Func<bool> archived)
        {
            var old = File.ReadAllBytes(path);
            var archive = Path.Combine(root, ".versions", Path.GetFileNameWithoutExtension(path), "1" + Path.GetExtension(path));
            var writes = 0;
            WholeFile.Writing = (stream, bytes) =>
            {
                stream.Write(bytes.AsSpan(0, ++writes == failing ? bytes.Length / 2 : bytes.Length));
                if (writes == failing) throw new IOException("full");
            };
            try { Throws<IOException>(() => save(), "The error of the write is told."); }
            finally { WholeFile.Writing = null; }
            Require(File.ReadAllBytes(path).AsSpan().SequenceEqual(old) && File.Exists(archive) == (failing == 2), "The asset is whole after a save that failed.");
            Require(!Directory.EnumerateFiles(root, "*.tmp", SearchOption.AllDirectories).Any(), "Nothing is left of it.");
            Require(save() == 2 && archived(), "The next save succeeds.");

            // The asset came back from another history: its revision 1 is not the archived one, which must stay.
            var kept = File.ReadAllBytes(archive);
            File.WriteAllText(path, System.Text.Encoding.UTF8.GetString(old).Replace("\"Curve\"", "\"Other\"").Replace("\"Flap\"", "\"Other\""));
            Throws<InvalidDataException>(() => save(), "A revision that is archived with another content is refused.");
            Require(File.ReadAllBytes(archive).AsSpan().SequenceEqual(kept), "The archived revision stays.");
        }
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
        var render = Encoding.UTF8.GetBytes($$"""{"type":"render_config","nodes":[],"cpuParticles":[{"nodeId":"{{Guid.NewGuid()}}","material":"{\"$library\":\"x\"}","spriteAnimation":{{animation}}},{"nodeId":"{{Guid.NewGuid()}}","spriteAnimation":{{animation}}}]}""");
        var numbers = System.Runtime.InteropServices.MemoryMarshal.AsBytes(timeline.Values.ToArray().AsSpan()).ToArray();
        var package = SpawnableGroupPackage.Compile(new GraphSnapshot([], [])) with { RootRenderConfiguration = render };
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        Require(bytes.AsSpan().Count(numbers) == 1 && bytes.AsSpan().IndexOf(SpawnableGroupPackageBinary.LibraryKey(4, numbers)) is > 0,
            "The same timeline in two renderers is stored once, under the key of its content.");
        var back = SpawnableGroupPackageBinary.Deserialize(bytes).RootRenderConfiguration;
        using (var expanded = JsonDocument.Parse(back))
            Require(expanded.RootElement.GetProperty("cpuParticles").EnumerateArray().All(item => item.GetProperty("spriteAnimation").GetProperty("values").EnumerateArray()
                .Select(value => value.GetDouble()).SequenceEqual(timeline.Values)), "Loading gives the timeline back.");
        Require(SpawnablePackageBinaryTests.SameRender(back, render), "A text that looks like an old reference is not one, and the rest is as it was.");
        var damaged = bytes.ToArray();
        damaged[damaged.AsSpan().IndexOf(numbers)] ^= 1;
        Throws<InvalidDataException>(() => SpawnableGroupPackageBinary.Deserialize(damaged), "An entry whose content is not that of its key is refused.");
    }
}
