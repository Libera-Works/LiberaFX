using System.Text.Json;
using Avalonia;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Sprite;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Converter.Cpu;
using ManagedSprite = LiberaFx.Unity.ParticleSpriteAnimation;

internal static class ParticleSpriteAnimationTests
{
    private static void Require(bool value, string message) { if (!value) throw new InvalidOperationException(message); }

    // A particle system with its static Emission graph set to rate per second and an initial burst.
    private static GraphNodeSnapshot WithEmission(GraphNodeSnapshot system, double rate, double burst)
    {
        var emission = ParticleEmission.Stage(system.ChildGraph)!;
        NodeParameterSnapshot[] Value(GraphNodeSnapshot n, string id, double value) =>
            [.. n.Parameters?.Where(p => p.Id != id) ?? [], new(id, "float", JsonSerializer.SerializeToElement(value))];
        var graph = emission.ChildGraph! with
        {
            Nodes = emission.ChildGraph!.Nodes.Select(n => CpuParticleSchema.Name(n.Kind) switch
            {
                "EmissionBurst" => n with { Parameters = Value(n, "value", burst) },
                "EmitterRate" => n with { Parameters = Value(n, "rate", rate) },
                _ => n
            }).ToArray()
        };
        var result = system with { ChildGraph = system.ChildGraph! with { Nodes = system.ChildGraph.Nodes
            .Select(n => n.Id != emission.Id ? n : n with { ChildGraph = graph }).ToArray() } };
        Require(ParticleEmission.TryStaticDefaults(result.ChildGraph, out var r, out var b) && r == rate && b == burst,
            "The fixture's Emission graph is the static default graph.");
        return result;
    }
    private static void Near(double actual, double expected) =>
        Require(Math.Abs(actual - expected) <= 1e-6, $"Expected {expected}, got {actual}.");

    private static void VerifyManagedParity()
    {
        // C-02 parity vectors (matching Core/tests/Renderer/Sprite/ParticleSpriteTests.cpp)
        double[] values =
        [
            10, 4, 3, 2, 7, 2, 64, 32, 1, 1, 0, 0,
            1, .25, 0, .5, .5, 32, 16, 1,
            4, 0, .5, .25, .5, 16, 16, 0,
            0, 0, 0, 0, 1, 1, 0, 0,
            4, 1, .5, Math.PI, 2, .5, 0, 0
        ];
        var clip = new ManagedSprite { version = 1, partCount = 1, values = values };
        clip.Validate();
        clip.ValidateGpuPrecision();
        Require(clip.TextureMatches(64, 32) && !clip.TextureMatches(32, 64), "Managed sprite texture dimensions mismatch.");
        var sample = clip.Sample(0, .05);
        Require(sample.cell == 1, "Managed first sprite frame not selected.");
        Near(sample.x, .125);
        Near(sample.y, .0625);
        Near(sample.rotation, Math.PI / 8);
        Near(sample.scaleX, .5625);
        Near(sample.scaleY, .46875);
        Require(clip.Sample(0, .1).cell == 0, "Managed frame boundary changed.");
        Require(clip.Sample(0, .4).cell == 1, "Managed loop boundary changed.");

        var badOffset = (double[])values.Clone();
        badOffset[2] = 100;
        try { new ManagedSprite { version = 1, partCount = 1, values = badOffset }.Validate(); throw new Exception("Out-of-bounds offset accepted."); }
        catch (InvalidOperationException) { }

        var nanData = (double[])values.Clone();
        nanData[28] = double.NaN;
        try { new ManagedSprite { version = 1, partCount = 1, values = nanData }.Validate(); throw new Exception("NaN accepted."); }
        catch (InvalidOperationException) { }

        try { clip.Sample(1, 0); throw new Exception("Invalid part accepted."); } catch (InvalidOperationException) { }
        try { clip.Sample(0, -1); throw new Exception("Negative age accepted."); } catch (InvalidOperationException) { }

        var nonLoop = (double[])values.Clone();
        nonLoop[8] = 0;
        var held = new ManagedSprite { version = 1, partCount = 1, values = nonLoop }.Sample(0, 100);
        Require(held.cell == 0, "Non-loop final frame not held.");
        Near(held.x, 1);
        Near(held.rotation, Math.PI);

        var plain = (double[])nonLoop.Clone();
        plain[9] = 0;
        var plainSample = new ManagedSprite { version = 1, partCount = 1, values = plain }.Sample(0, 0);
        Near(plainSample.scaleX, 1);
        Near(plainSample.scaleY, 1);
        Near(plainSample.x, 0);

        new ManagedSprite { version = 1, partCount = 0, values = [] }.Validate();
        try { new ManagedSprite { version = 1, partCount = 33, values = new double[33 * 12] }.Validate(); throw new Exception("33 parts accepted."); }
        catch (InvalidOperationException) { }
    }

