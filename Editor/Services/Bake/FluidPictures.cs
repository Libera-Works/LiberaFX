using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.Bake;

public enum FluidPictureView { Front, Side, Top }

public sealed record FluidPictureRequest(Guid Fluid, PictureSequenceSettings Settings, string Folder, bool Replace = false,
    FluidPictureView? View = null, uint Seed = 1);

/// <param name="MovedToOrigin">World Field forces push this fluid and its Draw Matrix was left out: they push where the origin is.</param>
public sealed record FluidPictureResult(PictureSequenceResult Pictures, bool MovedToOrigin);

/// <summary>#400 (docs/design/fluid-images.md): one fluid of an effect, drawn by the connected engine and written as pictures.</summary>
public static class FluidPictures
{
    /// <summary>The views a fluid can be drawn from, the first one by itself. A Fluid 2D is flat: it has one side to look at.</summary>
    public static IReadOnlyList<FluidPictureView> Views(GraphNodeSnapshot fluid) =>
        GpuParticleEditorService.ReadState(fluid) switch
        {
            { Fluid3D: not null } => [FluidPictureView.Front, FluidPictureView.Side, FluidPictureView.Top],
            { Fluid2D.Model: Fluid2DModel.ShallowWater } => [FluidPictureView.Top],
            { Fluid2D: not null } => [FluidPictureView.Front],
            _ => throw new ArgumentException("Pictures are written from a Fluid 2D or a Fluid 3D.")
        };

    /// <summary>The light that is fixed in the pictures (#349). An engine draws a scene's light with the sun of its preview pictures.</summary>
    public static Fluid3DLightSource LitBy(GraphNodeSnapshot fluid) =>
        GpuParticleEditorService.ReadState(fluid).Fluid3D is { } volume && Fluid3DCompiler.Lit(volume) ? volume.Light!.Source : Fluid3DLightSource.None;

