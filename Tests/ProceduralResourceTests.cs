using System.Buffers.Binary;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.VisualTree;
using Avalonia.Interactivity;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Procedural;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Tests;

internal static class ProceduralResourceTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
    // Sprite Flipbook / Flipbook UV / Sprite Time (sprite-materials.md): material only, a texture slot like Texture
    // Sample, discrete choices validated, and the sampled slot keeps its texture port.
    private static void SpriteFlipbook()
    {
        var flipbook = ProceduralResourceSchema.CreatePixel(43, 0) with { Values = [2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] };
        var cell = ProceduralResourceSchema.CreatePixel(44, 0) with { Values = [1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] };
        var time = ProceduralResourceSchema.CreatePixel(45, 0) with { Values = [3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] };
        Require(ProceduralResourceSchema.PixelInputCount(43) == 1 && ProceduralResourceSchema.PixelInputCount(44) == 1 &&
            ProceduralResourceSchema.PixelInputCount(45) == 0, "Sprite Flipbook and Flipbook UV take a UV; Sprite Time is a source.");
        var recipe = new ProceduralRecipe { Operations = [flipbook, cell, time], OutputRegister = 1 };
        ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
        try { ProceduralResourceSchema.Validate(recipe, "ProceduralTexture"); throw new Exception("Sprite operations accepted outside a material."); }
        catch (InvalidDataException) { }
        foreach (var bad in new[]
        {
            recipe with { Operations = [flipbook with { Values = [ProceduralResourceSchema.TextureSlots, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] }, cell, time] },
            recipe with { Operations = [flipbook, cell with { Values = [2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] }, time] },
            recipe with { Operations = [flipbook, cell, time with { Values = [1.5f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] }] }
        })
        {
            try { ProceduralResourceSchema.Validate(bad, "ProceduralMaterial"); throw new Exception("Invalid sprite operation value accepted."); }
            catch (InvalidDataException) { }
        }
        Require(ProceduralResourceSchema.SamplesTexture(43) && !ProceduralResourceSchema.SamplesTexture(44) &&
            ProceduralResourceSchema.IsMaterialOnly(45), "Sprite Flipbook samples a texture slot; all three are material only.");
        SceneFades();
        LodFade();
        ExposureCompensation();
        Fresnel();
        SurfaceNormal();
    }
    // #490: a material has it and a texture refuses it.
    private static void SurfaceNormal()
    {
        var ball = new GraphWorkspaceViewModel(new UndoRedoManager()); ball.InitializeFromSnapshot(FresnelFixture.Create(FresnelFixture.NormalMaterial()));
        using (var project = new MemoryStream()) new ProjectFileService().SaveAsync(project, ball).GetAwaiter().GetResult();
        SpawnableGroupPackage.Compile(ball.CreateSnapshot());
        var recipe = new ProceduralRecipe { Operations = [ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.SurfaceNormalKind, 0)], OutputRegister = 1 };
        Require(ProceduralResourceSchema.PixelNames[76] == "SurfaceNormal" && ProceduralResourceSchema.PixelInputCount(76) == 0, "Surface Normal has no input.");
        Require(recipe.Operations[0].Mode == 0, "Surface Normal starts with the axes of the world.");
        ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
        var refused = false;
        try { ProceduralResourceSchema.Validate(recipe, "ProceduralTexture"); }
        catch (InvalidDataException) { refused = true; }
        Require(refused, "A Procedural Texture accepted Surface Normal: it has no surface.");
    }
    // #410: a material has it and a texture refuses it.
    private static void Fresnel()
    {
        // What the engine checks draw: it opens in the editor, and it can be built.
        var ball = new GraphWorkspaceViewModel(new UndoRedoManager()); ball.InitializeFromSnapshot(FresnelFixture.Create());
        using (var project = new MemoryStream()) new ProjectFileService().SaveAsync(project, ball).GetAwaiter().GetResult();
        SpawnableGroupPackage.Compile(ball.CreateSnapshot());
        var fresnel = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.FresnelKind, 0);
        var recipe = new ProceduralRecipe { Operations = [fresnel], OutputRegister = 1 };
        Require(ProceduralResourceSchema.PixelNames[75] == "Fresnel" && fresnel.Values[0] == 3 && ProceduralResourceSchema.PixelInputCount(fresnel.Kind) == 0, "Fresnel has an exponent of 3 and no input.");
        ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
        foreach (var (kind, exponent) in new[] { ("ProceduralTexture", 3f), ("ProceduralMaterial", 0f), ("ProceduralMaterial", 101f) })
        {
            var bad = fresnel with { Values = [.. fresnel.Values] };
            bad.Values[0] = exponent;
            var refused = false;
            try { ProceduralResourceSchema.Validate(recipe with { Operations = [bad] }, kind); }
            catch (InvalidDataException) { refused = true; }
            Require(refused, $"{kind} accepted Fresnel with exponent {exponent}.");
        }
    }

    // #285: LOD Fade is a material-only source (quality-lod.md 8.2.9).
    private static void LodFade()
    {
        var fade = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.LodFadeKind, 0);
        Require(ProceduralResourceSchema.PixelNames[50] == "LodFade" && ProceduralResourceSchema.IsMaterialOnly(fade.Kind) &&
            ProceduralResourceSchema.IsPixelSource(fade.Kind) && ProceduralResourceSchema.PixelInputCount(fade.Kind) == 0, "LOD Fade is a material source.");
        var recipe = new ProceduralRecipe { Operations = [fade], OutputRegister = 1 };
        ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
        try { ProceduralResourceSchema.Validate(recipe, "ProceduralTexture"); throw new Exception("A texture accepted LOD Fade."); }
        catch (InvalidDataException) { }
    }
    // #284: material-only (an image has no camera), off by default, 0 to 1, and one step of the program.
    private static void ExposureCompensation()
    {
        var kind = ProceduralResourceSchema.ExposureCompensationKind;
        var plain = ProceduralResourceSchema.CreatePixel(kind, 1);
        Require(ProceduralResourceSchema.PixelNames[(int)kind] == "ExposureCompensation" && ProceduralResourceSchema.IsMaterialOnly(kind) &&
            ProceduralResourceSchema.PixelInputCount(kind) == 1 && plain.Values[0] == 0, "Exposure Compensation is material only and off by default.");
        ProceduralRecipe With(float strength)
        {
            var values = new float[12];
            values[0] = strength;
            return new() { Operations = [ProceduralResourceSchema.CreatePixel(33, 0), plain with { Values = values }], OutputRegister = 2 };
        }
        void Refused(ProceduralRecipe recipe, string resource)
        {
            try { ProceduralResourceSchema.Validate(recipe, resource); }
            catch (InvalidDataException) { return; }
            throw new Exception($"{resource} accepted Exposure Compensation {recipe.Operations[1].Values[0]}.");
        }
        ProceduralResourceSchema.Validate(With(0), "ProceduralMaterial");
        ProceduralResourceSchema.Validate(With(1), "ProceduralMaterial");
        Refused(With(1), "ProceduralTexture");
        Refused(With(-.1f), "ProceduralMaterial");
        Refused(With(1.1f), "ProceduralMaterial");
    }
    // Soft particles (#169): Depth Fade / Camera Fade are material-only, default on when added, and bounded.
    private static void SceneFades()
    {
        var depth = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.DepthFadeKind, 0);
        var camera = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.CameraFadeKind, 0);
        Require(depth.Values[0] == .5f && camera.Values[0] == .2f && camera.Values[1] == .5f, "Scene fade defaults.");
        Require(ProceduralResourceSchema.IsMaterialOnly(ProceduralResourceSchema.DepthFadeKind) &&
            ProceduralResourceSchema.IsMaterialOnly(ProceduralResourceSchema.CameraFadeKind), "Scene fades are material only.");
        Require(ProceduralResourceSchema.PixelNames[48] == "DepthFade" && ProceduralResourceSchema.PixelNames[49] == "CameraFade" &&
            ProceduralResourceSchema.PixelParameterName(48, 0) == "FadeDistance" &&
            ProceduralResourceSchema.PixelParameterName(49, 1) == "FadeLength", "Scene fade names.");
        var recipe = new ProceduralRecipe { Operations = [depth, camera, ProceduralResourceSchema.CreatePixel(18, 1) with { InputB = 2 }], OutputRegister = 3 };
        ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
        try { ProceduralResourceSchema.Validate(recipe, "ProceduralTexture"); throw new Exception("A texture accepted Depth Fade."); }
        catch (InvalidDataException) { }
        float[] Values(float a, float b) { var v = new float[12]; v[0] = a; v[1] = b; return v; }
        foreach (var bad in new[]
        {
            recipe with { Operations = [depth with { Values = Values(0, 0) }, camera, recipe.Operations[2]] },
            recipe with { Operations = [depth with { Values = Values(101, 0) }, camera, recipe.Operations[2]] },
            recipe with { Operations = [depth, camera with { Values = Values(-1, .5f) }, recipe.Operations[2]] },
            recipe with { Operations = [depth, camera with { Values = Values(.2f, 0) }, recipe.Operations[2]] }
        })
        {
            try { ProceduralResourceSchema.Validate(bad, "ProceduralMaterial"); throw new Exception("Invalid scene fade accepted."); }
            catch (InvalidDataException) { }
        }
    }
    private static void VectorComposition()
    {
        var sources = Enumerable.Range(0, 5).Select(_ => ProceduralResourceSchema.CreatePixel(1, 0)).ToArray();
        var compose = ProceduralResourceSchema.CreatePixel(42, 1) with { InputB = 3 };
        compose = ProceduralResourceSchema.WithPixelInput(compose, 2, 4);
        compose = ProceduralResourceSchema.WithPixelInput(compose, 3, 5);
        var recipe = new ProceduralRecipe { Operations = [.. sources, compose], OutputRegister = 6 };
        ProceduralResourceSchema.Validate(recipe, "ProceduralTexture");
        var pruned = ProceduralPixelCompilation.Prune(recipe);
        Require(pruned.Operations.Length == 5 && pruned.Operations.Take(4).Select(o => o.Id)
            .SequenceEqual(new[] { sources[0].Id, sources[2].Id, sources[3].Id, sources[4].Id }),
            "All four composition sources must survive pruning, including sources used only by Z/W.");
        Require(Enumerable.Range(0, 4).Select(c => ProceduralResourceSchema.PixelInput(pruned.Operations[^1], c))
            .SequenceEqual(new uint[] { 1, 2, 3, 4 }), "Pruning must remap every composition input.");
        Require(JsonSerializer.Deserialize<ProceduralRecipe>(ProceduralResourceSchema.Encode(pruned), new JsonSerializerOptions(JsonSerializerDefaults.Web))!.Operations[^1].Values[1] == 4,
            "Composition references must survive persistence.");
        var moved = ProceduralResourceSchema.MapPixelInputs(compose, source => source == 5 ? 0 : source);
        Require(ProceduralResourceSchema.PixelInput(moved, 3) == 0 && ProceduralResourceSchema.PixelInput(compose, 3) == 5,
            "Removing a source must disconnect W without mutating the previous recipe for Undo.");
        var invalid = recipe with { Operations = [.. sources, ProceduralResourceSchema.WithPixelInput(compose, 3, 6)] };
        try { ProceduralResourceSchema.Validate(invalid, "ProceduralTexture"); throw new Exception("Forward W reference accepted."); }
        catch (InvalidDataException) { }
        var sample = ProceduralSamples.Create("Slash");
        var material = sample.Nodes.Single(n => ProceduralResourceSchema.Name(n.Kind) == "ProceduralMaterial");
        material = ProceduralPixelGraph.WithRecipe(material, recipe);
        var package = SpawnableGroupPackage.Compile(sample with
        {
            Nodes = sample.Nodes.Select(n => n.Id == material.Id ? material : n).ToArray(),
            Connections = sample.Connections.Where(e => e.TargetNodeId != material.Id).ToArray()
        });
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        var resource = render.RootElement.GetProperty("proceduralResources").EnumerateArray().Single(r => r.GetProperty("nodeId").GetGuid() == material.Id);
        var definition = Convert.FromBase64String(resource.GetProperty("definition").GetString()!);
// The four sources are constants, so the picture is one step that reads each source's row.
        Require(BinaryPrimitives.ReadInt32LittleEndian(definition.AsSpan(32)) == 1 && BinaryPrimitives.ReadSingleLittleEndian(definition.AsSpan(48)) == (float)PixelStepKind.Compose &&
            Enumerable.Range(0, 4).All(lane => BinaryPrimitives.ReadSingleLittleEndian(definition.AsSpan(56 + lane * 4)) == -1), "Native PFX1 must read all four composition sources.");
        Require(resource.GetProperty("inputs").GetArrayLength() == 0, "A material lists its connected inputs only.");
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(new GraphSnapshot([material], []));
        var workspace = new ProceduralWorkspaceView();
        var window = new Window { Content = workspace, Width = 1000, Height = 760 };
        try
        {
            window.Show(); workspace.Open(graph, material.Id); Dispatcher.UIThread.RunJobs();
            var flow = workspace.GetVisualDescendants().OfType<StackPanel>().Single(p => p.Name == "FlowPanel");
            // Compose Vector4 is a calculation: the stack shows it in a chip, and it is selected here as Nodes selects it (#114).
            Require(flow.Children.OfType<Button>().Any(b => b.Name == "CalculationChip"), "Compose Vector4 must be a calculation chip.");
            workspace.SelectStage(compose.Id);
            Dispatcher.UIThread.RunJobs();
            var inspector = workspace.GetVisualDescendants().OfType<StackPanel>().Single(p => p.Name == "NodeInspector");
            var inputs = inspector.GetVisualDescendants().OfType<ComboBox>().ToArray();
            Require(inputs.Length == 4 && inputs.Select(input => input.SelectedIndex).SequenceEqual(new[] { 1, 3, 4, 5 }),
                "Compose Vector4 must show independent X/Y/Z/W selectors.");
            inputs[3].SelectedIndex = 2; Dispatcher.UIThread.RunJobs();
            Require(ProceduralResourceSchema.ReadEffective(graph.GetNode(material.Id).BaseDefinition, graph.GetNode(material.Id).Parameters, graph.GetNode(material.Id).ChildGraph).Operations[^1].Values[1] == 2,
                "Editing W must persist its source register.");
            Require(graph.History.Undo(), "Editing W must support Undo.");
            Require(ProceduralResourceSchema.ReadEffective(graph.GetNode(material.Id).BaseDefinition, graph.GetNode(material.Id).Parameters, graph.GetNode(material.Id).ChildGraph).Operations[^1].Values[1] == 5,
                "Undo must restore W's previous source.");
            var editedRecipe = ProceduralResourceSchema.ReadEffective(graph.GetNode(material.Id).BaseDefinition, graph.GetNode(material.Id).Parameters, graph.GetNode(material.Id).ChildGraph);
            var renamedOps = (ProceduralPixelOperation[])editedRecipe.Operations.Clone();
            renamedOps[0] = renamedOps[0] with { Name = "Base UV", Exposed = 1 };
            graph.ApplyProceduralRecipe(graph.GetNode(material.Id), editedRecipe with { Operations = renamedOps });
            Require(graph.GetNode(material.Id).Definition.InputPorts!.Any(p => p.GroupHeader == "1. Base UV"),
                "Custom stage name must appear on node pin GroupHeader.");
        }
        finally { workspace.CloseWorkspace(); window.Close(); }
    }
    public static void Run()
    {
        _ = new ThemeSettingsService();
        UntouchedProducers();
        VectorComposition();
        SpriteFlipbook();
        ModelsOfPointSets();
        foreach (var name in new[] { "Slash", "Shockwave", "Beam" })
        {
            var sample = ProceduralSamples.Create(name);
            GraphValidator.ValidateDocument(sample);
            var package = SpawnableGroupPackage.Compile(sample);
            using var render = JsonDocument.Parse(package.RootRenderConfiguration);
            var root = render.RootElement;
            Require(root.GetProperty("cpuParticles").GetArrayLength() == 1 &&
                root.GetProperty("cpuParticles")[0].GetProperty("kind").GetString() == "model" &&
                root.GetProperty("cpuParticles")[0].TryGetProperty("proceduralModel", out _),
                "The Direct Draw model renderer must consume the generated model.");
            var resources = root.GetProperty("proceduralResources");
            Require(resources.GetArrayLength() == 3, "Three scoped producer definitions are required.");
            foreach (var resource in resources.EnumerateArray())
            {
                var bytes = Convert.FromBase64String(resource.GetProperty("definition").GetString()!);
                var isModel = resource.GetProperty("kind").GetString() == "ProceduralModel";
                Require(BinaryPrimitives.ReadUInt32LittleEndian(bytes) == (isModel ? GeometryPlanWriter.Magic : 0x31584650u),
                    "A model is an LFGP packet, a texture or material a PFX1 block.");
                Require(!isModel || resource.GetProperty("inputs").GetArrayLength() == 0, "A model lists its connected inputs only.");
            }
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager()); graph.InitializeFromSnapshot(sample);
            var model = graph.Nodes.Single(n => ProceduralResourceSchema.Name(n.Definition.Kind) == "ProceduralModel");
            var recipe = ProceduralResourceSchema.ReadEffective(model.BaseDefinition, model.Parameters, model.ChildGraph);
            graph.ApplyProceduralRecipe(model, recipe with { PivotMode = 4, Pivot = [2, 3, 4] });
            Require(ProceduralResourceSchema.ReadEffective(model.BaseDefinition, model.Parameters, model.ChildGraph).Pivot[0] == 2, "Pivot edits must persist.");
            Require(graph.History.Undo() && ProceduralResourceSchema.ReadEffective(model.BaseDefinition, model.Parameters, graph.Nodes.Single(n => n.Id == model.Id).ChildGraph).PivotMode == recipe.PivotMode,
                "Pivot edits must undo atomically.");
            Require(graph.History.Redo(), "Pivot edits must redo.");
            model = graph.Nodes.Single(n => n.Id == model.Id);
            using var stream = new MemoryStream();
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult(); stream.Position = 0;
            var loaded = new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult();
            Require(GraphSnapshot.ContentEquals(loaded.Graph, graph.CreateSnapshot()), "Procedural graphs must round-trip through project files.");
            var workspace = new ProceduralWorkspaceView();
            var window = new Window { Content = workspace, Width = 1100, Height = 760 }; window.Show(); workspace.Open(graph, model.Id); Dispatcher.UIThread.RunJobs();
            Require(workspace.Title.Contains(LocalizationService.Shared.Get("Procedural.ProceduralModel")), "Flow titles must use the active catalog.");
            Require(model.InlineParameters.Count == 0, "Internal procedural parameters must not appear inline.");
            Require(model.InputPorts.All(p => !p.Name.Contains("stage_")), "Ports must show friendly names instead of storage identities.");
            var flow = workspace.GetVisualDescendants().OfType<StackPanel>().Single(p => p.Name == "FlowPanel");
            Require(flow.Children.OfType<Button>().Count() == recipe.Modifiers.Length + 2, "Flow must show source, modifier cards and result.");
            var firstCard = flow.Children.OfType<Button>().First();
            var addMenu = firstCard.ContextMenu!.ItemsSource!.OfType<MenuItem>().First();
            var addTaper = addMenu.ItemsSource!.OfType<MenuItem>().Single(m => Equals(m.Header, LocalizationService.Shared.Get("Procedural.Modifier.Taper")));
            addTaper.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent)); Dispatcher.UIThread.RunJobs();
            Require(flow.Children.OfType<Button>().Count() == recipe.Modifiers.Length + 3, "Context-menu additions must add real ordered stages.");
            Require(ProceduralResourceSchema.ReadEffective(graph.GetNode(model.Id).BaseDefinition, graph.GetNode(model.Id).Parameters, graph.GetNode(model.Id).ChildGraph).Modifiers[0].Kind == 2,
                "Adding from a selected/target card menu must insert right below that card.");
            Require(graph.History.Undo(), "Context-menu additions must support Undo."); Dispatcher.UIThread.RunJobs();
            Require(flow.Children.OfType<Button>().Count() == recipe.Modifiers.Length + 2, "Undo must refresh the Flow after restoring the producer.");
            var modifierCard = flow.Children.OfType<Button>().Skip(1).FirstOrDefault();
            if (modifierCard is not null) modifierCard.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            var capture = Environment.GetEnvironmentVariable("LIBERAFX_PROCEDURAL_UI_PROOF");
            if (!string.IsNullOrEmpty(capture))
            {
                Directory.CreateDirectory(capture);
                window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
                using var bitmap = new RenderTargetBitmap(new PixelSize(1100, 760));
                bitmap.Render(workspace); bitmap.Save(Path.Combine(capture, name + "-flow.png"), PngBitmapEncoderOptions.Default);
            }
            var text = LocalizationService.Shared; var originalLanguage = text.SelectedLanguage;
            try
            {
                text.SelectedLanguage = text.Languages.Single(l => l.Id == "ja"); Dispatcher.UIThread.RunJobs();
                Require(workspace.Title.Contains(text.Get("Procedural.ProceduralModel")) &&
                    workspace.GetVisualDescendants().OfType<Button>().Any(b => Equals(b.Content, text.Get("Procedural.Back"))),
                    "An open workspace must refresh its title and controls when the language changes.");
                if (!string.IsNullOrEmpty(capture))
                {
                    window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
                    using var bitmap = new RenderTargetBitmap(new PixelSize(1100, 760));
                    bitmap.Render(workspace); bitmap.Save(Path.Combine(capture, name + "-flow-ja.png"), PngBitmapEncoderOptions.Default);
                }
            }
            finally { text.SelectedLanguage = originalLanguage; }
            workspace.CloseWorkspace(); window.Close();
            graph.PasteSnapshot(sample, 800, 0);
            // Both copies keep every node, the Owner Matrix included (#92).
            Require(graph.Nodes.Count == 2 * sample.Nodes.Count, "Copy/paste must retain and remap procedural producers and draws.");
            Require(SpawnableGroupPackage.Compile(graph.CreateSnapshot()).RootRenderConfiguration.Length > 0,
                "Pasted resource edges must compile in their new identities.");
        }
        Console.WriteLine("Procedural authoring, lowering, persistence and history passed.");
    }
    private static void UntouchedProducers()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        GraphNodeViewModel Add(string kind) => graph.CreateNode(GraphNodeDefinition.All.Single(d => d.TypeName == kind).Kind, 0, 0);
        var model = Add("ProceduralModel"); var texture = Add("ProceduralTexture");
        var material = Add("ProceduralMaterial");
        var directNode = DirectDrawAuthoring.Node(DirectDrawSchema.KindName, "Procedural draw", 0, 0,
            child: DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
        var draw = RenderNodeAuthoring.AddToGraph(graph, [directNode], [])[directNode.Id];
        foreach (var producer in new[] { texture, material })
        {
            var first = ProceduralResourceSchema.Effective(producer.BaseDefinition, producer.Parameters, producer.ChildGraph);
            var second = ProceduralResourceSchema.Effective(producer.BaseDefinition, producer.Parameters, producer.ChildGraph);
            Require(first.InputPorts!.Select(p => p.Id).SequenceEqual(second.InputPorts!.Select(p => p.Id)),
                "Untouched producers must retain stable input identities before their first edit.");
            Require(producer.BaseDefinition.Parameters.All(p => p.Hidden) && producer.InlineParameters.Count == 0,
                "Hidden must be loaded from node definitions, rather than special-cased in one inspector.");
        }
        graph.ApplyProceduralRecipe(material, new ProceduralRecipe { Operations = [new() { Kind = 30 }], OutputRegister = 1 });
        void Connect(GraphNodeViewModel source, GraphNodeViewModel target, string port)
        {
            Require(graph.TryConnectNodes(source, target, out var error, targetPortId: port, sourcePortId: "value"), error ?? "Typed procedural connection failed.");
        }
        Connect(model, draw, modelPin); Connect(texture, material, "texture0"); Connect(material, draw, materialPin);
        var package = SpawnableGroupPackage.Compile(graph.CreateSnapshot());
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        var resource = render.RootElement.GetProperty("proceduralResources").EnumerateArray()
            .Single(r => r.GetProperty("kind").GetString() == "ProceduralTexture");
        Require(resource.GetProperty("inputs").GetArrayLength() == 0 && resource.GetProperty("definition").GetString() is { Length: > 64 },
            "A default texture must compile without an edit first; it lists its connected inputs only.");
        var waveId = Guid.NewGuid();
        graph.ApplyProceduralRecipe(model, new ProceduralRecipe
        {
            Shape = 14,
            Modifiers = [new() { Id = waveId, Kind = 3, Exposed = 0b1001, Values = [0.25f, 2f, 0.5f, 1.5f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0], Flags = 1 }]
        });
        var amp = Add("Float"); var speed = Add("Float");
        Require(graph.TryConnectNodes(amp, model, out var ampErr, targetPortId: ProceduralResourceSchema.ScalarPort(waveId, 0)), ampErr ?? "Scalar Amplitude connection failed.");
        Require(graph.TryConnectNodes(speed, model, out var spdErr, targetPortId: ProceduralResourceSchema.ScalarPort(waveId, 3)), spdErr ?? "Scalar Speed connection failed.");
        var compiled = SpawnableGroupPackage.Compile(graph.CreateSnapshot());
        using var compiledRender = JsonDocument.Parse(compiled.RootRenderConfiguration);
        var modelRes = compiledRender.RootElement.GetProperty("proceduralResources").EnumerateArray()
            .Single(r => r.GetProperty("kind").GetString() == "ProceduralModel");
        Require(modelRes.GetProperty("inputs").GetArrayLength() == 1, "Scalar procedural inputs must lower into one 4-component block.");
        var block = modelRes.GetProperty("inputs")[0];
        Require(block.GetProperty("sourceNodeId").GetGuid() != Guid.Empty && block.GetProperty("width").GetInt32() == 4,
            "Connected scalar procedural inputs must lower to a valid vector4 compose source.");
        Require(block.GetProperty("step").GetInt32() == 1 && block.GetProperty("block").GetInt32() == 0,
            "A connected input names the modifier's step and the block it writes.");
    }
    // #192: the Slash with modifiers that stay fixed (only its texture moves), or with a Twist that follows the effect's age.
    private static GraphSnapshot Reshaped(GraphSnapshot snapshot, bool connected)
    {
        static ProceduralModifier Modifier(int kind, int axis, uint count, params float[] values)
        {
            var packed = new float[16]; values.CopyTo(packed, 0);
            return new() { Kind = kind, Axis = axis, Count = count, Values = packed };
        }
        static GraphNodeSnapshot Node(string type)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == type);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 800, definition.PortType, definition.PortCategory);
        }
        var model = snapshot.Nodes.Single(n => ProceduralResourceSchema.Name(n.Kind) == "ProceduralModel");
        var twist = Modifier(0, 0, 1, 80) with { Exposed = 1 };
        var recipe = new ProceduralRecipe { Shape = 1, SegmentsU = 32, SegmentsV = 8, Size = [2, 1, 1], PivotMode = 5,
            Modifiers = [twist, Modifier(3, 2, 1, .1f, 3, .25f), Modifier(12, 1, 1, .05f), Modifier(10, 1, 3, 0, .5f, 0, 0, 20, 0, .9f, .9f, .9f)] };
        var reshaped = ProceduralGraph.WithRecipe(model with { ChildGraph = null }, recipe);
        snapshot = snapshot with { Nodes = snapshot.Nodes.Select(n => n.Id == model.Id ? reshaped : n).ToArray() };
        if (!connected) return snapshot;
        var age = Node("EffectAge"); var speed = Node("Multiply");
        speed = speed with { Parameters = [new("b", "float", JsonSerializer.SerializeToElement(200f))] };
        return snapshot with { Nodes = [.. snapshot.Nodes, age, speed], Connections = [.. snapshot.Connections,
            new(age.Id, speed.Id, "a", "value"), new(speed.Id, model.Id, ProceduralResourceSchema.ScalarPort(twist.Id, 0))] };
    }
    // #192: particles on a Point Set made from a Procedural Model, each drawn as another Procedural Model.
    private static GraphSnapshot PointModels()
    {
        var snapshot = LiberaFx.Tests.MeshSurfaceFixture.Create();
        var particles = snapshot.Nodes.Single(n => CpuParticleSchema.IsContainer(n.Kind));
        var child = particles.ChildGraph!;
        var sprite = child.Nodes.Single(n => CpuParticleSchema.IsRenderer(n.Kind));
        var modelChild = DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin);
        child = child with
        {
            Nodes = [.. child.Nodes.Where(n => n.Id != sprite.Id && !CpuParticleSchema.IsRendererInput(n.Kind)), .. modelChild.Nodes],
            Connections = [.. child.Connections.Where(edge => edge.TargetNodeId != sprite.Id), .. modelChild.Connections]
        };
        var definition = GraphNodeDefinition.All.Single(d => d.TypeName == "ProceduralModel");
        var model = ProceduralGraph.WithRecipe(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Cone", 0, 400, definition.PortType, definition.PortCategory),
            new ProceduralRecipe { Shape = 9, SegmentsU = 6, SegmentsV = 1, Size = [1, 2, 1] });
        var material = snapshot.Nodes.Single(n => ProceduralResourceSchema.Name(n.Kind) == "ProceduralMaterial");
        return snapshot with
        {
            Nodes = [.. snapshot.Nodes.Select(n => n.Id == particles.Id ? particles with { ChildGraph = child } : n), model],
            Connections = [.. snapshot.Connections.Where(edge => edge.SourceNodeId != material.Id),
                new(model.Id, particles.Id, modelPin, "value"), new(material.Id, particles.Id, materialPin, "value")]
        };
    }
    // #192: the Petals sample with a flower on each point of a Point Set: the same Sphere, or a spline that the game gives.
    private static GraphSnapshot PointSetPetals(string sourceKind, params NodeParameterSnapshot[] values)
    {
        var petals = ParticleSamples.Create(ParticleSamples.PetalsName);
        var model = petals.Nodes.Single(n => ProceduralGraph.IsModel(n.Kind));
        var copies = model.ChildGraph!.Nodes.Single(n => n.Kind.Value == ProceduralGeometryGraph.CopyKind);
        var ball = ProceduralGeometryGraph.Read(model.ChildGraph!).Single(row => row.Name == "Places").Shape!;
        var layer = GraphLayers.Find(LiberaFx.Tests.MeshSurfaceFixture.Create(), GraphLayer.Attribute)!;
        var attributes = layer.ChildGraph!;
        var output = attributes.Nodes.Single(n => n.Kind.Value == PointSetTable.OutputKind);
        var source = attributes.Nodes.Single(n => ProceduralGraph.IsModel(n.Kind));
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(sourceKind))!;
        var made = new GraphNodeSnapshot(source.Id, definition.Kind, definition.Name, source.X, source.Y, definition.PortType, definition.PortCategory, Parameters: values);
        if (ProceduralGraph.IsModel(definition.Kind)) made = ProceduralGraph.WithRecipe(made, ball);
        var name = new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement("Places"));
        output = output with { Parameters = [.. (output.Parameters ?? []).Where(value => value.Id != name.Id), name] };
        attributes = new([made, output], [new(made.Id, output.Id, "model", definition.OutputPorts?.FirstOrDefault()?.Id ?? "value")]);
        model = model with { ChildGraph = GeometryGraphEdits.SetPoints(model.ChildGraph!, copies.Id, "Places") };
        return petals with { Nodes = [.. petals.Nodes.Select(n => n.Id == model.Id ? model : n), layer with { ChildGraph = attributes }] };
    }

    private static GraphSnapshot SplinePetals() => PointSetPetals(PointSetTable.EngineSplineKind, new NodeParameterSnapshot("slot", "string", JsonSerializer.SerializeToElement("Path")));

    // The same model drawn by a GPU Model Renderer.
    private static GraphSnapshot GpuSplinePetals()
    {
        var petals = SplinePetals();
        var flowers = petals.Nodes.Single(n => ProceduralGraph.IsModel(n.Kind));
        var gpu = GpuModelRendererTests.ProceduralSample(out _);
        return gpu with { Nodes = [.. gpu.Nodes.Select(n => ProceduralGraph.IsModel(n.Kind) ? n with { Name = flowers.Name, ChildGraph = flowers.ChildGraph } : n),
            GraphLayers.Find(petals, GraphLayer.Attribute)!] };
    }

    // #192: one model of five Sweeps (line, circle, helix, spline; both sections and both curves) and three Revolves, drawn by a GPU Model Renderer. The
    // engine tests compare the mesh that they draw with SweepShapes.vertices.txt: the vertices of Core in metres, one a line.
    private static GraphSnapshot SweepShapes(out GraphNodeSnapshot model)
    {
        static JsonElement Json(object value) => JsonSerializer.SerializeToElement(value);
        static object[] Curve(params double[] values) => [.. values.Select((value, index) => (object)new { time = index / (values.Length - 1.0), value })];
        GraphNodeSnapshot Node(string kind, params (string Id, string Type, object Value)[] values)
        {
            var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, Json(value.Value)))]);
        }
        GraphNodeSnapshot Sweep(params (string Id, string Type, object Value)[] values) => Node(ProceduralGeometryGraph.SweepKind, values);
        var sweeps = new[]
        {
            Sweep(("length", "float", 2d), ("segments", "int", 9), ("sides", "int", 6), ("capped", "bool", true), ("radius", "float", .3), ("radiusCurve", "curve", Curve(.4, 1, .2)), ("twist", "float", 75d)),
            Sweep(("path", "string", "circle"), ("pathRadius", "float", 1d), ("segments", "int", 16), ("section", "string", "strip"), ("sides", "int", 2), ("radius", "float", .2), ("twist", "float", 360d)),
            Sweep(("path", "string", "helix"), ("length", "float", 1.5), ("pathRadius", "float", .5), ("pathRadiusTo", "float", 1.2), ("turns", "float", 1.5), ("segments", "int", 20), ("sides", "int", 5),
                ("radius", "float", .1), ("start", "float", .1), ("end", "float", .85), ("textureV", "string", "tile"), ("tileLength", "float", .5)),
            Sweep(("length", "float", 1d), ("segments", "int", 7), ("section", "string", "strip"), ("sides", "int", 3), ("radius", "float", .5), ("radiusCurve", "curve", Curve(0, 1)),
                ("twist", "float", -120d), ("twistCurve", "curve", Curve(0, 1, .25))),
            Sweep(("path", "string", "pointSet"), ("pointSet", "string", ParticleSamples.CurvePointSet), ("segments", "int", 24), ("sides", "int", 4), ("capped", "bool", true), ("radius", "float", .12), ("twist", "float", 90d)),
            Node(ProceduralGeometryGraph.RevolveKind, ("path", "string", "flat"), ("innerRadius", "float", 0d), ("outerRadius", "float", 1.5), ("radiusOrHeight", "float", -.4), ("radiusCurve", "curve", Curve(0, 1, -.5)),
                ("segments", "int", 6), ("sides", "int", 10), ("twist", "float", 60d)),
            Node(ProceduralGeometryGraph.RevolveKind, ("height", "float", 1.2), ("radiusCurve", "curve", Curve(.3, 1, .5, 0)), ("segments", "int", 8), ("sides", "int", 7), ("sweepDegrees", "float", 250d), ("flipped", "bool", true)),
            Node(ProceduralGeometryGraph.RevolveKind, ("path", "string", "pointSet"), ("pointSet", "string", ParticleSamples.CurvePointSet), ("radiusOrHeight", "float", .8), ("segments", "int", 20), ("sides", "int", 9), ("capped", "bool", true))
        };
        var merge = Node(ProceduralGeometryGraph.MergeKind);
        var result = Node(ProceduralGeometryGraph.ResultKind);
        var geometry = new GraphSnapshot([.. sweeps, merge, result], [.. sweeps.Select((sweep, index) => new GraphConnectionSnapshot(sweep.Id, merge.Id, "geometry" + (index + 1), "value")), new(merge.Id, result.Id, "geometry", "value")]);
        var gpu = GpuModelRendererTests.ProceduralSample(out _);
        model = gpu.Nodes.Single(n => ProceduralGraph.IsModel(n.Kind)) with { Name = "Sweeps", ChildGraph = geometry };
        var made = model;
        return gpu with { Nodes = [.. gpu.Nodes.Select(n => n.Id == made.Id ? made : n), GraphLayers.Find(ParticleSamples.Create("CpuCurveSweep"), GraphLayer.Attribute)!] };
    }

    // #192: the spline that the engine tests give SplineBeamFixture, and move: position, arrive and leave of each knot in metres.
    // It is flat, so that the frames need no up direction, which each engine gives in its own way.
    private static readonly float[][] BeamKnots =
    [
        [-1.5f, .5f, -.5f, -.25f, 0, 0, .25f, 0, .5f],
        [-.5f, .5f, .75f, -.5f, 0, 0, .5f, 0, 0],
        [.5f, .5f, -.25f, -.25f, 0, .5f, .25f, 0, -.5f],
        [1.5f, .5f, .5f, -.25f, 0, -.5f, .25f, 0, 0]
    ];

    // Before it moves the spline is flat on z = 0, and half a metre higher.
    // SplineBeamFixture with a Twist that travels: a model that a spline and the time move.
    private static GraphSnapshot TwistingBeam()
    {
        var beam = ParticleSamples.Place(LiberaFx.Tests.SplineBeamFixture.Create(), "SplineBeam");
        return beam with { Nodes = [.. beam.Nodes.Select(n => !ProceduralGraph.IsModel(n.Kind) ? n : n with { ChildGraph = Twisted(n.ChildGraph!, 40, 90) })] };
    }

    private static GraphSnapshot Twisted(GraphSnapshot model, float angle, float speed)
    {
        static NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));
        model = GeometryGraphEdits.Insert(model, model.Nodes[0].Id, new("GeometryTwist"), out var id);
        return model with { Nodes = [.. model.Nodes.Select(n => n.Id == id ? n with { Parameters = [Value("axis", "string", "X"), Value("angle", "float", angle), Value("speed", "float", speed)] } : n)] };
    }

    private static void WriteMoved(string directory, string name, byte[] package, byte[] render)
    {
        static float[] Knots(Func<float[], float[]> place) => [.. BeamKnots.SelectMany(knot => (float[])[.. place(knot), .. knot[3..], 0, 0, 0, 0, 1, 1, 1])];
        var vertices = ProceduralModelPlayback.Vertices(package, render, 0, ParticleSamples.SplineBeamSlot,
            [Knots(knot => [knot[0], knot[1] + .5f, 0]), Knots(knot => knot[..3])], end: .2); // ten frames of 0.02 s
        Write(Path.Combine(directory, name + ".vertices.txt"), vertices);
        Write(Path.Combine(directory, name + ".knots.txt"), BeamKnots);
    }

    private static void Write(string path, float[][] rows) =>
        File.WriteAllLines(path, rows.Select(row => string.Join(' ', row.Select(value => value.ToString("R", System.Globalization.CultureInfo.InvariantCulture)))));

    private static void WriteVertices(string path, byte[] package, byte[] render, int model) =>
        Write(path, ProceduralModelPlayback.Vertices(package, render, model));

    // The index and the name of each Point Set go with the model; sets that a model cannot read say why.
    private static void ModelsOfPointSets()
    {
        var render = JsonDocument.Parse(SpawnableGroupPackage.Compile(PointSetPetals("ProceduralModel")).RootRenderConfiguration).RootElement;
        var resource = render.GetProperty("proceduralResources").EnumerateArray().Single(item => item.GetProperty("kind").GetString() == "ProceduralModel");
        Require(resource.GetProperty("name").GetString() == "Flowers" && resource.GetProperty("pointSets").EnumerateArray().Single() is var set &&
            set.GetProperty("index").GetInt32() == 0 && set.GetProperty("name").GetString() == "Places", "A model names its Point Sets: " + resource.GetProperty("pointSets"));
        SpawnableGroupPackage.Compile(SplinePetals());
        SpawnableGroupPackage.Compile(ParticleSamples.Create(ParticleSamples.VineName));
        static string Error(GraphSnapshot graph)
        {
            try { SpawnableGroupPackage.Compile(graph); }
            catch (InvalidDataException error) { return error.Message; }
            throw new InvalidOperationException("An error was expected.");
        }
        var good = PointSetPetals("ProceduralModel");
        GraphSnapshot Model(Func<GraphNodeSnapshot, GraphNodeSnapshot> edit) => good with { Nodes = [.. good.Nodes.Select(n => ProceduralGraph.IsModel(n.Kind) ? edit(n) : n)] };
        GraphSnapshot Named(string name) => Model(n => n with { ChildGraph = GeometryGraphEdits.SetPoints(n.ChildGraph!, n.ChildGraph!.Nodes.Single(c => c.Kind.Value == ProceduralGeometryGraph.CopyKind).Id, name) });
        Require(Error(Named("Ring")) == "'A flower on each point' reads the Point Set 'Ring', which this effect does not have.", Error(Named("Ring")));
        Require(Error(Named("")) == "'A flower on each point' needs a Point Set: choose one from the Attribute Graph.", Error(Named("")));
        var points = PointSetPetals(PointSetTable.ExternalPointsKind, new NodeParameterSnapshot("slot", "string", JsonSerializer.SerializeToElement("Enemies")));
        Require(Error(points) == "'A flower on each point' cannot read the Point Set 'Places': its points come from the game, and their number changes.", Error(points));
        // The path of a Sweep is a spline.
        GraphSnapshot Along(GraphSnapshot petals) => petals with { Nodes = [.. petals.Nodes.Select(n => !ProceduralGraph.IsModel(n.Kind) ? n : n with { ChildGraph = n.ChildGraph! with {
            Nodes = [.. n.ChildGraph!.Nodes.Select(c => c.Name != "Middle" ? c : c with { Kind = new(ProceduralGeometryGraph.SweepKind), Name = "Tube", Parameters =
                [new("path", "string", JsonSerializer.SerializeToElement("pointSet")), new("pointSet", "string", JsonSerializer.SerializeToElement("Places"))] })] } })] };
        Require(Error(Along(good)) == "'Tube' cannot use the Point Set 'Places' as its path: it is not a spline.", Error(Along(good)));
        SpawnableGroupPackage.Compile(Along(SplinePetals()));
        var letters = PointSetPetals(TextPointSource.TextKind, new NodeParameterSnapshot("points", "string", JsonSerializer.SerializeToElement("curves")));
        SpawnableGroupPackage.Compile(Along(letters)); // #116: a tube on every outline
        Require(Error(Fine(Along(letters))).StartsWith("'Tube' makes ", StringComparison.Ordinal) && Error(Fine(Along(letters))).Contains("a model that stands still can have 65,536.", StringComparison.Ordinal),
            Error(Fine(Along(letters))));
        // Only the spline of the game moves: that Sweep has the lower limits.
        static GraphSnapshot Fine(GraphSnapshot effect) => effect with { Nodes = [.. effect.Nodes.Select(n => !ProceduralGraph.IsModel(n.Kind) ? n : n with { ChildGraph = n.ChildGraph! with {
            Nodes = [.. n.ChildGraph!.Nodes.Select(c => c.Kind.Value != ProceduralGeometryGraph.SweepKind ? c : c with { Parameters = [.. c.Parameters!.Where(value => value.Id is not ("segments" or "sides")),
                new("segments", "int", JsonSerializer.SerializeToElement(256)), new("sides", "int", JsonSerializer.SerializeToElement(64))] })] } })] };
        Require(Error(Fine(ParticleSamples.Place(LiberaFx.Tests.SplineBeamFixture.Create(), "SplineBeam"))).Contains("a model that changes while playing can have 16,384", StringComparison.Ordinal), "The limit of a moving spline.");
        // The points of a model that changes cannot be read by a model.
        GraphSnapshot Source(Func<GraphSnapshot, GraphSnapshot> edit) => good with { Nodes = [.. good.Nodes.Select(n => n.Kind != GraphLayers.AttributeKind ? n :
            n with { ChildGraph = n.ChildGraph! with { Nodes = [.. n.ChildGraph!.Nodes.Select(m => ProceduralGraph.IsModel(m.Kind) ? m with { ChildGraph = edit(m.ChildGraph!) } : m)] } })] };
        var waving = Source(g => { g = GeometryGraphEdits.Insert(g, g.Nodes[0].Id, new("GeometryWave"), out var id);
            return g with { Nodes = [.. g.Nodes.Select(n => n.Id == id ? n with { Parameters = [new("speed", "float", JsonSerializer.SerializeToElement(1f))] } : n)] }; });
        Require(Error(waving).EndsWith("'Places': its Procedural Model changes while playing.", StringComparison.Ordinal), Error(waving));
        Require(Error(Source(g => Twisted(g, 0, 90))) == Error(waving), "A Twist with a Speed changes while playing.");
        // Only Copy to Points refuses such a Point Set: particles on the CPU and on the GPU read its moving points.
        foreach (var (name, original) in new[] { ("CpuMeshSurface", LiberaFx.Tests.MeshSurfaceFixture.Create()), ("GpuPointSetMorph", ParticleSamples.Place(LiberaFx.Tests.MorphFixtures.GpuPointSetMorph(), "GpuPointSetMorph")) })
        {
            var sample = original;
            var twisted = 0;
            sample = sample with { Nodes = [.. sample.Nodes.Select(n => n.Kind != GraphLayers.AttributeKind ? n : n with { ChildGraph = n.ChildGraph! with { Nodes = [.. n.ChildGraph!.Nodes.Select(m =>
            {
                if (!ProceduralGraph.IsModel(m.Kind)) return m;
                twisted++;
                return m with { ChildGraph = Twisted(m.ChildGraph!, 45, 90) };
            })] } })] };
            Require(twisted > 0 && SpawnableGroupPackage.Compile(sample).RootRenderConfiguration.Length > 0, name + " on a model that twists while playing.");
        }
        SpawnableGroupPackage.Compile(Source(g => Twisted(g, 45, 0)));
        var twisting = Twisted(ParticleSamples.Create(ParticleSamples.VineName).Nodes.First(n => ProceduralGraph.IsModel(n.Kind)).ChildGraph!, 45, 0);
        var twist = twisting.Nodes.Single(n => n.Kind.Value == "GeometryTwist");
        twisting = twisting with { Nodes = [.. twisting.Nodes.Select(n => n.Id == twist.Id ? n with { Parameters = [.. n.Parameters!, new(ProceduralGraph.ExposedParameter, "string", ProceduralGraph.WithExposed(n.Kind, n.Parameters, "speed", true))] } : n)] };
        var ports = LiberaFx.ViewModels.Graph.GraphNodeViewModel.EffectiveDefinition(GraphNodeDefinition.Find(new("ProceduralModel"))!, null, twisting).InputPorts!;
        Require(ports.Any(port => port.Id == ProceduralResourceSchema.ScalarPort(twist.Id, 1)), "The Speed of a Twist can be a pin: " + string.Join(" ", ports.Select(port => port.Id)));
        var circle = Source(g => { g = GeometryGraphEdits.Insert(g, g.Nodes[0].Id, new(ProceduralGeometryGraph.CopyKind), out var id); return GeometryGraphEdits.SetPoints(g, id, "Places"); });
        Require(Error(circle) == "Point Set 'Places': its Procedural Model reads 'Places' itself.", Error(circle));
    }

    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use a new isolated absolute fixture directory.");
        Directory.CreateDirectory(directory);
        foreach (var name in (string[])["Slash", "Shockwave", "Beam", "ModelOnly", "FixedModel", "ConnectedModel", "PointModels", "Petals", "PointSetPetals", "SplinePetals", "GpuSplinePetals", "Tornado", "Vine", "EnergyBall", "SweepShapes", "SplineBeam", LineDistanceFixture.Name, FresnelFixture.Name, FresnelFixture.NormalName, FresnelFixture.CameraNormalName, FresnelFixture.BentName, FresnelFixture.BentWorldName, .. FresnelFixture.TextureNames, PictureMathsTests.Name, PictureMathsTests.NumbersName, .. TileCellFixture.Names])
        {
            var shapes = default(GraphNodeSnapshot);
            var snapshot = Array.IndexOf(TileCellFixture.Names, name) is >= 0 and var tiles ? TileCellFixture.Create(tiles) : name == LineDistanceFixture.Name ? LineDistanceFixture.Create() : name == FresnelFixture.Name ? FresnelFixture.Create() : FresnelFixture.TextureNames.Contains(name) ? FresnelFixture.CreateTextures(name) : name == FresnelFixture.NormalName ? FresnelFixture.Create(FresnelFixture.NormalMaterial()) : name == FresnelFixture.CameraNormalName ? FresnelFixture.Create(FresnelFixture.NormalMaterial(camera: true)) : name is FresnelFixture.BentName or FresnelFixture.BentWorldName ? FresnelFixture.Create(FresnelFixture.BentMaterial(name == FresnelFixture.BentWorldName)) : name == PictureMathsTests.NumbersName ? PictureMathsTests.CreateNumbers() : name == PictureMathsTests.Name ? PictureMathsTests.Create() : name == "SweepShapes" ? SweepShapes(out shapes) : name == "Tornado" ? ParticleSamples.Create(ParticleSamples.TornadoName) : name == "SplineBeam" ? TwistingBeam() : name == "Vine" ? ParticleSamples.Create(ParticleSamples.VineName) : name == "EnergyBall" ? ParticleSamples.Create(ParticleSamples.EnergyBallName) : name == "PointModels" ? PointModels() : name == "PointSetPetals" ? PointSetPetals("ProceduralModel") : name == "SplinePetals" ? SplinePetals() : name == "GpuSplinePetals" ? GpuSplinePetals() : name == "Petals" ? ParticleSamples.Create(ParticleSamples.PetalsName) :
                ProceduralSamples.Create(name is "ModelOnly" or "FixedModel" or "ConnectedModel" ? "Slash" : name);
            if (name is "FixedModel" or "ConnectedModel") snapshot = Reshaped(snapshot, connected: name == "ConnectedModel");
            if (name == "ModelOnly")
            {
                var model = snapshot.Nodes.Single(n => ProceduralResourceSchema.Name(n.Kind) == "ProceduralModel");
                var draw = snapshot.Nodes.Single(n => DirectDrawSchema.IsNode(n.Kind));
                var modelWire = snapshot.Connections.Single(c => c.SourceNodeId == model.Id && c.TargetNodeId == draw.Id);
                model = ProceduralGraph.WithRecipe(model with { ChildGraph = null }, new ProceduralRecipe { Shape = 15, SegmentsU = 2, SegmentsV = 2 });
                snapshot = new([model, draw], [modelWire]) { AutoDestroyWhenIdle = false };
            }
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager()); graph.InitializeFromSnapshot(snapshot);
            using (var project = new MemoryStream())
            {
                new ProjectFileService().SaveAsync(project, graph).GetAwaiter().GetResult();
                File.WriteAllBytes(Path.Combine(directory, "Procedural" + name + ".lfxproj"), project.ToArray());
            }
            var package = SpawnableGroupPackage.Compile(graph.CreateSnapshot());
            using (var render = JsonDocument.Parse(package.RootRenderConfiguration))
            {
                // Every Procedural Model that is drawn ships with its resource, with or without a Procedural Material.
                var models = shapes is not null ? [shapes.Id] : name == "GpuSplinePetals" ? [graph.CreateSnapshot().Nodes.Single(n => n.Name == "Flowers").Id]
                    : render.RootElement.GetProperty("cpuParticles").EnumerateArray().Where(draw => draw.TryGetProperty("proceduralModel", out _))
                        .Select(draw => draw.GetProperty("proceduralModel").GetGuid()).ToArray();
                var resources = render.RootElement.GetProperty("proceduralResources").EnumerateArray()
                    .Select(resource => resource.GetProperty("nodeId").GetGuid()).ToHashSet();
                if (models.Length == 0 || !models.All(resources.Contains))
                    throw new Exception($"{name}: the Direct Draw's Procedural Model resource is missing.");
            }
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            if (shapes is not null) WriteVertices(Path.Combine(directory, name + ".vertices.txt"), bytes, package.RootRenderConfiguration, 0);
            if (name == "SplineBeam") WriteMoved(directory, name, bytes, package.RootRenderConfiguration);
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), bytes);
            File.WriteAllBytes(Path.Combine(directory, name + ".lfdr"), SpawnableGroupPackageBinary.DrawBlock(package.RootRenderConfiguration));
        }
        WriteTextureImportFixtures(directory);
        RenderBlockFixtures.WriteProceduralCache(directory);
    }

    // #357: one saved effect with a Procedural Texture that does not change, and the same effect with another picture in it. An
    // import makes the texture as an asset; the second file is what a reimport gets after the effect was changed, the third after
    // the node was renamed.
    private static void WriteTextureImportFixtures(string directory)
    {
        var sample = ProceduralSamples.Create("Slash");
        var moving = sample.Nodes.Single(n => ProceduralResourceSchema.Name(n.Kind) == "ProceduralTexture");
        // The sample's noise turns with the time, and such a texture stays inside the effect: this one stands still.
        var still = ProceduralResourceSchema.ReadEffective(moving);
        still = still with { Operations = [.. still.Operations.Select(op => op.Kind == ProceduralResourceSchema.NoiseKind
            ? op with { Values = [.. op.Values.Select((value, index) => index is 2 or 3 ? 0 : value)] } : op)] };
        var texture = ProceduralGraph.WithRecipe(moving with { ChildGraph = null }, still, ownStages: false);
        var first = sample with { AssetId = Guid.NewGuid(), Nodes = [.. sample.Nodes.Select(n => n.Id == texture.Id ? texture : n)] };
        var recipe = ProceduralResourceSchema.Default("ProceduralTexture");
        var second = first with { Nodes = [.. first.Nodes.Select(n => n.Id == texture.Id
            ? ProceduralGraph.WithRecipe(n with { ChildGraph = null }, recipe, ownStages: false) : n)] };
        // The node with another name, which no file can have.
        var third = first with { Nodes = [.. first.Nodes.Select(n => n.Id == texture.Id ? n with { Name = "Flame: A/B?" } : n)] };
        var identities = new List<string>();
        foreach (var (name, snapshot) in new[] { ("TextureImport", first), ("TextureImportChanged", second), ("TextureImportRenamed", third) })
        {
            RequireStill(name, snapshot);
            var package = SpawnableGroupPackage.Compile(snapshot);
            using var render = JsonDocument.Parse(package.RootRenderConfiguration);
            var resource = render.RootElement.GetProperty("proceduralResources").EnumerateArray()
                .Single(r => r.GetProperty("kind").GetString() == "ProceduralTexture");
            if (package.AssetId != first.AssetId || resource.GetProperty("nodeId").GetGuid() != texture.Id || resource.GetProperty("inputs").GetArrayLength() != 0 ||
                resource.GetProperty("name").GetString() != (name == "TextureImportRenamed" ? "Flame: A/B?" : texture.Name))
                throw new Exception(name + ": needs the effect's id, the same texture node with its name and no connected input.");
            identities.Add(resource.GetProperty("definition").GetString()!);
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        }
        if (identities[0] == identities[1] || identities[0] != identities[2]) throw new Exception("Only TextureImportChanged has another texture.");

        // Two texture nodes with one name and different pictures, added together by the material.
        var material = first.Nodes.Single(n => ProceduralResourceSchema.Name(n.Kind) == "ProceduralMaterial");
        var other = ProceduralGraph.WithRecipe(texture with { Id = Guid.NewGuid(), ChildGraph = null }, recipe, ownStages: false);
        var slots = new[] { ProceduralResourceSchema.CreatePixel(30, 0), ProceduralResourceSchema.CreatePixel(30, 0) };
        slots[1].Values[0] = 1;
        var both = ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Blend = "additive", Operations = [.. slots, ProceduralResourceSchema.CreatePixel(17, 1) with { InputB = 2 }], OutputRegister = 3
        };
        var two = first with
        {
            Nodes = [.. first.Nodes.Select(n => n.Id == material.Id ? ProceduralGraph.WithRecipe(n with { ChildGraph = null }, both, ownStages: false) : n), other],
            Connections = [.. first.Connections, new(other.Id, material.Id, "texture1", "value")]
        };
        RequireStill("TextureImportTwo", two);
        var twice = SpawnableGroupPackage.Compile(two);
        using (var render = JsonDocument.Parse(twice.RootRenderConfiguration))
        {
            var made = render.RootElement.GetProperty("proceduralResources").EnumerateArray().Where(r => r.GetProperty("kind").GetString() == "ProceduralTexture").ToArray();
            if (made.Length != 2 || made[0].GetProperty("nodeId").GetGuid() != texture.Id || made[1].GetProperty("nodeId").GetGuid() != other.Id ||
                made.Any(r => r.GetProperty("name").GetString() != texture.Name) ||
                made[0].GetProperty("definition").GetString() == made[1].GetProperty("definition").GetString())
                throw new Exception("TextureImportTwo: needs two different textures with one name.");
        }
        File.WriteAllBytes(Path.Combine(directory, "TextureImportTwo.lfxp"), SpawnableGroupPackageBinary.Serialize(twice));
    }

    // An import makes only textures that do not change with the time.
    private static void RequireStill(string name, GraphSnapshot effect)
    {
        var incoming = effect.Connections.ToLookup(edge => edge.TargetNodeId);
        foreach (var node in effect.Nodes.Where(n => ProceduralResourceSchema.Name(n.Kind) == "ProceduralTexture"))
            if (PixelProgramCompiler.Compile("ProceduralTexture", ProceduralResourceSchema.ReadEffective(node), node, incoming).Cost.UsesTime)
                throw new Exception(name + ": its texture changes with the time, so no import makes it as an asset.");
    }
}