    // #227 (shared-libraries.md §6): Save as library links the renderer; an edit saves the next revision; other documents'
    // copies follow; Make local keeps the copy; Use links an existing asset; every step is one undoable edit.
    private static void LibraryFlow(GraphWorkspaceViewModel graph, GraphNodeViewModel node, bool layered)
    {
        var data = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT") is { Length: > 0 } root ? root
            : throw new InvalidOperationException("Set an isolated absolute LIBERAFX_DATA_ROOT: the animation library is saved there.");
        var store = SpriteAnimationLibrary.Store(Path.Combine(Path.GetFullPath(data), "sprite-library-" + Guid.NewGuid().ToString("N")));
        Require(ParticleSpriteAuthoring.ReadLink(node) is null, "A renderer starts with a local animation.");
        var local = graph.CreateSnapshot();
        var asset = ParticleSpriteAuthoring.SaveAsLibrary(graph, node, store, "Shared flap");
        node = graph.GetNode(node.Id);
        Require(ParticleSpriteAuthoring.ReadLink(node) == new SpriteLibraryLink(asset.Id, 1) &&
            (layered ? asset.Composition is not null : asset.Animation is not null), "Save as library links the renderer to the new asset.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(local, graph.CreateSnapshot()) && graph.History.Redo(),
            "Save as library is one undoable edit.");
        node = graph.GetNode(node.Id);
        // A second document holding revision 1 follows the asset once it changes.
        var other = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        other.History.Execute(new ReplaceGraphSnapshotCommand(other, other.CreateSnapshot(), graph.CreateSnapshot()));
        var edited = layered ? asset with { Composition = asset.Composition! with { Fps = 9 } } : asset with { Animation = asset.Animation! with { Fps = 9 } };
        var revision = store.Save(edited, 1);
        var missing = ParticleSpriteAuthoring.RefreshCopies(other, id => store.Exists(id) ? store.Load(id) : null);
        var followed = ParticleSpriteAuthoring.Read(other.GetNode(node.Id));
        Require(missing.Count == 0 && (layered ? followed.Composition!.Fps : followed.Animation!.Fps) == 9 &&
            ParticleSpriteAuthoring.ReadLink(other.GetNode(node.Id))!.Revision == revision.Revision,
            "An open document's copy follows the library asset.");
        ParticleSpriteAuthoring.RefreshCopies(graph, id => store.Exists(id) ? store.Load(id) : null);
        node = graph.GetNode(node.Id);
        var next = ParticleSpriteAuthoring.SaveLinkedRevision(graph, graph.GetNode(node.Id), store)!;
        Require(next.Revision == 3 && ParticleSpriteAuthoring.ReadLink(graph.GetNode(node.Id))!.Revision == 3,
            "An edit of a linked renderer is saved as the next revision.");
        ParticleSpriteAuthoring.MakeLocal(graph, graph.GetNode(node.Id));
        var kept = ParticleSpriteAuthoring.Read(graph.GetNode(node.Id));
        Require(ParticleSpriteAuthoring.ReadLink(graph.GetNode(node.Id)) is null &&
            (layered ? kept.Composition!.Fps : kept.Animation!.Fps) == 9, "Make local keeps the copy.");
        ParticleSpriteAuthoring.UseLibrary(graph, graph.GetNode(node.Id), store.Load(asset.Id));
        Require(ParticleSpriteAuthoring.ReadLink(graph.GetNode(node.Id))!.Revision == 3, "Use library links an existing asset.");
        var package = SpawnableGroupPackage.Compile(graph.CreateSnapshot());
        Require(package.Dependencies.Any(item => item.Kind == PackageDependencyKind.Library && item.Id == asset.Id),
            "A linked renderer's package lists its library asset.");
    }