    /// <summary>The fluid's node, or why it can not be drawn.</summary>
    public static GraphNodeSnapshot Find(GraphSnapshot root, Guid fluid)
    {
        GraphNodeSnapshot? Search(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                if (node.Id == fluid)
                {
                    if (!GpuParticleEditorService.IsFluid(node.Kind)) throw new ArgumentException("Pictures are written from a Fluid 2D or a Fluid 3D.");
                    return node;
                }
                if (node.ChildGraph is { } child && Search(child) is { } found) return found;
            }
            return null;
        }
        return Search(root) ?? throw new ArgumentException("The effect has no such fluid.");
    }

    /// <summary>
    /// The effect with everything still running and only the fluid drawn, without its Draw Matrix: its box stands where
    /// <see cref="Box"/> looks. Renderers of CPU particles are left to <see cref="HiddenDraws"/>. A Spawnable Group around the
    /// fluid plays once, from the start of the effect and at its origin, whatever spawns it in the effect.
    /// </summary>
    public static GraphSnapshot Isolate(GraphSnapshot root, Guid fluid)
    {
        GraphSnapshot Alone(GraphSnapshot graph)
        {
            var gone = graph.Nodes.Where(node => RibbonRendererSchema.Is(node.Kind)).Select(node => node.Id).ToHashSet();
            gone.UnionWith(MatrixNodes(graph, fluid, "drawMatrix"));
            if (graph.Nodes.FirstOrDefault(node => node.Kind == GraphNodeKind.SpawnableGroup && Holds(node.ChildGraph, fluid)) is { } group)
            {
                gone.UnionWith(MatrixNodes(graph, group.Id, "instanceMatrix"));
                graph = PlayedOnce(graph, group.Id);
            }
            return graph with
            {
                Nodes = graph.Nodes.Where(node => !gone.Contains(node.Id)).Select(node => Shown(node.ChildGraph is { } child
                    ? node with { ChildGraph = Alone(child) } : node, node.Id == fluid)).ToArray(),
                Connections = graph.Connections.Where(edge => !gone.Contains(edge.SourceNodeId) && !gone.Contains(edge.TargetNodeId) &&
                    !(edge.TargetNodeId == fluid && edge.TargetPortId == "drawMatrix")).ToArray()
            };
        }
        return Alone(root);
    }

    private static bool Holds(GraphSnapshot? graph, Guid node) =>
        graph is not null && graph.Nodes.Any(item => item.Id == node || Holds(item.ChildGraph, node));

    private static GraphSnapshot PlayedOnce(GraphSnapshot graph, Guid group)
    {
        var start = graph.Nodes.FirstOrDefault(node => node.Kind.Value == "OnStart") ?? GraphDefaults.CreateEffect().Nodes.Single(node => node.Kind.Value == "OnStart");
        return graph with
        {
            Nodes = graph.Nodes.Any(node => node.Id == start.Id) ? graph.Nodes : [.. graph.Nodes, start],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != group || edge.TargetPortId is not (null or "spawn" or "instanceMatrix")),
                new GraphConnectionSnapshot(start.Id, group, "spawn", "then")]
        };
    }

    // What fed only a matrix that is left out goes with it: an Owner Matrix that is not wired would not compile there.
    private static HashSet<Guid> MatrixNodes(GraphSnapshot graph, Guid target, string port)
    {
        bool IsMatrix(GraphConnectionSnapshot edge) => edge.TargetNodeId == target && edge.TargetPortId == port;
        var gone = new HashSet<Guid>();
        var nodes = graph.Nodes.ToDictionary(node => node.Id);
        var open = new Queue<Guid>(graph.Connections.Where(IsMatrix).Select(edge => edge.SourceNodeId));
        while (open.TryDequeue(out var id))
        {
            if (!nodes.TryGetValue(id, out var node) || node.ChildGraph is not null || GpuParticleEditorService.IsGpu(node.Kind) ||
                graph.Connections.Any(edge => edge.SourceNodeId == id && !gone.Contains(edge.TargetNodeId) && !IsMatrix(edge))) continue;
            if (gone.Add(id))
                foreach (var edge in graph.Connections.Where(edge => edge.TargetNodeId == id)) open.Enqueue(edge.SourceNodeId);
        }
        return gone;
    }

    private static GraphNodeSnapshot Shown(GraphNodeSnapshot node, bool shown)
    {
        if (!GpuParticleEditorService.IsGpu(node.Kind)) return node;
        var state = GpuParticleEditorService.ReadState(node);
        if (state.Fluid2D is not null) return GpuParticleEditorService.WithState(node, state with { FluidAutomaticPlane = shown });
        if (shown) return node;
        if (state.Fluid3D is { } volume)
            return GpuParticleEditorService.WithState(node, state with { Fluid3D = volume with { Absorption = 0, Emission = 0, ColorA = 0, Foam = 0 } });
        return GpuParticleEditorService.WithState(node, state with
        {
            Program = state.Program with { Flow = state.Program.Flow.Where(flow => flow.Kind != FlowKind.RenderSprite).ToList() }
        });
    }

    /// <summary>The draws that the compiler leaves out: everything but GPU nodes, which <see cref="Isolate"/> has seen to.</summary>
    private static HashSet<Guid> HiddenDraws(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        (node.ChildGraph is { } child ? HiddenDraws(child) : []).Concat(
            PreviewVisibilityFilter.IsToggleable(node.Kind) && !GpuParticleEditorService.IsGpu(node.Kind) ? [node.Id] : Array.Empty<Guid>())).ToHashSet();

    /// <summary>What the pictures show: the side of the fluid's box, widened to the shape of the picture.</summary>
    public static PreviewPictureBox Box(GraphNodeSnapshot fluid, FluidPictureView view, int width, int height)
    {
        if (!Views(fluid).Contains(view)) throw new ArgumentException($"This fluid can only be drawn from: {string.Join(", ", Views(fluid))}.");
        var state = GpuParticleEditorService.ReadState(fluid);
        double x, y, z;
        double[] center;
        if (state.Fluid3D is { } volume)
        {
            (x, y, z) = (volume.DomainWidth, volume.DomainHeight, volume.DomainDepth);
            center = [x / 2, y / 2, z / 2]; // the box spans [0, size]; the plane of a Fluid 2D stands around the origin
        }
        else
        {
            var flat = state.Fluid2D!;
            var scale = state.FluidRenderer?.SizeScale ?? 1;
            var thick = 32 * scale * (flat.InitialWaterDepth ?? .25);
            (x, y, z) = flat.Model == Fluid2DModel.ShallowWater
                ? (flat.DomainWidth * scale, thick, flat.DomainHeight * scale) : (flat.DomainWidth * scale, flat.DomainHeight * scale, scale);
            center = [0, 0, 0];
        }
        var (wide, high, deep, forward, up) = view switch
        {
            FluidPictureView.Side => (z, y, x, new double[] { -1, 0, 0 }, new double[] { 0, 1, 0 }),
            FluidPictureView.Top => (x, z, y, new double[] { 0, -1, 0 }, new double[] { 0, 0, 1 }),
            _ => (x, y, z, new double[] { 0, 0, 1 }, new double[] { 0, 1, 0 })
        };
        var shownHeight = Math.Max(high, wide * height / width);
        return new(center, forward, up, shownHeight * width / height, shownHeight, deep);
    }

    /// <summary>The steps of 1/60 s at which the pictures are taken.</summary>
    public static int[] Steps(PictureSequenceSettings settings)
    {
        if (settings.FramesPerSecond > PreviewPictureSettings.FramesPerSecond)
            throw new ArgumentException($"{settings.FramesPerSecond:0.##} frames a second are more than the 60 steps a second of the simulation. Use fewer frames or a longer time.");
        return Enumerable.Range(0, settings.SourceFrames)
            .Select(index => (int)Math.Floor(settings.SourceTime(index) * PreviewPictureSettings.FramesPerSecond + 0.5 + 1e-6)).ToArray();
    }

    /// <summary>Draws and writes. The effect on show in the engine is not touched; a cancel leaves the folder as it was.</summary>
    public static async Task<FluidPictureResult> WriteAsync(GraphSnapshot effect, FluidPictureRequest request, PreviewAssetStore engine,
        Guid? clientId = null, IProgress<double>? progress = null, CancellationToken cancellation = default)
    {
        request.Settings.Validate();
        var steps = Steps(request.Settings);
        var fluid = Find(effect, request.Fluid);
        var box = Box(fluid, request.View ?? Views(fluid)[0], request.Settings.Width, request.Settings.Height);
        var settings = request.Settings with { WidthMetres = box.Width, HeightMetres = box.Height };
        var writer = new PictureSequenceWriter(settings);
        writer.CheckFolder(request.Folder, request.Replace);
        var peer = engine.SelectPeer(clientId, PreviewAssetStore.PictureSequenceCapability);
        var package = await Task.Run(() => Compile(effect, request.Fluid, engine, peer), cancellation);
        // The drawing takes nearly all of the time.
        await engine.PictureSequenceAsync(new(package, steps, settings.Width, settings.Height, request.Seed, box), (index, light) =>
        {
            writer.Add(light);
            progress?.Report((index + 1) * 0.9 / steps.Length);
        }, peer, cancellation);
        var written = await Task.Run(() => writer.Write(request.Folder, request.Replace, new Rest(progress), cancellation), cancellation);
        return new(written, Pushed(effect, request.Fluid) && HasMatrix(effect, request.Fluid));
    }

    private static byte[] Compile(GraphSnapshot effect, Guid fluid, PreviewAssetStore engine, Guid peer)
    {
        var alone = Isolate(effect, fluid);
        var resources = PreviewResourceBindings.HasMappings(alone) && engine.EngineOf(peer) is { } name
            ? EnginePackageExport.PreviewContext(alone, name, engine.CachedProject(peer)?.Project) : null;
        try
        {
            var package = SpawnableGroupPackage.Compile(alone, resourceContext: resources,
                options: new VfxCompileOptions { HiddenPreviewNodeIds = HiddenDraws(alone) }) with { AutoDestroyWhenIdle = false };
            return SpawnableGroupPackageBinary.Serialize(package);
        }
        catch (GpuValidationException ex) { throw new InvalidDataException("The effect does not compile: " + ex.Message, ex); }
    }

    // A Field stands where it is, so a fluid that one pushes moves another way at the origin.
    private static bool Pushed(GraphSnapshot graph, Guid fluid) => graph.Nodes.Any(node => node.Id == fluid && FluidPushes.IsPushed(node) ||
        node.ChildGraph is { } child && Pushed(child, fluid)) || graph.Connections.Any(edge => edge.TargetNodeId == fluid && edge.TargetPortId == FluidPushes.Pin);

    // The owner stands at the origin while the pictures are drawn, so an Owner Matrix alone moves nothing.
    private static bool HasMatrix(GraphSnapshot graph, Guid fluid) =>
        graph.Connections.Any(edge => (edge.TargetNodeId == fluid && edge.TargetPortId == "drawMatrix" ||
                edge.TargetPortId == "instanceMatrix" && graph.Nodes.Any(node => node.Id == edge.TargetNodeId && Holds(node.ChildGraph, fluid))) &&
            graph.Nodes.Any(node => node.Id == edge.SourceNodeId && !OwnerMatrixLowering.IsNode(node.Kind))) ||
        graph.Nodes.Any(node => node.ChildGraph is { } child && HasMatrix(child, fluid));

    private sealed class Rest(IProgress<double>? progress) : IProgress<double>
    {
        public void Report(double value) => progress?.Report(0.9 + value * 0.1);
    }
}
