using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>#128: Ribbon Facing, Facing (Target), Render Particle Tangent, orientation presets and the summary.</summary>
internal static class RenderGraphOrientationTests
{
    public static void Run()
    {
        VerifyRibbonFacing();
        VerifyFacingTarget();
        VerifyPresets();
        VerifySummary();
        VerifyWorkspacePreset();
        VerifySamples();
        Console.WriteLine("Ribbon Facing, Facing Target, Tangent, orientation presets and summary checks passed.");
    }

    private static GraphNodeDefinition Definition(string typeName) =>
        GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);

    private static GraphNodeSnapshot Renderer(string typeName, GraphSnapshot? graph = null)
    {
        var renderer = Definition(typeName);
        return new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, typeName, 0, 0, renderer.PortType, renderer.PortCategory,
            ChildGraph: graph ?? RenderGraphSchema.CreateDefault(renderer.Kind));
    }

    private static GraphNodeSnapshot Preset(string typeName, string preset, double[]? target = null)
    {
        var kind = Definition(typeName).Kind;
        return Renderer(typeName, RenderGraphPresets.Apply(kind, null, preset, target));
    }

    /// <summary>A ribbon whose Normal is Ribbon Facing with the given parameters (fixtures for the native ctest).</summary>
    internal static GraphNodeSnapshot RibbonFacing(int mode, double[]? axis = null, double twist = 0, string kind = RibbonRendererSchema.CpuKindName)
    {
        var graph = RenderGraphPresets.Apply(Definition(kind).Kind, null, RenderGraphPresets.FaceCamera);
        var parameters = new List<NodeParameterSnapshot>
        {
            new("mode", "enum:4e7d6a10-5c1f-4b7e-9a10-000000000e02", JsonSerializer.SerializeToElement(mode)),
            new("twist", "float", JsonSerializer.SerializeToElement(twist))
        };
        if (axis is not null) parameters.Add(new("axis", "vector3", JsonSerializer.SerializeToElement(axis)));
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Kind.Value == RenderGraphOrientationLowering.RibbonFacingKind
                ? node with { Parameters = parameters } : node).ToArray()
        };
        return Renderer(kind, graph);
    }

    private static void VerifyRibbonFacing()
    {
        // Every mode lowers to vector math; Camera reads the view and its projection, all read the point's Tangent (12).
        foreach (var mode in new[] { RenderGraphOrientationLowering.RibbonCamera, RenderGraphOrientationLowering.RibbonTarget, RenderGraphOrientationLowering.RibbonAxis })
        {
            var compiled = RenderGraphCompilation.Compile(RibbonFacing(mode, twist: mode == RenderGraphOrientationLowering.RibbonAxis ? 0.5 : 0));
            Require(compiled.Inputs.Any(item => item.Source == RenderGraphInputSource.Particle && item.Index == 12 && item.Width == 3),
                $"Ribbon Facing mode {mode} reads Render Particle Tangent.");
            Require((mode == RenderGraphOrientationLowering.RibbonCamera) ==
                    compiled.Inputs.Any(item => item.Source == RenderGraphInputSource.ViewProjection),
                $"Only Ribbon Facing (Camera) reads the view projection (mode {mode}).");
            Require(compiled.Outputs.Any(output => output.Id == "normal" && output.Space == RenderGraphSpace.Direction), "The ribbon writes its Normal.");
        }
        // Tangent belongs to ribbons: a sprite graph that reads it (or Ribbon Facing) is a compile error, not zero.
        var sprite = RenderGraphSchema.CreateDefault(Definition("CpuParticleSpriteDraw").Kind);
        var facing = Node(RenderGraphOrientationLowering.RibbonFacingKind);
        var output = sprite.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var misplaced = sprite with
        {
            Nodes = [.. sprite.Nodes, facing],
            Connections = [.. sprite.Connections.Where(edge => edge.TargetPortId != "right"), new(facing.Id, output.Id, "right", "side")]
        };
        RequireInvalid(() => RenderGraphCompilation.Compile(Renderer("CpuParticleSpriteDraw", misplaced)),
            "Ribbon Facing outside a ribbon Render Graph is a compile error.");
        // #128: GPU particle ribbons evaluate their Render Graph per strip point (GpuTopologyRender).
        Require(GraphNodeDefinition.Find(facing.Kind)!.Places.IsUsable(NodePlace.GpuRender), "Ribbon Facing is usable in GPU Render Graphs (#128).");
        Require(!RibbonRendererCompiler.IsDefaultRenderGraph(Definition(RibbonRendererSchema.CpuKindName).Kind, RibbonFacing(0).ChildGraph!),
            "A Ribbon Facing graph is not the default ribbon graph (GPU ribbons evaluate it).");
        foreach (var mode in new[] { RenderGraphOrientationLowering.RibbonCamera, RenderGraphOrientationLowering.RibbonTarget, RenderGraphOrientationLowering.RibbonAxis })
        {
            var program = GpuRenderGraph.CompileRibbon(RibbonFacing(mode, twist: 0.5));
            Require(program.Stride == GpuRenderKernel.RibbonStride && program.Outputs.Select(o => (o.Id, o.Offset, o.Width))
                    .SequenceEqual(GpuRenderKernel.RibbonOutputs), $"A GPU ribbon's Ribbon Facing (mode {mode}) compiles to the ribbon row.");
            var words = Convert.FromBase64String(program.Base64);
            Require(words.Length > 0, "The GPU ribbon packet is not empty.");
        }
        // #494: a connected Width Direction makes the row 15 floats long, on the GPU as on the CPU.
        var slanted = GpuRenderGraph.CompileRibbon(RenderGraphTests.SlantedRibbon());
        Require(slanted.Stride == GpuRenderKernel.SlantedRibbonStride && slanted.Outputs.Select(o => (o.Id, o.Offset, o.Width))
            .SequenceEqual(GpuRenderKernel.SlantedRibbonOutputs), "A GPU ribbon's Width Direction compiles to the longer ribbon row.");
        var rule = GraphNodeDefinition.Find(TopologyLayer.TrailKind)!;
        var trail = new GraphNodeSnapshot(Guid.NewGuid(), rule.Kind, rule.Name, 0, 0, rule.PortType, rule.PortCategory);
        var gpu = TopologyLayerTests.GpuParticles(trail);
        // The GPU particle's GPU Ribbon Renderer card (#155) gets the Ribbon Facing graph.
        var faced = gpu with { Nodes = [.. gpu.Nodes.Select(node => node.ChildGraph is { } child && child.Nodes.Any(item => RibbonRendererCompiler.IsNode(item.Kind))
            ? node with { ChildGraph = child with { Nodes = child.Nodes.Select(item => RibbonRendererCompiler.IsNode(item.Kind)
                ? item with { ChildGraph = RibbonFacing(RenderGraphOrientationLowering.RibbonCamera, kind: RibbonRendererSchema.GpuKindName).ChildGraph } : item).ToArray() } } : node)] };
        var draw = TopologyLayerTests.GpuTopologyDraws(faced, out _).EnumerateArray().Single();
        Require(draw.GetProperty("renderGraph").GetProperty("stride").GetInt32() == GpuRenderKernel.RibbonStride,
            "A GPU Ribbon Renderer with Ribbon Facing delivers its Render Graph packet.");
        Require(!TopologyLayerTests.GpuTopologyDraws(gpu, out _).EnumerateArray().Single().TryGetProperty("renderGraph", out _),
            "The default ribbon graph delivers no packet (nothing to evaluate).");
    }

    private static void VerifyFacingTarget()
    {
        var cpu = RenderGraphCompilation.Compile(Preset("CpuParticleSpriteDraw", RenderGraphPresets.TargetLookAt, [0, 2, 0]));
        Require(cpu.Inputs.Any(item => item.Source == RenderGraphInputSource.Particle && item.Index == 0),
            "Facing (Target) reads the particle position.");
        GpuRenderGraph.Compile(Preset("GpuParticleSpriteRenderer", RenderGraphPresets.TargetLookAt), new GpuEditorState());
    }

    private static void VerifyPresets()
    {
        foreach (var typeName in new[] { "CpuParticleSpriteDraw", "GpuParticleSpriteRenderer", "CpuParticleModelDraw", "GpuParticleModelRenderer", RibbonRendererSchema.CpuKindName })
        {
            var kind = Definition(typeName).Kind;
            var presets = RenderGraphPresets.For(kind);
            Require(presets.Count >= 2, typeName + " offers orientation presets.");
            foreach (var preset in presets)
            {
                var graph = RenderGraphPresets.Apply(kind, null, preset.Id);
                var renderer = Renderer(typeName, graph);
                try
                {
                    if (typeName.StartsWith("Gpu", StringComparison.Ordinal)) GpuRenderGraph.Compile(renderer, new GpuEditorState());
                    else RenderGraphCompilation.Compile(renderer);
                }
                catch (Exception error) { throw new InvalidOperationException($"{typeName} preset {preset.Id} does not compile: {error.Message}", error); }
                // Applying twice replaces the first: nodes that fed only the orientation pins are removed.
                var again = RenderGraphPresets.Apply(kind, graph, preset.Id);
                Require(again.Nodes.Count == graph.Nodes.Count && again.Connections.Count == graph.Connections.Count,
                    $"{typeName} {preset.Id}: applying a preset again keeps one copy of its nodes.");
                // Other pins keep their wiring (Color from the particle).
                var output = again.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
                Require(again.Connections.Any(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "color"),
                    $"{typeName} {preset.Id}: Color stays connected.");
            }
        }
        RequireInvalid(() => RenderGraphPresets.Apply(Definition(RibbonRendererSchema.CpuKindName).Kind, null, RenderGraphPresets.CameraBillboard),
            "A sprite preset is not offered for ribbons.");
        Require(RenderGraphPresets.For(Definition("CpuParticleMetaballRenderer").Kind).Count == 0, "Metaballs have no orientation presets.");
        // The default sprite graph is the Camera Billboard preset (Facing Camera, roll by Rotation).
        var billboard = RenderGraphCompilation.Compile(Preset("CpuParticleSpriteDraw", RenderGraphPresets.CameraBillboard));
        var standard = RenderGraphCompilation.Compile(Renderer("CpuParticleSpriteDraw"));
        Require(billboard.Inputs.Select(item => (item.Source, item.Index)).Order().SequenceEqual(standard.Inputs.Select(item => (item.Source, item.Index)).Order()),
            "Camera Billboard reads what the default sprite graph reads.");
    }

    private static void VerifySummary()
    {
        var plain = RenderGraphOrientationSummary.Describe(Renderer(RibbonRendererSchema.CpuKindName))!;
        Require(plain.Slots.Single().Sources.Count == 0 && plain.RibbonFallback == RenderGraphOrientationSummary.CameraFallback,
            "A default ribbon's Normal is not connected and the Ribbon renderer faces the camera.");
        var faced = RenderGraphOrientationSummary.Describe(Preset(RibbonRendererSchema.CpuKindName, RenderGraphPresets.FaceCamera))!;
        Require(faced.Slots.Single().Sources.Contains("Ribbon Facing (Camera)") && faced.Reads.Contains("Render Particle.tangent") &&
                faced.Reads.Contains("Render View.matrix"), "The summary names Ribbon Facing and what it reads.");
        var sprite = RenderGraphOrientationSummary.Describe(Renderer("CpuParticleSpriteDraw"))!;
        Require(sprite.Slots.All(slot => slot.Sources.Contains("Roll Axes") && slot.Sources.Contains("Facing (Camera)")) &&
                sprite.Reads.Contains("Render Particle.rotation"), "The default sprite summary shows Facing (Camera) -> Roll Axes by Rotation.");
        var model = RenderGraphOrientationSummary.Describe(Renderer("CpuParticleModelDraw"))!;
        Require(model.Slots.All(slot => slot.Sources.Contains("Orient Axes")) && model.Reads.Contains("Render Context.drawMatrix") &&
                model.Reads.Contains("Render Particle.orientation"), "The default model summary shows Orient Axes (Draw Matrix x Orientation).");
        Require(RenderGraphOrientationSummary.Describe(Renderer("CpuParticleMetaballRenderer")) is null, "Metaballs have no orientation summary.");
    }

    private static void VerifyWorkspacePreset()
    {
        var root = new GraphWorkspaceViewModel(new UndoRedoManager());
        var renderer = Renderer(RibbonRendererSchema.CpuKindName);
        root.PasteDocument(RibbonTestGraphs.Direct(new GraphSnapshot([renderer], [])), 0, 0);
        // #155: the ribbon is a Direct Ribbon Renderer card inside its Direct Draw.
        var workspace = root.Document.WorkspaceAtPath([root.Nodes.Single(item => DirectDrawSchema.IsNode(item.Definition.Kind)).Id]);
        var node = workspace.Nodes.Single(item => item.Definition.Kind == renderer.Kind);
        var before = node.ChildGraph;
        workspace.ApplyRenderGraphPreset(node, RenderGraphPresets.AlongGround);
        Require(node.ChildGraph!.Nodes.Any(item => item.Kind.Value == RenderGraphOrientationLowering.RibbonFacingKind),
            "The preset adds Ribbon Facing to the renderer's Render Graph.");
        Require(workspace.History.Undo(), "Undo the preset.");
        var restored = workspace.Nodes.Single(item => item.Definition.Kind == renderer.Kind);
        Require(restored.ChildGraph?.Nodes.Count == before?.Nodes.Count &&
                restored.ChildGraph!.Nodes.All(item => item.Kind.Value != RenderGraphOrientationLowering.RibbonFacingKind),
            "Undo restores the Render Graph.");
    }

    private static void VerifySamples()
    {
        // Three ribbons on one topology, each with another preset.
        var graph = ParticleSamples.Create(ParticleSamples.RibbonFacingName);
        var ribbons = graph.Nodes.SelectMany(node => node.ChildGraph?.Nodes ?? []).Where(node => node.Kind == RibbonRendererSchema.CpuKind).ToArray();
        Require(ribbons.Length == 3, "The sample draws three ribbons.");
        foreach (var ribbon in ribbons)
            Require(RenderGraphOrientationSummary.Describe(ribbon)!.Slots.Single().Sources.Any(source => source.StartsWith("Ribbon Facing", StringComparison.Ordinal)),
                ribbon.Name + " wires Ribbon Facing to the ribbon's Normal.");
        var modes = ribbons.Select(ribbon => ribbon.ChildGraph!.Nodes.Single(node => node.Kind.Value == RenderGraphOrientationLowering.RibbonFacingKind)
            .Parameters?.FirstOrDefault(parameter => parameter.Id == "mode")?.Value.ToString()).ToArray();
        Require(modes.Distinct().Count() == 3, "Each ribbon faces another way: " + string.Join(", ", modes));
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        var programs = RenderGraphs(render.RootElement).Select(program => InputSources(program).ToHashSet()).Where(sources => sources.Contains(RenderGraphInputSource.Particle)).ToArray();
        Require(programs.Length == 3, $"The package has {programs.Length} ribbon Render Graphs, not 3.");
        // The package keeps the view a host input (never constant identity rows), for the ribbon that reads it and no other.
        Require(programs.Count(sources => sources.Contains(RenderGraphInputSource.ViewRow) && sources.Contains(RenderGraphInputSource.ViewProjection)) == 1,
            "One ribbon, the one that faces the camera, samples the drawing view.");
    }

    private static IEnumerable<string> RenderGraphs(JsonElement element)
    {
        if (element.ValueKind == JsonValueKind.Object)
            foreach (var property in element.EnumerateObject())
            {
                if (property.Name == "renderGraph" && property.Value.ValueKind == JsonValueKind.String &&
                    property.Value.GetString() is { Length: > 0 } text) yield return text;
                foreach (var nested in RenderGraphs(property.Value)) yield return nested;
            }
        else if (element.ValueKind == JsonValueKind.Array)
            foreach (var item in element.EnumerateArray())
                foreach (var nested in RenderGraphs(item)) yield return nested;
    }

    // The input table of an LFRG binary: magic, version, reserved, program length and bytes, then the inputs.
    private static IEnumerable<RenderGraphInputSource> InputSources(string base64)
    {
        var bytes = Convert.FromBase64String(base64);
        var offset = 8 + 4 + BitConverter.ToInt32(bytes, 8);
        var count = BitConverter.ToInt32(bytes, offset);
        offset += 4;
        for (var index = 0; index < count; index++, offset += 24) yield return (RenderGraphInputSource)bytes[offset + 16];
    }

    private static GraphNodeSnapshot Node(string typeName)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(typeName)) ?? Definition(typeName);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void RequireInvalid(Action action, string message)
    {
        try { action(); }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException) { return; }
        throw new InvalidOperationException(message);
    }
}