    public static void Run(string? directory)
    {
        VerifyManagedParity();
        if (directory is not null && (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory)))
            throw new ArgumentException("Use a new absolute isolated fixture directory.");
        if (directory is not null) Directory.CreateDirectory(directory);
        var a = new SpriteAnimationCell(Guid.NewGuid(), "Red", 0, 0, 24, 16);
        var b = new SpriteAnimationCell(Guid.NewGuid(), "Blue", 24, 0, 16, 32);
        var c = new SpriteAnimationCell(Guid.NewGuid(), "Gold", 40, 0, 24, 24);
        SpriteAnimationFrame Frame(SpriteAnimationCell cell, double duration) => new(Guid.NewGuid(), cell.Id, duration);
        var sequence = new SpriteAnimationData
        {
            TextureWidth = 64,
            TextureHeight = 32,
            Fps = 4,
            Loop = false,
            Cells = [a, b, c],
            Frames = [Frame(c, .5), Frame(a, 1.5), Frame(b, 1), Frame(a, 1)],
            StartFrame = 1,
            EndFrame = 3
        };
        var composition = new SpriteCompositionData
        {
            TextureWidth = 64,
            TextureHeight = 32,
            Fps = 4,
            Loop = true,
            Cells = [a, b, c],
            Tracks = [new() { Id=Guid.NewGuid(),Name="Back",Frames=[Frame(a,1),Frame(b,2)] },
                new() {Id=Guid.NewGuid(),Name="Hidden",Visible=false},
                new() {Id=Guid.NewGuid(),Name="Front",Frames=[Frame(c,4)],Keys=[
                    new(Guid.NewGuid(),0,-16,8,0,1,1),new(Guid.NewGuid(),2,16,-8,90,-1,.5)]}]
        };
        var asset = new EngineAsset("/Game/LiberaTests/ParticleSpriteAtlas.ParticleSpriteAtlas", "Particle sprite atlas", "texture", "Unreal");
        foreach (var layered in new[] { false, true })
        {
            var compiled = ParticleSpriteAnimation.Compile(layered ? null : sequence, layered ? composition : null)!;
            compiled.ValidateGpuPrecision();
            var managed = new ManagedSprite { version = compiled.Version, partCount = compiled.PartCount, values = compiled.Values };
            managed.Validate(); managed.ValidateGpuPrecision();
            Require(managed.partCount == (layered ? 2 : 1), "Hidden tracks changed part order/count.");
            for (var part = 0; part < managed.partCount; ++part)
                foreach (var time in new[] { 0, .0625, .125, .25, .375, .5, .75, 1, 1.25, 2, 8 })
                {
                    var expected = Expected(part, time, layered);
                    var actual = managed.Sample(part, time);
                    Require(actual.cell == expected.Cell && Math.Abs(actual.u - expected.Values[0]) < 1e-12 &&
                        Math.Abs(actual.x - expected.Values[4]) < 1e-12 && Math.Abs(actual.y - expected.Values[5]) < 1e-12 &&
                        Math.Abs(actual.rotation - expected.Values[6]) < 1e-12 && Math.Abs(actual.scaleX - expected.Values[7]) < 1e-12 &&
                        Math.Abs(actual.scaleY - expected.Values[8]) < 1e-12, "Authored frame/pose and prepared managed playback differ.");
                }
            if (directory is not null)
            {
                using var writer = new BinaryWriter(File.Create(Path.Combine(directory, layered ? "composition.bin" : "sequence.bin")));
                writer.Write((uint)compiled.PartCount); writer.Write((uint)compiled.Values.Length);
                foreach (var value in compiled.Values) writer.Write(value);
                var times = new[] { 0, .0625, .125, .25, .375, .5, .75, 1, 1.25, 2, 8 };
                writer.Write((uint)(managed.partCount * times.Length));
                for (var part = 0; part < managed.partCount; ++part)
                    foreach (var time in times)
                    {
                        var expected = Expected(part, time, layered);
                        writer.Write((uint)part); writer.Write(time); writer.Write(expected.Cell);
                        foreach (var value in expected.Values) writer.Write(value);
                    }
            }
            foreach (var gpu in new[] { false, true })
            {
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
                var node = gpu ? GpuParticleEditorService.Create(graph) : graph.CreateNode(
                    graph.AvailableNodeDefinitions.Single(d => d.TypeName == "CpuParticle").Kind);
                if (gpu)
                {
                    var state = GpuParticleEditorService.ReadState(node);
                    var program = LiberaFx.Converter.Gpu.GpuSamples.CreateEmitter(32) with
                    {
                        SpawnRate = 1,
                        Kernels = [
                        LiberaFx.Converter.Gpu.GpuDsl.Compile("@Position=emitterPosition; @Velocity=float3(0,0,0); @Lifetime=5; @Size=float2(0.8,0.4); @Color=float4(1,1,1,1);","spawn",LiberaFx.Converter.Gpu.KernelStage.Spawn),
                        LiberaFx.Converter.Gpu.GpuDsl.Compile("@Position+=@Velocity*dt; @Color=float4(1,1,1,1);","update",LiberaFx.Converter.Gpu.KernelStage.Update)]
                    };
                    var parameters = new[] {new NodeParameterSnapshot(GpuParticleEditorService.ParameterId,"gpuState",
                        JsonSerializer.SerializeToElement(state with {Program=program},GpuParticleEditorService.Json))};
                    graph.History.Execute(new SetNodeParametersCommand(node, node.Parameters, parameters, "Probe program"));
                    // The Emission graph drives GPU spawning too: one particle per second, no start burst.
                    var gpuSnapshot = graph.CreateSnapshot();
                    var gpuRoot = gpuSnapshot.Nodes.Single();
                    graph.History.Execute(new ReplaceGraphSnapshotCommand(graph, gpuSnapshot,
                        gpuSnapshot with { Nodes = [WithEmission(gpuRoot, 1, 0)] }));
                    node = graph.GetNode(gpuRoot.Id);
                }
                else
                {
                    var snapshot = graph.CreateSnapshot();
                    var cpuRoot = snapshot.Nodes.Single();
                    var spawn = cpuRoot.ChildGraph!.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleSpawn");
                    var spawnOut = spawn.ChildGraph!.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleAttributesOutput");
                    GraphNodeSnapshot Const(string kind, string type, object value)
                    {
                        var d = graph.AvailableNodeDefinitions.Single(d => d.TypeName == kind);
                        return new(Guid.NewGuid(), d.Kind, kind, 0, 0, d.PortType, d.PortCategory,
                            Parameters: [new("value", type, JsonSerializer.SerializeToElement(value))]);
                    }
                    var vel = Const("FloatX3", "vector3", new[] { 0d, 0, 0 });
                    var life = Const("Float", "float", 5d);
                    var size = Const("FloatX2", "vector2", new[] { .8, .4 });
                    var stage = spawn.ChildGraph with
                    {
                        Nodes = [.. spawn.ChildGraph.Nodes, vel, life, size],
                        Connections =
                        [
                            .. spawn.ChildGraph.Connections.Where(c => !(c.TargetNodeId == spawnOut.Id && c.TargetPortId is "velocity" or "life" or "size")),
                            new(vel.Id, spawnOut.Id, "velocity"),
                            new(life.Id, spawnOut.Id, "life"),
                            new(size.Id, spawnOut.Id, "size")
                        ]
                    };
                    var changed = cpuRoot with
                    {
                        Parameters = [new("capacity","int",JsonSerializer.SerializeToElement(32)),
                        new("rate","float",JsonSerializer.SerializeToElement(0d)),new("burst","int",JsonSerializer.SerializeToElement(1))],
                        ChildGraph = cpuRoot.ChildGraph with { Nodes = cpuRoot.ChildGraph.Nodes.Select(n => n.Id != spawn.Id ? n : n with { ChildGraph = stage }).ToArray() }
                    };
                    // The Emission graph drives CPU spawning: one particle at start, no continuous rate.
                    changed = WithEmission(changed, 0, 1);
                    // The sprite holds still in front of the camera: no default gravity.
                    changed = changed with { ChildGraph = changed.ChildGraph! with { Nodes = changed.ChildGraph.Nodes
                        .Select(n => CpuParticleSchema.Name(n.Kind) != "CpuParticleUpdate" ? n : n with { ChildGraph = n.ChildGraph! with
                        {
                            Nodes = n.ChildGraph!.Nodes.Select(m => CpuParticleSchema.Name(m.Kind) != "CpuParticleIntegrateMotion" ? m : m with
                            {
                                Parameters = [.. m.Parameters?.Where(p => p.Id != "acceleration") ?? [],
                                    new("acceleration", "vector3", JsonSerializer.SerializeToElement(new double[] { 0, 0, 0 }))]
                            }).ToArray()
                        } }).ToArray() } };
                    Require(ParticleEmission.TryStaticDefaults(changed.ChildGraph, out var fixtureRate, out var fixtureBurst) &&
                        fixtureRate == 0 && fixtureBurst == 1, "The CPU sprite fixture emits one particle at start.");
                    graph.History.Execute(new ReplaceGraphSnapshotCommand(graph, snapshot, snapshot with { Nodes = [changed] }));
                    node = graph.GetNode(cpuRoot.Id);
                }
                var before = graph.CreateSnapshot();
                if (layered) SpriteCompositionAuthoring.Apply(graph, node, asset, composition);
                else SpriteEditorAuthoring.Apply(graph, node, asset, new(4, 1, sequence.Fps, 0, true), sequence);
                var id = node.Id; node = graph.GetNode(id);
                var after = graph.CreateSnapshot();
                var restored = JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(after))!;
                Require(GraphSnapshot.ContentEquals(after, restored), "Particle sprite document did not roundtrip.");
                Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
                    graph.History.Redo() && GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "Particle sprite edit was not atomic/undoable.");
                var saved = ParticleSpriteAuthoring.Read(graph.GetNode(id));
                Require(saved.Path == asset.Path && (layered ? saved.Composition?.Tracks.Count == 3 : saved.Animation?.StartFrame == 1), "Particle Sprite editor reload lost its source settings.");
                var package = SpawnableGroupPackage.Compile(restored);
                // #227: the timeline is stored once in the package's library block and expanded again on read.
                var packed = SpawnableGroupPackageBinary.Serialize(package);
                var unpacked = SpawnableGroupPackageBinary.Deserialize(packed);
                Require(SpawnablePackageBinaryTests.SameRender(unpacked.RootRenderConfiguration, package.RootRenderConfiguration) &&
                    SpawnablePackageBinaryTests.SameGpu(unpacked.RootGpuContainers, unpacked.RootGpuPrograms, package.RootGpuContainers, package.RootGpuPrograms) &&
                    packed.AsSpan().Count(System.Runtime.InteropServices.MemoryMarshal.AsBytes(compiled.Values.ToArray().AsSpan())) == 1,
                    "The sprite timeline goes through the package library block and comes back unchanged.");
                using var json = JsonDocument.Parse(gpu ? package.RootGpuPrograms : package.RootRenderConfiguration);
                var root = json.RootElement;
                var animation = gpu ? root.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0].GetProperty("spriteAnimation")
                    : root.GetProperty("cpuParticles")[0].GetProperty("spriteAnimation");
                Require((!gpu || root.GetProperty("version").GetInt32() == 1) &&
                    animation.GetProperty("partCount").GetInt32() == compiled.PartCount &&
                    animation.GetProperty("values").EnumerateArray().Select(x => x.GetDouble()).SequenceEqual(compiled.Values),
                    "CPU/GPU sprite package does not contain the same authored playback data.");
                if (directory is not null)
                {
                    var name = $"{(gpu ? "gpu" : "cpu")}-{(layered ? "composition" : "sequence")}";
                    File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(package));
                    if (gpu)
                    {
                        using var programs = JsonDocument.Parse(package.RootGpuPrograms);
                        File.WriteAllBytes(Path.Combine(directory, name + ".lfxgpu"),
                            LiberaFx.Tests.UnityGpuFixtureExport.Bundle(programs.RootElement.GetProperty("programs")[0].GetProperty("delivery")));
                    }
                    else File.WriteAllBytes(Path.Combine(directory, name + ".lfdr"), SpawnableGroupPackageBinary.DrawBlock(package.RootRenderConfiguration));
                }
                if (gpu)
                {
                    var flow = GpuParticleEditorService.ReadState(graph.GetNode(id)).Program.Flow.Single(f => f.Kind == LiberaFx.Converter.Gpu.FlowKind.RenderSprite);
                    // Sprite data stays on the GPU Sprite renderer; the texture went into the wired material.
                    Require(GpuParticleEditorService.ReadState(graph.GetNode(id)).RendererSettings[flow.Id].Renderer == GpuSpriteRenderer.Sprite &&
                        GpuRenderGraph.Renderer(graph.GetNode(id).ChildGraph, flow.Id)?.Kind == GpuRenderGraph.SpriteRendererKind,
                        "Applying a sprite animation keeps the GPU Sprite renderer.");
                    GpuParticleEditorService.Apply(graph, id, [new() { Action = "renderer", NodeId = flow.Id, SizeScale = 2 }]);
                    var disabled = GpuParticleEditorService.ReadState(graph.GetNode(id)).RendererSettings[flow.Id];
                    Require(layered ? disabled.SpriteComposition is not null : disabled.SpriteAnimation is not null,
                        "Changing GPU renderer settings discarded the authored animation.");
                    var legacyPackage = SpawnableGroupPackage.Compile(graph.CreateSnapshot());
                    using (var legacy = JsonDocument.Parse(legacyPackage.RootGpuPrograms))
                    {
                        var renderer = legacy.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0];
                        Require(renderer.GetProperty("material").GetString() == "builtin:engine-material" &&
                            renderer.GetProperty("textures")[0].GetProperty("path").GetString() == asset.Path,
                            "The GPU sprite must draw with its material, which holds the sprite texture.");
                    }
                    if (directory is not null && !layered)
                        File.WriteAllBytes(Path.Combine(directory, "gpu-disabled.lfxp"), SpawnableGroupPackageBinary.Serialize(legacyPackage));
                    Require(graph.History.Undo() && GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "GPU animation toggle did not undo.");
                }
                LibraryFlow(graph, graph.GetNode(id), layered);
            }
        }
        var hidden = ParticleSpriteAnimation.Compile(null, composition with { Tracks = composition.Tracks.Select(t => t with { Visible = false }).ToList() })!;
        Require(hidden.PartCount == 0 && hidden.Values.Length == 0, "All-hidden composition must render nothing.");
        var tiny = ParticleSpriteAnimation.Compile(sequence with { Frames = [Frame(a, 1_000_000), Frame(b, 1e-9)], StartFrame = 0, EndFrame = 1 }, null)!;
        try { tiny.ValidateGpuPrecision(); throw new Exception("GPU collapsed frame times were accepted."); } catch (InvalidDataException) { }
        var main = new MainViewModel();
        try
        {
            var graph = main.ActiveDocument!.Workspace;
            var source = SpriteEditorAuthoring.Apply(graph, null, asset, new(4, 1, sequence.Fps, 0, true), sequence);
            graph.SelectNode(source);
            using var editor = new SpriteEditorViewModel(main);
            editor.Catalog.SelectedAsset = asset;
            var cpu = graph.CreateNode(graph.AvailableNodeDefinitions.Single(d => d.TypeName == "CpuParticle").Kind);
            graph.SelectNode(cpu);
            editor.Apply(true);
            Require(ParticleSpriteAuthoring.Read(graph.GetNode(cpu.Id)).Animation?.Frames.Count == 4,
                "Sprite editor retained draft could not apply to a selected CPU particle.");
            var gpu = GpuParticleEditorService.Create(graph); graph.SelectNode(gpu);
            editor.Apply(true);
            Require(ParticleSpriteAuthoring.Read(graph.GetNode(gpu.Id)).Animation?.StartFrame == 1,
                "Sprite editor retained draft could not apply to a selected GPU particle.");
            editor.LoadSelected();
            Require(editor.Frames.Count == 4 && editor.Cells.Count == 3, "Sprite editor could not load particle settings.");
        }
        finally { main.DisposeStorageFiles(); }
        if (directory is not null)
        {
            using var image = new WriteableBitmap(new PixelSize(64, 32), new Vector(96, 96), PixelFormat.Bgra8888, AlphaFormat.Premul);
            using (var locked = image.Lock())
            {
                var pixels = new byte[locked.RowBytes * 32];
                foreach (var (cell, color) in new[] { (a, new byte[] { 0, 0, 255, 255 }), (b, new byte[] { 255, 0, 0, 255 }), (c, new byte[] { 0, 255, 255, 255 }) })
                    for (var y = cell.Y; y < cell.Y + cell.Height; ++y)
                        for (var x = cell.X; x < cell.X + cell.Width; ++x) Array.Copy(color, 0, pixels, y * locked.RowBytes + x * 4, 4);
                System.Runtime.InteropServices.Marshal.Copy(pixels, 0, locked.Address, pixels.Length);
            }
            image.Save(Path.Combine(directory, "atlas.png"), PngBitmapEncoderOptions.Default);
        }
        Console.WriteLine("CPU/GPU Sprite editor sequence/composition: timing, authored poses, atomic edits, reload and package parity passed.");

        (uint Cell, double[] Values) Expected(int part, double time, bool layered)
        {
            var cells = sequence.Cells;
            SpriteAnimationFrame frame; var pose = new SpritePose(0, 0, 0, 1, 1);
            if (!layered) frame = sequence.FrameAt(-1, time, true);
            else
            {
                var track = composition.Tracks.Where(t => t.Visible).ElementAt(part);
                var ticks = composition.SampleFrame(time); var cursor = ticks;
                frame = track.Frames[^1];
                foreach (var candidate in track.Frames) { if (cursor < candidate.DurationFrames) { frame = candidate; break; } cursor -= candidate.DurationFrames; }
                pose = track.PoseAt(ticks);
            }
            var cell = cells.Single(x => x.Id == frame.CellId);
            var uv = sequence.UvRect(cell);
            return ((uint)cells.IndexOf(cell), [..uv,layered ? pose.X/64 : 0,layered ? pose.Y/32 : 0,
                layered ? pose.RotationDegrees*Math.PI/180 : 0,layered ? uv[2]*pose.ScaleX : 1,layered ? uv[3]*pose.ScaleY : 1]);
        }
    }
}
