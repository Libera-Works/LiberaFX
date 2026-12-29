using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// Bounds per renderer (docs/design/bounds.md, #133): the boundsMode / boundsPadding / boundsCenter / boundsExtent
// renderer parameters (CPU and Direct default Auto + 0.5 m, GPU Fixed 5 m + 0, GPU offers Fixed only), the package's
// "bounds" next to "target" in every renderer entry, compile errors and the Inspector enablement.
public static class BoundsTests
{
    private const string AutoDefault = """{"mode":"auto","padding":0.5}""";
    private const string GpuDefault = """{"mode":"fixed","padding":0,"center":[0,0,0],"extent":[5,5,5]}""";

    public static void Run()
    {
        RenderTargets.ResetCurrent();
        Parameters();
        CpuPackage();
        DirectPackage();
        GpuPackage();
        GpuSampleBoxes();
        RibbonPackage();
        Validation();
        Inspector();
        RendererBoxTests.Run();
        Console.WriteLine("Bounds: parameters per CPU/GPU renderer, package bounds per renderer kind, validation and Inspector enablement passed.");
    }

    /// <summary>
    /// Engine fixtures (CommentImageSmokeTests --bounds-fixtures dir): bounds-cpu-fixed.lfxp (the default CPU particle
    /// with the Fixed box centre (1, 2, 3), half size (2, 2, 4), padding 0.25), bounds-cpu-auto.lfxp (Auto, 2 m
    /// padding; bounds-cpu-system.txt names its CPU system), bounds-direct-fixed.lfxp (a Direct Draw at (1, 2, 3) with
    /// the same Fixed box: the box stays in the owner's space, not the Draw Matrix's) and bounds-gpu-fixed.lfxp (the
    /// default GPU particle, same Fixed box).
    /// No materials: the default sprite draws each.
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        RenderTargets.ResetCurrent();
        Directory.CreateDirectory(directory);
        void Write(string file, GraphSnapshot graph, string expected)
        {
            var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
            var text = System.Text.Encoding.UTF8.GetString(package.RootRenderConfiguration) +
                System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms ?? []);
            Require(text.Contains("\"bounds\":" + expected, StringComparison.Ordinal), $"{file} carries bounds {expected}.");
            File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package));
        }
        // The samples without their ring material (its edge removed with it).
        static GraphSnapshot Bare(GraphSnapshot graph, string materialName) => graph with
        {
            Nodes = graph.Nodes.Where(node => node.Name != materialName).ToArray(),
            Connections = graph.Connections.Where(edge => graph.Nodes.Any(node =>
                node.Id == edge.SourceNodeId && node.Name != materialName)).ToArray()
        };
        var ring = RenderTargetTests.RingMaterial().Name;
        var cpu = RenderTargetTests.CpuSample(out var system, null, material: false);
        Write("bounds-cpu-fixed.lfxp", WithBounds(cpu, FixedBox), FixedBoxJson);
        Write("bounds-cpu-auto.lfxp", WithBounds(cpu, (RendererBounds.PaddingParameterId, "float", 2.0)), """{"mode":"auto","padding":2}""");
        // #144 stage 5: the same effect drawn at its owner (Owner Matrix -> Draw Matrix), so its instance origin O is
        // the owner position (engine far-origin smokes; an effect that reads no Owner Matrix stays at the world origin).
        Write("bounds-cpu-owner.lfxp", WithBounds(WorldFieldTests.OwnerPlaced(cpu), (RendererBounds.PaddingParameterId, "float", 2.0)),
            """{"mode":"auto","padding":2}""");
        // The CPU system's node id, to read its particles back (bounds-cpu-auto.lfxp, bounds-cpu-owner.lfxp).
        File.WriteAllText(Path.Combine(directory, "bounds-cpu-system.txt"), system.Id.ToString("D"));
        Write("bounds-direct-fixed.lfxp", WithBounds(Bare(RenderTargetTests.DirectSample(out _, null), ring), FixedBox), FixedBoxJson);
        Write("bounds-gpu-fixed.lfxp", WithBounds(Bare(RenderTargetTests.GpuSample(out _, null), ring), FixedBox), FixedBoxJson);
        RendererBoxTests.WriteFixtures(directory); // #413
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void Parameters()
    {
        foreach (var definition in GraphNodeDefinition.All.Where(item => item.RendererCards is { Count: > 0 }))
        {
            var gpu = RendererBounds.IsGpuOnly(definition.RendererCards);
            var label = definition.TypeName;
            NodeParameterDefinition Parameter(string id) => definition.Parameters.Single(p => p.Id == id);
            var mode = Parameter(RendererBounds.ModeParameterId);
            Require(mode is { Hidden: false, Advanced: true, Type: "string", EnabledWhen: null } &&
                mode.DefaultValue.GetString() == (gpu ? RendererBounds.Fixed : RendererBounds.Auto) &&
                mode.Editor?.Choices?.Select(choice => choice.Value).SequenceEqual(gpu ? RendererBounds.GpuModes : RendererBounds.Modes) == true,
                $"{label}: boundsMode is an Advanced choice, {(gpu ? "Fixed only" : "Auto or Fixed, default Auto")}.");
            var padding = Parameter(RendererBounds.PaddingParameterId);
            Require(padding is { Hidden: false, Advanced: true, Type: "float" } &&
                padding.DefaultValue.GetDouble() == (gpu ? 0 : 0.5), $"{label}: boundsPadding defaults to {(gpu ? 0 : 0.5)} m.");
            foreach (var (id, value) in new[] { (RendererBounds.CenterParameterId, 0.0), (RendererBounds.ExtentParameterId, 5.0) })
            {
                var vector = Parameter(id);
                Require(vector is { Hidden: false, Advanced: true, Type: "vector3" } &&
                    vector.DefaultValue.EnumerateArray().All(item => item.GetDouble() == value) &&
                    vector.EnabledWhen is { Parameter: RendererBounds.ModeParameterId, Negate: true } condition &&
                    condition.Expected.GetString() == RendererBounds.Auto,
                    $"{label}: {id} defaults to {value} on every axis and is enabled unless Auto (Fixed or Camera).");
            }
        }
        foreach (var typeName in new[] { "GpuParticleSpriteRenderer", "GpuParticleModelRenderer", "GpuParticleMetaballRenderer", RibbonRendererSchema.GpuKindName })
            Require(RendererBounds.IsGpuOnly(GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == typeName).RendererCards),
                typeName + " is a GPU renderer (Fixed only).");
        foreach (var typeName in new[] { "CpuParticleSpriteDraw", "CpuParticleModelDraw", "CpuParticleMetaballRenderer", RibbonRendererSchema.CpuKindName })
            Require(!RendererBounds.IsGpuOnly(GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == typeName).RendererCards),
                typeName + " is a CPU / Direct renderer (Auto by default).");
        Require(RendererBounds.GpuDefaults.Single(item => item.Id == RendererBounds.ModeParameterId).Value.GetString() == RendererBounds.Fixed,
            "A Ribbon added to a GPU particle starts Fixed.");
    }

    // Sets bounds parameters on every renderer of a graph (nested graphs included).
    internal static GraphSnapshot WithBounds(GraphSnapshot graph, params (string Id, string Type, object Value)[] values)
    {
        GraphSnapshot Visit(GraphSnapshot g) => g with
        {
            Nodes = g.Nodes.Select(node => GraphNodeDefinition.Find(node.Kind) is { RendererCards.Count: > 0 }
                ? node with
                {
                    Parameters = [.. (node.Parameters ?? []).Where(p => values.All(v => v.Id != p.Id)),
                        .. values.Select(v => new NodeParameterSnapshot(v.Id, v.Type, JsonSerializer.SerializeToElement(v.Value)))]
                }
                : node.ChildGraph is { } child ? node with { ChildGraph = Visit(child) } : node).ToArray()
        };
        return Visit(graph);
    }

    private static readonly (string, string, object)[] FixedBox =
    [
        (RendererBounds.ModeParameterId, "string", RendererBounds.Fixed),
        (RendererBounds.CenterParameterId, "vector3", new double[] { 1, 2, 3 }),
        (RendererBounds.ExtentParameterId, "vector3", new double[] { 2, 2, 4 }),
        (RendererBounds.PaddingParameterId, "float", 0.25)
    ];
    private const string FixedBoxJson = """{"mode":"fixed","padding":0.25,"center":[1,2,3],"extent":[2,2,4]}""";

    private static JsonElement Render(GraphSnapshot graph)
    {
        using var scene = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)).RootRenderConfiguration);
        return scene.RootElement.Clone();
    }

    private static JsonElement CpuEntry(GraphSnapshot graph, Guid nodeId) => Render(graph).GetProperty("cpuParticles").EnumerateArray()
        .Single(entry => entry.TryGetProperty("systemNodeId", out var id) && id.GetGuid() == nodeId);

    private static void RequireBounds(JsonElement entry, string expected, string label)
    {
        Require(entry.TryGetProperty("target", out _), $"{label} still has its target.");
        // By value: the binary block of a GPU program gives the members back in its own order, and a padding of 0 not at all (#589).
        var bounds = System.Text.Json.Nodes.JsonNode.Parse(entry.GetProperty("bounds").GetRawText())!.AsObject();
        bounds.TryAdd("padding", 0);
        Require(System.Text.Json.Nodes.JsonNode.DeepEquals(bounds, System.Text.Json.Nodes.JsonNode.Parse(expected)), $"{label}: bounds {bounds.ToJsonString()}, expected {expected}.");
    }

    private static void CpuPackage()
    {
        var graph = RenderTargetTests.CpuSample(out var system, null, material: false);
        RequireBounds(CpuEntry(graph, system.Id), AutoDefault, "A default CPU sprite");
        RequireBounds(CpuEntry(WithBounds(graph, FixedBox), system.Id), FixedBoxJson, "A CPU sprite with a Fixed box");
        RequireBounds(CpuEntry(WithBounds(graph, (RendererBounds.PaddingParameterId, "float", 2.0)), system.Id),
            """{"mode":"auto","padding":2}""", "An Auto CPU sprite with 2 m padding");
        RequireBounds(CpuEntry(WithBounds(graph, (RendererBounds.ModeParameterId, "string", RendererBounds.Fixed)), system.Id),
            """{"mode":"fixed","padding":0.5,"center":[0,0,0],"extent":[5,5,5]}""", "A CPU sprite switched to Fixed keeps the default box");
    }

    private static void DirectPackage()
    {
        var graph = RenderTargetTests.DirectSample(out var draw, null);
        RequireBounds(CpuEntry(graph, draw.Id), AutoDefault, "A Direct Draw item");
        RequireBounds(CpuEntry(WithBounds(graph, FixedBox), draw.Id), FixedBoxJson, "A Direct Draw item with a Fixed box");
    }

    private static JsonElement GpuBinding(GraphSnapshot graph)
    {
        using var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)).RootGpuPrograms);
        return payload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0].Clone();
    }

    private static void GpuPackage()
    {
        var graph = RenderTargetTests.GpuSample(out _, null);
        RequireBounds(GpuBinding(graph), GpuDefault, "A GPU renderer binding");
        RequireBounds(GpuBinding(WithBounds(graph, FixedBox)), FixedBoxJson, "A GPU renderer binding with its own box");
    }

    // The sample GpuFireworks was not drawn by a camera that looked at the burst only: its boxes were the default 5 m round the
    // effect, and it bursts up to 12 m above it. Every box must hold the farthest rocket, flash and star.
    private static void GpuSampleBoxes()
    {
        const double Step = 1.0 / 60;
        double[] low = [0, 0, 0], high = [0, 0, 0];
        void Reach(double[] at, double size)
        {
            for (var axis = 0; axis < 3; ++axis)
            {
                low[axis] = Math.Min(low[axis], at[axis] - size / 2);
                high[axis] = Math.Max(high[axis], at[axis] + size / 2);
            }
        }
        foreach (var side in new[] { -1, 1 })
            foreach (var up in new[] { 19.0, 22.0 })
            {
                double[] rocket = [side * 5, 0, side * 2];
                for (var (time, speed) = (0.0, up); time < 0.9; time += Step)
                {
                    speed -= 21 * Step;
                    rocket = [rocket[0] + side * 1.5 * Step, rocket[1] + speed * Step, rocket[2]];
                    Reach(rocket, 3.2);
                }
                Reach(rocket, 11); // the flash
                foreach (var way in new double[][] { [side, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, side] })
                {
                    double[] star = [.. rocket], speed = [.. way.Select(value => value * 14)];
                    for (var time = 0.0; time < 2.8; time += Step)
                    {
                        for (var axis = 0; axis < 3; ++axis)
                        {
                            speed[axis] = speed[axis] * Math.Exp(-1.75 * Step) - (axis == 1 ? 4.8 * Step : 0);
                            star[axis] += speed[axis] * Step;
                        }
                        Reach(star, 0.45); // its trail is as wide
                    }
                }
            }
        RequireSampleBoxes("GpuFireworks", low, high);
        // As far as these three drew in 40 s, measured in pictures from the front and the side. The other GPU samples stay in the default box.
        RequireSampleBoxes("GpuCurl100k", [-4.8, -3.2, -5], [5.6, 8.1, 4.2]);
        RequireSampleBoxes("GpuCurlTurbulence", [-2.2, -2, -2.7], [2.6, 6.5, 2.5]);
        RequireSampleBoxes("GpuCollideDebris", [-0.6, -0.2, -2.9], [5.5, 1.9, 2.9]);
    }

    private static void RequireSampleBoxes(string sample, double[] low, double[] high)
    {
        var boxes = new List<JsonElement>();
        void Find(JsonElement element)
        {
            if (element.ValueKind == JsonValueKind.Array) foreach (var item in element.EnumerateArray()) Find(item);
            if (element.ValueKind != JsonValueKind.Object) return;
            foreach (var property in element.EnumerateObject())
                if (property.Name == "bounds") boxes.Add(property.Value);
                else Find(property.Value);
        }
        using var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(LiberaFx.Services.Samples.ParticleSamples.Create(sample)).RootGpuPrograms);
        Find(payload.RootElement);
        Require(boxes.Count > 0, $"{sample} has no box.");
        foreach (var box in boxes)
            for (var axis = 0; axis < 3; ++axis)
            {
                var (center, half) = (box.GetProperty("center")[axis].GetDouble(), box.GetProperty("extent")[axis].GetDouble());
                Require(center - half <= low[axis] && center + half >= high[axis],
                    $"{sample} reaches from {low[axis]:0.0} to {high[axis]:0.0} m on axis {axis}, outside its box {box.GetRawText()}.");
            }
    }

    private static void RibbonPackage()
    {
        var cpu = LiberaFx.Tests.RouteFixtures.TopologyRibbons();
        var ribbons = Render(cpu).GetProperty("cpuParticles").EnumerateArray()
            .Where(node => node.TryGetProperty("kind", out var kind) && kind.GetString() == "ribbon").ToArray();
        Require(ribbons.Length > 0, "The CPU topology sample draws ribbons.");
        foreach (var ribbon in ribbons) RequireBounds(ribbon, AutoDefault, "A Direct Ribbon Renderer");

        var rule = GraphNodeDefinition.Find(TopologyLayer.TrailKind)!;
        var trail = new GraphNodeSnapshot(Guid.NewGuid(), rule.Kind, rule.Name, 0, 0, rule.PortType, rule.PortCategory);
        var draw = TopologyLayerTests.GpuTopologyDraws(TopologyLayerTests.GpuParticles(trail), out _).EnumerateArray().Single();
        // #155: the GPU Ribbon Renderer is a GPU renderer: Fixed with the GPU padding (0) by default, which a block does not write.
        RequireBounds(draw, """{"center":[0,0,0],"extent":[5,5,5],"mode":"fixed"}""", "A GPU Ribbon Renderer (Fixed)");
        RequireRejected(() => TopologyLayerTests.GpuTopologyDraws(
                WithBounds(TopologyLayerTests.GpuParticles(trail), (RendererBounds.ModeParameterId, "string", RendererBounds.Auto)), out _),
            "drawn by GPU particles", "An Auto GPU Ribbon Renderer");
    }

    private static void Validation()
    {
        var cpu = RenderTargetTests.CpuSample(out _, null, material: false);
        RequireRejected(() => Render(WithBounds(cpu, (RendererBounds.PaddingParameterId, "float", -0.1))),
            "bounds padding", "A negative padding");
        RequireRejected(() => Render(WithBounds(cpu, (RendererBounds.ModeParameterId, "string", RendererBounds.Fixed),
                (RendererBounds.ExtentParameterId, "vector3", new double[] { 1, 0, 1 }))),
            "bounds extent", "A zero half size");
        RequireRejected(() => Render(WithBounds(cpu, (RendererBounds.ModeParameterId, "string", "Sometimes"))),
            "bounds mode", "An unknown mode");
        // A non-positive extent under Auto is not used and does not fail.
        Render(WithBounds(cpu, (RendererBounds.ExtentParameterId, "vector3", new double[] { 0, 0, 0 })));
        RequireRejected(() => GpuBinding(WithBounds(RenderTargetTests.GpuSample(out _, null),
                (RendererBounds.ModeParameterId, "string", RendererBounds.Auto))),
            "drawn by GPU particles", "Auto on a GPU renderer");
    }

    private static void Inspector()
    {
        // #155: a Direct Ribbon Renderer card inside its Direct Draw.
        var root = new GraphWorkspaceViewModel(new UndoRedoManager());
        var definition = GraphNodeDefinition.Find(RibbonRendererSchema.CpuKind)!;
        var card = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Direct Ribbon Renderer", 400, 200, definition.PortType, definition.PortCategory);
        root.InitializeFromSnapshot(RibbonTestGraphs.Direct(new GraphSnapshot([card], [])) with { AutoDestroyWhenIdle = false });
        var graph = root.Document.WorkspaceAtPath([root.Nodes.Single().Id]);
        var ribbon = graph.Nodes.Single(node => node.Id == card.Id);
        NodeParameterEditorViewModel Editor(string id) => ribbon.InlineParameters.Single(parameter => parameter.Id == id);
        Require(Editor(RendererBounds.ModeParameterId).IsEnabled && Editor(RendererBounds.PaddingParameterId).IsEnabled &&
            !Editor(RendererBounds.CenterParameterId).IsEnabled && !Editor(RendererBounds.ExtentParameterId).IsEnabled,
            "Auto: mode and padding are editable, the box is disabled.");
        Require(Editor(RendererBounds.ModeParameterId).IsAdvanced && Editor(RendererBounds.ExtentParameterId).IsAdvanced,
            "The bounds sit under Advanced.");
        graph.SetParameter(ribbon, RendererBounds.ModeParameterId, JsonSerializer.SerializeToElement(RendererBounds.Fixed));
        Require(Editor(RendererBounds.CenterParameterId).IsEnabled && Editor(RendererBounds.ExtentParameterId).IsEnabled,
            "Fixed: the box is editable.");
        var undone = graph.History.Undo();
        var restored = graph.Nodes.Single(node => node.Id == ribbon.Id);
        Require(undone && !restored.InlineParameters.Single(parameter => parameter.Id == RendererBounds.CenterParameterId).IsEnabled,
            "Undo returns to Auto.");
    }

    private static void RequireRejected(Action action, string expected, string label)
    {
        try { action(); }
        catch (Exception error) when (error.ToString().Contains(expected, StringComparison.Ordinal))
        {
            Require(error.ToString().Contains("Renderer '", StringComparison.Ordinal), $"{label}: the error names the renderer: {error.Message}");
            return;
        }
        catch (Exception error) { throw new InvalidOperationException($"{label} must be rejected with '{expected}', got: {error}"); }
        throw new InvalidOperationException($"{label} must be rejected with '{expected}'.");
    }
}
