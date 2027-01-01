using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

internal static class ParticleMaterialBindingTests
{
    private static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException(message);
    }
    private static NodeParameterSnapshot Param(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static GraphNodeSnapshot Node(string kind, params NodeParameterSnapshot[] parameters)
    {
        var d = GraphNodeDefinition.Find(new(kind))!;
        return RenderGraphSchema.WithDefault(new(Guid.NewGuid(), d.Kind, d.Name, 0, 0, d.PortType, d.PortCategory, Parameters: parameters));
    }

    internal static void Run()
    {
        var read = ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = "Scroll", ParameterWidth = 2 };
        var material = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), new() { Operations = [read], OutputRegister = 1 });
        var system = Node("CpuParticle") with { ChildGraph = CpuParticleSchema.CreateChild(new("CpuParticle")) };
        var child = system.ChildGraph!;
        var first = child.Nodes.Single(n => CpuParticleSchema.IsRenderer(n.Kind));
        var second = first with { Id = Guid.NewGuid(), ChildGraph = RenderGraphSchema.CreateDefault(first.Kind) };
        var boundary = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMaterial");
        GraphNodeSnapshot Link(GraphNodeSnapshot draw, string channels) => draw with
        {
            Parameters = [new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null,
                [new(read.Id, ParticleAttributeFixtures.Pin("Look"), 0, channels)]))]
        };
        first = Link(first, "XZ"); second = Link(second, "WY");
        system = system with { ChildGraph = child with
        {
            Nodes = child.Nodes.Select(n => n.Id == first.Id ? first : n).Append(second).ToArray(),
            Connections = [.. child.Connections, new(boundary.Id, second.Id, "material", "value")]
        } };
        // All raw lanes may already be in use; links must not allocate another named buffer.
        (string, string)[] sixteen = [("Look", "FloatX4"), .. Enumerable.Range(1, 3).Select(i => ($"More {i}", "FloatX4"))];
        system = ParticleAttributeFixtures.With(system, sixteen);
        var snapshot = new GraphSnapshot([material, system], [new(material.Id, system.Id, CpuParticleSchema.PortId(boundary.Id), "value")]);
        var package = SpawnableGroupPackage.Compile(snapshot);
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        var draws = render.RootElement.GetProperty("cpuParticles").EnumerateArray().ToArray();
        Require(draws.Length == 2 && draws[0].GetProperty("proceduralMaterial").GetGuid() != draws[1].GetProperty("proceduralMaterial").GetGuid(),
            "Two renderers sharing one Material must retain independent links.");
        foreach (var (draw, channels) in draws.Zip(new[] { new[] { 8, 10 }, new[] { 11, 9 } }))
        {
            var resource = render.RootElement.GetProperty("proceduralResources").EnumerateArray()
                .Single(r => r.GetProperty("nodeId").GetGuid() == draw.GetProperty("proceduralMaterial").GetGuid());
            var definition = Convert.FromBase64String(resource.GetProperty("definition").GetString()!);
            var baked = PixelProgramCompilerTests.ParticleParam(definition);
            Require(baked[3] == 1 && baked[4] == channels[0] && baked[5] == channels[1], "Renderer swizzles must be baked into the pixel program.");
            Require(resource.GetProperty("inputs").GetArrayLength() == 0, "Without a wire no input may overwrite the mapping.");
        }
        var roundtrip = JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(snapshot))!;
        Require(GraphSnapshot.ContentEquals(snapshot, roundtrip), "Renderer links must persist in project snapshots.");
        var renamed = ProceduralPixelGraph.WithRecipe(material, new() { Operations = [read with { ParameterName = "Renamed" }], OutputRegister = 1 });
        SpawnableGroupPackage.Compile(snapshot with { Nodes = [renamed, system] });
        Require(ParticleMaterialBindings.Channels(new(read.Id, "Age", 0, "XX"), 2).SequenceEqual(new[] { 1, 1 }), "Scalar attributes can broadcast.");
        try { ParticleMaterialBindings.Channels(new(read.Id, "Age", 0, "XY"), 2); throw new Exception("Invalid scalar swizzle accepted."); }
        catch (InvalidDataException) { }
        VerifyGpu(material, read.Id);
        VerifyUnwrittenGpuSources();
        VerifyRibbons();
        VerifyDynamicGpu();
        VerifyDynamicGpu(typed: true);
        VerifyUi(snapshot, system.Id, first.Id, read.Id);
        var highDraw = first with { Parameters = [new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null,
            [new(read.Id, ParticleAttributeFixtures.Pin("High"), 0, "WX")]))] };
        var highSystem = system with { ChildGraph = system.ChildGraph! with
        {
            Nodes = system.ChildGraph!.Nodes.Select(n => n.Id == first.Id ? highDraw : n).ToArray()
        } };
        highSystem = ParticleAttributeFixtures.With(highSystem, [("Look", "FloatX4"), .. Enumerable.Range(1, 14).Select(i => ($"More {i}", "FloatX4")), ("High", "FloatX4"), ("Dissolve", "Float")]);
        var highSnapshot = snapshot with { Nodes = [material, highSystem] };
        var context = ParticleMaterialBindingAuthoring.Resolve(highSnapshot, highDraw.Id)!;
        Require(ParticleMaterialBindings.CpuSources(context.System?.Parameters) is { Length: 17 } all && all[^1] is { Label: "Dissolve", Slot: 64, Width: 1 },
            "Renderer candidates are the particle's custom attributes, however many.");
        using var highRender = JsonDocument.Parse(SpawnableGroupPackage.Compile(highSnapshot).RootRenderConfiguration);
        var highDescriptor = highRender.RootElement.GetProperty("cpuParticles")[0];
        var highSlots = highDescriptor.GetProperty("materialCustomSlots");
        Require(highSlots[0].GetInt32() == 63 && highSlots[1].GetInt32() == 60,
            "High source slots must be packed into renderer-local lanes.");
        Require(!highRender.RootElement.GetProperty("cpuParticles")[1].TryGetProperty("materialCustomSlots", out _), "One renderer's packing must not change another renderer.");
        VerifyUi(highSnapshot, highSystem.Id, highDraw.Id, read.Id, "WX");
        VerifyDeclaredParameters(snapshot, material, system, first, read);
        Console.WriteLine("Renderer material links: independent swizzles, native definitions, GPU delivery, rename, UI editing and Undo passed.");
    }

    // #341: a Ribbon card of CPU or GPU particles links its material too: the draw names its own copy of the material.
    private static void VerifyRibbons()
    {
        var read = ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = "Custom0" };
        var recipe = new ProceduralRecipe { Operations = [read], OutputRegister = 1 };
        foreach (var engine in new[] { "cpu", "gpu" })
        {
            var plain = MaterialParameterFixtures.RibbonGraph(engine, "TopologyChain", recipe);
            var linked = MaterialParameterFixtures.Linked(plain, recipe);
            var material = plain.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial").Id;
            (Guid Draw, float[]? Values) Material(GraphSnapshot graph, bool reads = true)
            {
                var package = SpawnableGroupPackage.Compile(graph);
                using var render = JsonDocument.Parse(package.RootRenderConfiguration);
                using var payload = JsonDocument.Parse(engine == "gpu" ? package.RootGpuPrograms : "{}"u8.ToArray());
                var root = render.RootElement;
                var draw = engine == "cpu"
                    ? root.GetProperty("cpuParticles").EnumerateArray().Single(item => item.TryGetProperty("ribbon", out _))
                    : payload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("topologyDraws")[0];
                var id = draw.GetProperty("proceduralMaterial").GetGuid();
                var resource = root.GetProperty("proceduralResources").EnumerateArray().Single(item => item.GetProperty("nodeId").GetGuid() == id);
                var definition = Convert.FromBase64String(resource.GetProperty("definition").GetString()!);
                return (id, reads ? PixelProgramCompilerTests.ParticleParam(definition) : null);
            }
            // A parameter without a link takes the attribute with its name, so a colour stands in for it where the link is not the point.
            var other = ProceduralResourceSchema.CreatePixel(37, 0);
            var unlinked = MaterialParameterFixtures.RibbonGraph(engine, "TopologyChain", new ProceduralRecipe { Operations = [other], OutputRegister = 1 });
            Require(Material(unlinked, reads: false).Draw == unlinked.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial").Id,
                "A Ribbon card without links draws the Procedural Material itself.");
            if (engine == "cpu")
            {
                try { SpawnableGroupPackage.Compile(plain); throw new Exception("A CPU ribbon read a silent 0."); }
                catch (InvalidDataException error) when (error.Message.Contains("'Custom0' has no link", StringComparison.Ordinal)) { }
            }
            var own = Material(linked);
            Require(own.Draw != material && own.Values![3] == 1 && own.Values[4] == 8, "A Ribbon card's link must reach its own copy of the material.");
            // A parameter that reaches no pixel keeps its link, and the draw names a material that the package holds.
            var spare = read with { Id = Guid.NewGuid(), ParameterName = "Spare" };
            var both = new ProceduralRecipe { Operations = [other, spare], OutputRegister = 1 };
            Material(MaterialParameterFixtures.Linked(MaterialParameterFixtures.RibbonGraph(engine, "TopologyChain", both),
                new() { Operations = [spare], OutputRegister = 1 }), reads: false);
            SpriteHoldsItsMaterial(engine, both, spare);
            var card = linked.Nodes.SelectMany(node => node.ChildGraph?.Nodes ?? []).Single(node => RibbonRendererSchema.Is(node.Kind));
            Require(ParticleMaterialBindingAuthoring.Resolve(linked, card.Id) is { Parameters.Length: 1, Topology: null } context && context.IsGpu == (engine == "gpu"),
                "The inspector offers the links of a Ribbon card of particles.");
            if (engine == "cpu") // a high slot takes a free lane
                Require(SpawnableGroupPackage.Compile(ParticleAttributeFixtures.With(MaterialParameterFixtures.Linked(plain, recipe, "High"),
                    [(MaterialParameterFixtures.Custom, "Float"), .. ParticleAttributeFixtures.Floats(59), ("High", "Float")])) is { } high && JsonDocument.Parse(high.RootRenderConfiguration)
                    .RootElement.GetProperty("cpuParticles").EnumerateArray().Single(item => item.TryGetProperty("ribbon", out _)).GetProperty("materialCustomSlots")[0].GetInt32() == 60,
                    "A CPU ribbon packs a high channel into a free lane.");
            else Rejected(MaterialParameterFixtures.Linked(plain, recipe, "Custom3"));
            if (engine == "gpu") // a name that nothing has, and #225: any named attribute, which the strip's points carry
            {
                Rejected(MaterialParameterFixtures.Linked(plain, recipe, "GpuCustom:" + Guid.NewGuid().ToString("N")));
                Require(Material(MaterialParameterFixtures.Linked(plain, recipe, ParticleMaterialBindings.GpuAttribute(new("Look", LiberaFx.Converter.Gpu.GpuType.Float3)))).Draw != material,
                    "A GPU ribbon's link takes a named attribute.");
            }
        }
        var direct = MaterialParameterFixtures.RibbonGraph("direct", "", recipe);
        var directCard = direct.Nodes.SelectMany(node => node.ChildGraph?.Nodes ?? []).Single(node => RibbonRendererSchema.Is(node.Kind));
        Require(ParticleMaterialBindingAuthoring.Resolve(direct, directCard.Id) is null, "A ribbon of points has no particle values to link.");
        Rejected(MaterialParameterFixtures.Linked(direct, recipe));

        static void SpriteHoldsItsMaterial(string engine, ProceduralRecipe recipe, ProceduralPixelOperation linked)
        {
            var graph = MaterialParameterFixtures.RendererGraph(engine + "-sprite", recipe, node => node with { Parameters = [.. node.Parameters ?? [],
                new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null, [new(linked.Id,
                    engine == "gpu" ? ParticleMaterialBindings.GpuAttribute(new("Custom0", LiberaFx.Converter.Gpu.GpuType.Float)) : ParticleAttributeFixtures.Pin(MaterialParameterFixtures.Custom), 0)]))] });
            var package = SpawnableGroupPackage.Compile(graph);
            using var render = JsonDocument.Parse(package.RootRenderConfiguration);
            var text = render.RootElement.GetRawText() + (engine == "gpu" ? System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms) : "");
            var named = System.Text.RegularExpressions.Regex.Matches(text, "\"proceduralMaterial\":\"([0-9a-f-]{36})\"").Select(match => Guid.Parse(match.Groups[1].Value)).ToArray();
            Require(named.Length != 0 && named.All(id => render.RootElement.GetProperty("proceduralResources").EnumerateArray().Any(item => item.GetProperty("nodeId").GetGuid() == id)),
                $"The {engine} sprite names a material that the package does not hold.");
        }

        static void Rejected(GraphSnapshot graph)
        {
            try { SpawnableGroupPackage.Compile(graph); }
            catch (Exception error) when (error.ToString().Contains("Ribbon renderer", StringComparison.Ordinal)) { return; }
            throw new Exception("A link that a ribbon cannot pass was accepted.");
        }
    }

    private static void VerifyDeclaredParameters(GraphSnapshot snapshot, GraphNodeSnapshot material,
        GraphNodeSnapshot system, GraphNodeSnapshot draw, ProceduralPixelOperation first)
    {
        var duplicate = ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = first.ParameterName, ParameterWidth = 2 };
        var unused = ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = "Unused", ParameterWidth = 2 };
        var recipe = new ProceduralRecipe { Operations = [first, duplicate, unused,
            ProceduralResourceSchema.CreatePixel(17, 1) with { InputB = 2 }], OutputRegister = 4 };
        var next = ProceduralResourceSchema.CreatePixel(38, 0, [ProceduralResourceSchema.CreatePixel(38, 0)]);
        Require(next.ParameterName == "Parameter2", "New parameter nodes need distinct default names.");
        material = ProceduralPixelGraph.WithRecipe(material, recipe);
        ParticleMaterialBinding[] links = [new(first.Id, "Age", 0, "XX"), new(duplicate.Id, "Color", 0, "ZW"), new(unused.Id, "Seed", 0, "XX")];
        draw = draw with { Parameters = [new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(null, links))] };
        // The other card shares the material, so it needs the links too.
        system = system with { ChildGraph = system.ChildGraph! with { Nodes = system.ChildGraph!.Nodes.Select(n =>
            n.Id == draw.Id ? draw : CpuParticleSchema.IsRenderer(n.Kind) ? n with { Parameters = draw.Parameters } : n).ToArray() } };
        snapshot = snapshot with { Nodes = [material, system] };
        Require(ParticleMaterialBindingAuthoring.Resolve(snapshot, draw.Id)!.Parameters.Length == 3,
            "Disconnected parameters and repeated names must remain separate inspector rows.");
        void CheckPackage(SpawnableGroupPackage package)
        {
            using var json = JsonDocument.Parse(package.RootRenderConfiguration);
            var specialized = json.RootElement.GetProperty("proceduralResources").EnumerateArray().Where(r => r.GetProperty("nodeId").GetGuid() != material.Id)
                .Select(r => PixelProgramCompilerTests.ParticleParams(r.GetProperty("definition").GetBytesFromBase64()).ToArray())
                .First(reads => reads.Length == 2 && reads.All(values => values[3] == 1));
            Require(specialized.Select(values => values[4]).Order().SequenceEqual([1f, 6f]),
                "Two same-named Param nodes need independent compiled renderer links.");
        }
        CheckPackage(SpawnableGroupPackage.Compile(snapshot));
        var state = new GpuEditorState();
        state = state with { ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white") };
        var flow = state.Program.Flow.Single(f => f.Kind == LiberaFx.Converter.Gpu.FlowKind.RenderSprite);
        var gpu = WithGpuLinks(Node("GpuParticle", new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))),
            links, flow.Id);
        var (gpuWithPins, gpuPin) = GpuRenderGraph.RendererPin(gpu);
        CheckPackage(SpawnableGroupPackage.Compile(new([material, gpuWithPins], [new(material.Id, gpu.Id, gpuPin, "value")])));
        // Selecting the disconnected node as output activates its retained link.
        var active = ProceduralPixelGraph.WithRecipe(material, recipe with { OutputRegister = 3 });
        SpawnableGroupPackage.Compile(snapshot with { Nodes = [active, system] });

        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()); graph.InitializeFromSnapshot(snapshot);
        graph.EnterGraph(graph.GetNode(system.Id)); graph.SelectNode(graph.GetNode(draw.Id));
        using var pane = new LiberaFx.ViewModels.Panels.NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        var inspector = new LiberaFx.Views.Panels.NodePropertiesView { DataContext = pane };
        var window = new Window { Content = inspector, Width = 420, Height = 800 };
        try
        {
            window.Show(); window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
            var editor = inspector.GetVisualDescendants().OfType<ParticleMaterialBindingsView>().Single();
            Require(editor.GetVisualDescendants().OfType<Grid>().Count(g => g.Name == "ParticleMaterialParameterRow") == 3,
                "Selecting CPU Draw must show every parameter directly in the real inspector.");
            var source = editor.GetVisualDescendants().OfType<ComboBox>().Single(c => c.Name == "ParticleMaterialSource" && Equals(c.Tag, unused.Id));
            source.SelectedIndex = 2; Dispatcher.UIThread.RunJobs();
            Require(ParticleMaterialBindings.Read(graph.GetNode(draw.Id).Parameters).Single(b => b.ParameterId == unused.Id).Attribute == "Age",
                "Disconnected parameters must remain editable in the inspector.");
            graph.History.Undo(); Dispatcher.UIThread.RunJobs();
            Require(ParticleMaterialBindings.Read(graph.GetNode(draw.Id).Parameters).Single(b => b.ParameterId == unused.Id).Attribute == "Seed",
                "Inspector link edits must support Undo.");
            if (Environment.GetEnvironmentVariable("LIBERAFX_PARTICLE_MATERIAL_UI_PROOF") is { } output)
            {
                Directory.CreateDirectory(output); window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
                using var bitmap = new RenderTargetBitmap(new PixelSize(420, 800)); bitmap.Render(inspector);
                bitmap.Save(Path.Combine(output, "particle-material-inspector.png"), PngBitmapEncoderOptions.Default);
            }
        }
        finally { window.Close(); }
    }

    private static void VerifyGpu(GraphNodeSnapshot material, Guid parameter)
    {
        var state = new GpuEditorState();
        List<LiberaFx.Converter.Gpu.AttributeDeclaration> attributes = [.. state.Program.Attributes, new("Custom0", LiberaFx.Converter.Gpu.GpuType.Float), new("Custom2", LiberaFx.Converter.Gpu.GpuType.Float)];
        var options = new LiberaFx.Converter.Gpu.DslLoweringOptions { AttributeDeclarations = attributes };
        state = state with { ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"), Program = state.Program with { Attributes = attributes } };
        var flow = state.Program.Flow.Single(f => f.Kind == LiberaFx.Converter.Gpu.FlowKind.RenderSprite);
        var gpu = WithGpuLinks(Node("GpuParticle", new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))),
            [new(parameter, ParticleMaterialBindings.GpuAttribute(new("Custom0", LiberaFx.Converter.Gpu.GpuType.Float)), 0, "XX")], flow.Id);
        var (gpuWithPins, gpuPin) = GpuRenderGraph.RendererPin(gpu);
        var package = SpawnableGroupPackage.Compile(new([material, gpuWithPins], [new(material.Id, gpu.Id, gpuPin, "value")]));
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        using var programs = JsonDocument.Parse(package.RootGpuPrograms);
        var materialId = programs.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0].GetProperty("proceduralMaterial").GetGuid();
        Require(render.RootElement.GetProperty("proceduralResources").EnumerateArray().Any(r => r.GetProperty("nodeId").GetGuid() == materialId),
            "GPU deliveries must reference their specialized Material in the same render configuration.");
        if (Environment.GetEnvironmentVariable("LIBERAFX_PARTICLE_MATERIAL_FIXTURES") is { } output)
        {
            var spawn = LiberaFx.Converter.Gpu.GpuDsl.Compile("""
                @Position = float3(0, 0, 0);
                @Velocity = float3(0, 0, 0);
                @Lifetime = 5;
                @Size = float2(0.8, 0.8);
                @Color = float4(1, 1, 1, 1);
                @Custom2 = 0.75;
                """, "spawn", LiberaFx.Converter.Gpu.KernelStage.Spawn, options: options);
            var update = LiberaFx.Converter.Gpu.GpuDsl.Compile("@Velocity = float3(0, 0, 0);", "update", LiberaFx.Converter.Gpu.KernelStage.Update, options: options);
            var gpuState = state with { Program = state.Program with
            {
                Capacity = 8, InitialBurst = 0, SpawnRate = 0, Kernels = [spawn, update]
            } };
            var scalar = ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = "Brightness" };
            var gpuMaterial = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), new() { Operations = [scalar], OutputRegister = 1 });
            var gpuNode = WithGpuLinks(gpu with { ChildGraph = Bursting(gpu.Id, 1), Parameters = [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(gpuState, GpuParticleEditorService.Json))] },
                [new(scalar.Id, ParticleMaterialBindings.GpuAttribute(new("Custom2", LiberaFx.Converter.Gpu.GpuType.Float)), 0, "X")], flow.Id);
            var compiled = GpuParticleEditorService.Compile(gpuState);
            File.WriteAllText(Path.Combine(output, "GpuRendererLinked.node.txt"), gpuNode.Id.ToString("D"));
            var start = Node("OnStart");
            var sequence = Node("Sequence");
            var delay = Node("Delay", Param("seconds", "float", 5d));
            File.WriteAllBytes(Path.Combine(output, "GpuRendererLinked.lfxp"), SpawnableGroupPackageBinary.Serialize(
                SpawnableGroupPackage.Compile(new GraphSnapshot([GpuRenderGraph.RendererPin(gpuNode).Node, gpuMaterial, start, sequence, delay],
                    [new(gpuMaterial.Id, gpuNode.Id, GpuRenderGraph.RendererPin(gpuNode).Pin, "value"), new(start.Id, sequence.Id, "signal", "then"),
                        new(sequence.Id, gpuNode.Id, BurstPin(gpuNode.Id), "then_0"), new(sequence.Id, delay.Id, "signal", "then_1")])
                    { AutoDestroyWhenIdle = false })));
        }
    }

    // An Emission stage that gives this many particles for each Signal at its Burst pin.
    private static GraphSnapshot Bursting(Guid particle, int count) => new([ParticleEmission.Create(particle, 0, 0, count, externalBurst: true)], []);
    private static string BurstPin(Guid particle) => ParticleEmission.PortId(ParticleEmission.DerivedId(particle, "burstSignal"));

    private static void VerifyDynamicGpu(bool typed = false)
    {
        var state = new GpuEditorState();
        var attributes = state.Program.Attributes.Concat(Enumerable.Range(0, 20).Select(i => new LiberaFx.Converter.Gpu.AttributeDeclaration($"Data{i:D2}", LiberaFx.Converter.Gpu.GpuType.Float4) { Key = Guid.NewGuid() })).ToList();
        if (typed) attributes.AddRange(new[] {
            new LiberaFx.Converter.Gpu.AttributeDeclaration("Signed", LiberaFx.Converter.Gpu.GpuType.Int) { Key = Guid.NewGuid() },
            new LiberaFx.Converter.Gpu.AttributeDeclaration("Count", LiberaFx.Converter.Gpu.GpuType.UInt) { Key = Guid.NewGuid() },
            new LiberaFx.Converter.Gpu.AttributeDeclaration("Enabled", LiberaFx.Converter.Gpu.GpuType.Bool) { Key = Guid.NewGuid() },
            // #225: nothing writes it. The material adds it to its result, so the engines' picture is right only when it reads 0.
            new LiberaFx.Converter.Gpu.AttributeDeclaration("Unwritten", LiberaFx.Converter.Gpu.GpuType.Float) { Key = Guid.NewGuid() } });
        var options = new LiberaFx.Converter.Gpu.DslLoweringOptions { AttributeDeclarations = attributes };
        var text = "@Position = float3(particleId * 1.2 - 0.6, 0, 0); @Velocity = float3(0,0,0); @Lifetime = 5; @Size = float2(0.8,0.8); @Color = float4(1,1,1,1);\n" +
            string.Join("\n", Enumerable.Range(0, 20).Select(i => $"@Data{i:D2} = float4(0,0,0,{(i == 19 ? "particleId * 0.5 + 0.25" : "0")});"));
        if (typed) text += "\n@Signed = -7i; @Count = 3u; @Enabled = true;";
        var spawn = LiberaFx.Converter.Gpu.GpuDsl.Compile(text, "spawn", LiberaFx.Converter.Gpu.KernelStage.Spawn, options: options);
        var updateText = "@Velocity = float3(0,0,0); @Data19 = @Data19;";
        if (typed) updateText += " @Signed = @Signed; @Count = @Count; @Enabled = @Enabled;";
        var update = LiberaFx.Converter.Gpu.GpuDsl.Compile(updateText, "update", LiberaFx.Converter.Gpu.KernelStage.Update, options: options);
        state = state with { Program = state.Program with { Capacity = 8, InitialBurst = 0, SpawnRate = 0, Attributes = attributes, Kernels = [spawn, update] },
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white") };
        var compiled = GpuParticleEditorService.Compile(state);
        Require(compiled.Record.NamedNumbers == (typed ? 83 : 80) && compiled.RegisterKernels.All(k => BitConverter.ToUInt32(k.SerializeLittleEndian(), 4) == LiberaFx.Models.FormatVersions.GpuPacket &&
                BitConverter.ToUInt32(k.SerializeLittleEndian(), 52) == compiled.ParticleLayout),
            "Named attributes need rows of the particle that the LGPK header names.");
        var fields = ParticleMaterialBindings.GpuSources(state.Program);
        var recipe = ParticleMaterialTests.ManyParameterRecipe();
        if (typed)
        {
            var reads = new[] { "Data19", "Signed", "Count", "Enabled" }.Select(name =>
                ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = name }).ToArray();
            var constant = ProceduralResourceSchema.CreatePixel(1, 0);
            var values = (float[])constant.Values.Clone(); Array.Fill(values, 4f, 0, 4);
            recipe = new() { Operations = [.. reads, constant with { Values = values },
                ProceduralResourceSchema.CreatePixel(17, 2) with { InputB = 3 },
                ProceduralResourceSchema.CreatePixel(17, 6) with { InputB = 5 },
                ProceduralResourceSchema.CreatePixel(18, 1) with { InputB = 4 },
                ProceduralResourceSchema.CreatePixel(17, 7) with { InputB = 8 },
                ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = "Unwritten" },
                ProceduralResourceSchema.CreatePixel(17, 9) with { InputB = 10 }], OutputRegister = 11 };
        }
        var links = recipe.Operations.Where(op => op.Kind == 38).Select((op, i) =>
        {
            var field = fields.Single(f => f.Label == (typed ? op.ParameterName : $"Data{i:D2}"));
            return new ParticleMaterialBinding(op.Id, field.Attribute, field.Slot, field.Width == 4 ? "W" : "X");
        }).ToArray();
        var flow = state.Program.Flow.Single(f => f.Kind == LiberaFx.Converter.Gpu.FlowKind.RenderSprite);
        var material = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), recipe);
        var particle = Node("GpuParticle", new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        var gpu = WithGpuLinks(particle with { ChildGraph = Bursting(particle.Id, 2) },
            links, flow.Id);
        var start = Node("OnStart"); var sequence = Node("Sequence"); var delay = Node("Delay", Param("seconds", "float", 5d));
        var graph = new GraphSnapshot([material, GpuRenderGraph.RendererPin(gpu).Node, start, sequence, delay],
            [new(material.Id, gpu.Id, GpuRenderGraph.RendererPin(gpu).Pin, "value"), new(start.Id, sequence.Id, "signal", "then"),
                new(sequence.Id, gpu.Id, BurstPin(gpu.Id), "then_0"), new(sequence.Id, delay.Id, "signal", "then_1")]) { AutoDestroyWhenIdle = false };
        var package = SpawnableGroupPackage.Compile(graph);
        if (!typed) VerifyGpuUi(graph, gpu.Id, flow.Id, recipe.Operations[19].Id, links[19]);
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        Require(render.RootElement.GetProperty("proceduralResources").EnumerateArray().Any(r => PixelProgramCompilerTests.ParticleParams(r.GetProperty("definition").GetBytesFromBase64())
            .Any(values => values[4] > 23)), "GPU material links must retain attributes beyond four Vector4 blocks.");
        var old = attributes.Single(a => a.Id == (typed ? "Data19" : "Data00"));
        var newId = typed ? "ARenamed" : "Renamed"; // from the last Float4 to the first, or from the first to the last
        var renamed = attributes.Select(a => a.Id == old.Id ? a with { Id = newId, Key = LiberaFx.Converter.Gpu.ParticleAbi.AttributeKey(a) } : a).ToArray();
        Require(ParticleMaterialBindings.ResolveGpuSource(links[0], ParticleMaterialBindings.GpuSources(Renamed(state.Program, old.Id, newId, renamed))).Slot != links[0].Slot,
            "GPU source identity must survive a rename which changes storage offsets.");
        if (Environment.GetEnvironmentVariable("LIBERAFX_PARTICLE_MATERIAL_FIXTURES") is { } output)
        {
            var name = typed ? "GpuTyped" : "GpuDynamic";
            File.WriteAllText(Path.Combine(output, name + ".node.txt"), gpu.Id.ToString("D"));
            File.WriteAllBytes(Path.Combine(output, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        }
    }

    /// <summary>#225: a material can link an attribute nothing writes (its slot is past the particle's last word, which reads 0),
    /// and the other slots are the places in the compiled particle, the words of the constraint solver included.</summary>
    private static void VerifyUnwrittenGpuSources()
    {
        var rope = LiberaFx.Converter.Gpu.GpuConstraintSamples.CreateRope();
        var heat = new LiberaFx.Converter.Gpu.AttributeDeclaration("Heat", LiberaFx.Converter.Gpu.GpuType.Float);
        var tension = new LiberaFx.Converter.Gpu.AttributeDeclaration(LiberaFx.Converter.Gpu.GpuConstraints.TensionAttribute, LiberaFx.Converter.Gpu.GpuType.Float);
        rope = rope with { Attributes = [.. rope.Attributes, heat, tension] };
        var compiled = LiberaFx.Converter.Gpu.GpuCompiler.Compile(rope);
        var sources = ParticleMaterialBindings.GpuSources(rope);
        var stored = compiled.GetExportMetadata().CustomAttributes!.ToDictionary(item => item.Id, item => item.Word);
        Require(!stored.ContainsKey("Heat") && sources.Single(item => item.Label == "Heat").Slot == compiled.Record.Words,
            "A link to an attribute nothing writes reads past the particle's last word.");
        Require(stored[tension.Id] > 0 && sources.Single(item => item.Label == tension.Id).Slot == stored[tension.Id],
            "A link to Tension reads the word the solver writes.");
    }

    private static LiberaFx.Converter.Gpu.GpuProgram Renamed(LiberaFx.Converter.Gpu.GpuProgram program, string id, string newId,
        IReadOnlyList<LiberaFx.Converter.Gpu.AttributeDeclaration> attributes) => program with
    {
        Attributes = [.. attributes],
        Kernels = program.Kernels.Select(kernel => kernel with
        {
            Nodes = kernel.Nodes.Select(node => node.Attribute == id ? node with { Attribute = newId } : node).ToList(),
            Writes = kernel.Writes.Select(write => write.Attribute == id ? write with { Attribute = newId } : write).ToList()
        }).ToList()
    };

    /// <summary>#181: a GPU Particle whose render step <paramref name="flowId"/> keeps <paramref name="links"/> on its renderer card.</summary>
    internal static GraphNodeSnapshot WithGpuLinks(GraphNodeSnapshot gpu, IReadOnlyList<ParticleMaterialBinding> links, string? flowId = null)
    {
        var node = GpuRenderGraph.RendererPin(gpu, flowId: flowId).Node;
        var flow = flowId ?? GpuParticleEditorService.ReadState(node).Program.Flow.First(f => f.Kind == LiberaFx.Converter.Gpu.FlowKind.RenderSprite).Id;
        var card = GpuRenderGraph.Renderer(node.ChildGraph!, flow)!;
        var linked = card with { Parameters = [.. (card.Parameters ?? []).Where(p => p.Id != ParticleMaterialBindings.ParameterId),
            new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.Write(card.Parameters, links))] };
        return node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(n => n.Id == card.Id ? linked : n)] } };
    }

    private static IReadOnlyList<ParticleMaterialBinding> GpuLinks(GraphWorkspaceViewModel graph, Guid node, string flow) =>
        ParticleMaterialBindings.Read(GpuRenderGraph.Renderer(graph.CreateSnapshot().Nodes.Single(n => n.Id == node).ChildGraph!, flow)!.Parameters);

    private static void VerifyGpuUi(GraphSnapshot snapshot, Guid node, string flow, Guid parameter, ParticleMaterialBinding original)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()); graph.InitializeFromSnapshot(snapshot);
        var workspace = new LiberaFx.Views.Gpu.GpuWorkspaceView(); workspace.Open(graph, node);
        const System.Reflection.BindingFlags fields = System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic;
        var inspector = (ScrollViewer)(typeof(LiberaFx.Views.Gpu.GpuWorkspaceView).GetField("GpuInspectorHost", fields)?.GetValue(workspace)
            ?? typeof(LiberaFx.Views.Gpu.GpuWorkspaceView).GetProperty("GpuInspectorHost", fields)!.GetValue(workspace)!);
        var layout = new Grid { ColumnDefinitions = new ColumnDefinitions("*,420") };
        layout.Children.Add(workspace); Grid.SetColumn(inspector, 1); layout.Children.Add(inspector);
        var window = new Window { Content = layout, Width = 1100, Height = 700 };
        ParticleMaterialBindingsView Panel() => inspector.GetVisualDescendants().OfType<ParticleMaterialBindingsView>().Single();
        try
        {
            window.Show(); Dispatcher.UIThread.RunJobs();
            Require(!workspace.GetVisualDescendants().OfType<ParticleMaterialBindingsView>().Any(),
                "GPU flow cards must leave the parameter table in the inspector.");
            var beforePreview = graph.CreateSnapshot();
            workspace.GetVisualDescendants().OfType<Button>().Single(b => b.Name == "OpenRenderGraph" && Equals(b.Tag, flow))
                .RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
            Require(
                GraphSnapshot.ContentEquals(beforePreview, graph.CreateSnapshot()),
                "Every GPU sprite step offers its renderer's Render Graph without modifying the graph.");
            var source = Panel().GetVisualDescendants().OfType<ComboBox>().Single(c => c.Name == "ParticleMaterialSource" && Equals(c.Tag, parameter));
            Require(source.SelectedItem?.ToString() == "Data19", "GPU cards must show the authored custom name.");
            source.SelectedItem = source.Items.Cast<object>().Single(item => item.ToString() == "Data00");
            Dispatcher.UIThread.RunJobs();
            Require(GpuLinks(graph, node, flow).Single(b => b.ParameterId == parameter).Attribute != original.Attribute,
                "Selecting a GPU custom field must save its stable identity.");
            graph.History.Undo(); Dispatcher.UIThread.RunJobs();
            var editor = workspace.Workspace!;
            editor.Edit(new() { Action = "attribute-rename", NodeId = "Data19", Text = "Brightness" });
            Dispatcher.UIThread.RunJobs(); window.UpdateLayout();
            source = Panel().GetVisualDescendants().OfType<ComboBox>().Single(c => c.Name == "ParticleMaterialSource" && Equals(c.Tag, parameter));
            Require(source.SelectedItem?.ToString() == "Brightness" &&
                GpuLinks(graph, node, flow).Single(b => b.ParameterId == parameter).Attribute == original.Attribute,
                "GPU card links must survive attribute rename and storage reorder.");
        }
        finally { workspace.CloseWorkspace(); window.Close(); }
    }

    private static void VerifyUi(GraphSnapshot snapshot, Guid systemId, Guid drawId, Guid parameterId, string previousComponents = "XZ")
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()); graph.InitializeFromSnapshot(snapshot);
        Require(graph.EnterGraph(graph.GetNode(systemId)), "CPU flow must open.");
        var panel = new ParticleMaterialBindingsView(graph, drawId);
        var window = new Window { Content = panel, Width = 680, Height = 560 };
        try
        {
            window.Show(); Dispatcher.UIThread.RunJobs();
            var details = panel.GetVisualDescendants().OfType<Expander>().Last(); details.IsExpanded = true;
            window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
            var source = panel.GetVisualDescendants().OfType<ComboBox>().First();
            source.SelectedIndex = 2; // Age
            Dispatcher.UIThread.RunJobs();
            Require(ParticleMaterialBindings.Read(graph.GetNode(drawId).Parameters).Single().Attribute == "Age", "The renderer card must save attribute selection.");
            graph.History.Undo(); Dispatcher.UIThread.RunJobs();
            Require(ParticleMaterialBindings.Read(graph.GetNode(drawId).Parameters).Single().Components == previousComponents, "Undo must restore the prior source and swizzle.");
            var context = ParticleMaterialBindingAuthoring.Resolve(graph.CreateSnapshot(), drawId)!;
            Require(context.Parameters.Single().Id == parameterId, "The card must resolve the Material outside the CPU child graph.");
            if (ParticleMaterialBindings.CpuSources(context.System?.Parameters).Any(item => item.Label == "Dissolve"))
            {
                source = panel.GetVisualDescendants().OfType<ComboBox>().First();
                source.SelectedItem = source.Items.Cast<object>().Single(item => item.ToString() == "Dissolve");
                Dispatcher.UIThread.RunJobs();
                var selected = ParticleMaterialBindings.Read(graph.GetNode(drawId).Parameters).Single();
                Require(selected.Attribute == ParticleAttributeFixtures.Pin("Dissolve") && selected.Components == "XX", "Selecting an attribute must save its name, with scalar broadcast.");
            }
            if (Environment.GetEnvironmentVariable("LIBERAFX_PARTICLE_MATERIAL_UI_PROOF") is { } output)
            {
                Directory.CreateDirectory(output); window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
                using var bitmap = new RenderTargetBitmap(new PixelSize(680, 560)); bitmap.Render(panel);
                bitmap.Save(Path.Combine(output, "renderer-material-links.png"), PngBitmapEncoderOptions.Default);
            }
        }
        finally { window.Close(); }
    }
}
