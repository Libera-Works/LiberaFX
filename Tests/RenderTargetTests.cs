using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Graph;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// Render targets R1 (docs/design/post-process.md §1.2–§1.5, §5 R1, #112): the project's slot list, Target cards above
// unchanged renderers, "target" in CPU particle / GPU renderer binding / Direct Draw payloads, the Procedural Material
// RGBA output mapping and the builtin:distortion-ring preset.
public static class RenderTargetTests
{
    private const string Slot = "Distortion";

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static GraphNodeDefinition Definition(string typeName) =>
        GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);

    private static GraphNodeSnapshot Node(string typeName, double x = 0, double y = 0, GraphSnapshot? child = null,
        IReadOnlyList<NodeParameterSnapshot>? parameters = null)
    {
        var definition = Definition(typeName);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, x, y, definition.PortType, definition.PortCategory,
            ChildGraph: child, Parameters: parameters);
    }

    private static NodeParameterSnapshot TargetParameter(string slot) =>
        new(RenderTargets.ParameterId, "string", JsonSerializer.SerializeToElement(slot));

    private static GraphNodeSnapshot WithTarget(GraphNodeSnapshot node, string? slot) => slot is null ? node : node with
    {
        Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != RenderTargets.ParameterId), TargetParameter(slot)]
    };

    /// <summary>A Procedural Material with the builtin:distortion-ring recipe. Its stages have ids of their own, so that a document can hold several.</summary>
    public static GraphNodeSnapshot RingMaterial() => ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial", 0, 300), ProceduralResourceSchema.MaterialPreset(ProceduralResourceSchema.DistortionRingPreset), ownStages: false);

    // #343: (0.2, 0.2, 0) where the opacity, which rises with U, is 0.25 or more.
    private static GraphNodeSnapshot MaskedMaterial(float red = .2f, float green = .2f, float blue = 0, float cutoff = .25f)
    {
        var colour = ProceduralResourceSchema.CreatePixel(1, 0);
        (colour.Values[0], colour.Values[1], colour.Values[2]) = (red, green, blue);
        return ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial", 0, 300), new ProceduralRecipe
        {
            Blend = "masked", Cutoff = cutoff, OutputRegister = 3,
            Operations = [colour, ProceduralResourceSchema.CreatePixel(4, 0), ProceduralResourceSchema.CreatePixel(29, 1) with { InputB = 2 }]
        });
    }

    // Renderers of a CPU particle or Direct Draw child graph drawing into `slot`, material wired to its Material input.
    private static GraphSnapshot Targeted(GraphSnapshot child, string? slot) => child with
    {
        Nodes = child.Nodes.Select(node => CpuParticleSchema.IsRenderer(node.Kind) || CpuParticleSchema.IsRibbonRenderer(node.Kind)
            ? WithTarget(node, slot) : node).ToArray()
    };

    /// <summary>The default CPU particle with its sprite renderer under a Render Texture target (or the Framebuffer).</summary>
    public static GraphSnapshot CpuSample(out GraphNodeSnapshot system, string? slot = Slot, bool material = true)
    {
        var particle = Definition("CpuParticle");
        var child = Targeted(CpuParticleSchema.CreateChild(particle.Kind), slot);
        system = new GraphNodeSnapshot(Guid.NewGuid(), particle.Kind, "Shock wave particles", 400, 80, particle.PortType,
            particle.PortCategory, ChildGraph: child);
        if (!material) return new([system], []) { AutoDestroyWhenIdle = false };
        var input = child.Nodes.First(node => CpuParticleSchema.IsRendererInput(node.Kind));
        var ring = RingMaterial();
        return new([ring, system], [new(ring.Id, system.Id, CpuParticleSchema.PortId(input.Id), "value")]) { AutoDestroyWhenIdle = false };
    }

    /// <summary>A Direct Draw at (1, 2, 3): one 1 m camera-facing sprite quad, colour alpha 1, drawing the ring into the slot.</summary>
    public static GraphSnapshot DirectSample(out GraphNodeSnapshot draw, string? slot = Slot, GraphNodeSnapshot? material = null)
    {
        var child = Targeted(CpuParticleSchema.CreateChild(DirectDrawSchema.Kind), slot);
        draw = Node(DirectDrawSchema.KindName, 400, 80, child);
        var matrix = Node("MatrixCompose", 80, 80, parameters:
        [
            new("row0", "vector4", JsonSerializer.SerializeToElement(new double[] { 1, 0, 0, 1 })),
            new("row1", "vector4", JsonSerializer.SerializeToElement(new double[] { 0, 1, 0, 2 })),
            new("row2", "vector4", JsonSerializer.SerializeToElement(new double[] { 0, 0, 1, 3 }))
        ]);
        var input = child.Nodes.First(node => CpuParticleSchema.IsRendererInput(node.Kind));
        var ring = material ?? RingMaterial();
        return new([matrix, ring, draw], [new(matrix.Id, draw.Id, "drawMatrix", "value"),
            new(ring.Id, draw.Id, CpuParticleSchema.PortId(input.Id), "value")]) { AutoDestroyWhenIdle = false };
    }

    /// <summary>The default GPU particle with its sprite render step under the slot, the ring material on its Material pin.</summary>
    public static GraphSnapshot GpuSample(out GraphNodeSnapshot gpu, string? slot = Slot)
    {
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80,
            definition.PortType, definition.PortCategory));
        var child = GpuRenderGraph.Synchronize(gpu.ChildGraph, GpuParticleEditorService.ReadState(gpu), gpu.Id);
        gpu = gpu with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => GpuRenderGraph.IsRenderer(node.Kind) ? WithTarget(node, slot) : node).ToArray()
            }
        };
        var ring = RingMaterial();
        return new([ring, gpu], [new(ring.Id, gpu.Id, GpuRenderGraph.RendererPin(gpu).Pin, "value")]) { AutoDestroyWhenIdle = false };
    }

    /// <summary>
    /// Writes cpu-distortion.lfxp, gpu-distortion.lfxp, direct-distortion.lfxp (renderers under the Distortion slot,
    /// builtin:distortion-ring material), direct-masked-distortion.lfxp (#343, the same with a masked material), direct-front-distortion.lfxp (#525) and framebuffer-default.lfxp (the default CPU particle, Framebuffer only).
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        RenderTargets.ResetCurrent();
        Directory.CreateDirectory(directory);
        void Write(string file, GraphSnapshot graph) => File.WriteAllBytes(Path.Combine(directory, file),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
        Write("cpu-distortion.lfxp", CpuSample(out _));
        Write("gpu-distortion.lfxp", GpuSample(out _));
        Write("direct-distortion.lfxp", DirectSample(out _));
        Write("direct-masked-distortion.lfxp", DirectSample(out _, material: MaskedMaterial()));
        // #525: the same ring, and a quad at its place that says "in front" (B = 1) in its right half.
        var (bent, front) = (DirectSample(out _), DirectSample(out _, material: MaskedMaterial(0, 0, 1, .5f)));
        Write("direct-front-distortion.lfxp", new([.. bent.Nodes, .. front.Nodes], [.. bent.Connections, .. front.Connections]) { AutoDestroyWhenIdle = false });
        Write("framebuffer-default.lfxp", CpuSample(out _, null, material: false));
        Write("slot-default.lfxp", CpuSample(out _, material: false)); // #647: writes the particle's colour into the slot
        foreach (var file in new[] { "cpu-distortion.lfxp", "gpu-distortion.lfxp", "direct-distortion.lfxp", "direct-masked-distortion.lfxp", "direct-front-distortion.lfxp", "framebuffer-default.lfxp", "slot-default.lfxp" })
            Require(new FileInfo(Path.Combine(directory, file)).Length > 0, $"{file} was written.");
        RenderTargetLayerFixtures.Write(directory); // #132: models, ribbons, Engine Materials under the slot (Godot layers)
        // R4 (#132): models, ribbons, metaballs and Engine Material sprites under the Distortion slot.
        RenderTargetMeshFixtures.Write(directory);
    }

    public static void Run()
    {
        RenderTargets.ResetCurrent();
        try
        {
            Slots();
        SharedCases();
            SlotBlock();
            Cards();
            Menus();
            Cpu();
            Direct();
            Gpu();
            Metaballs();
            NoTargets();
            UnknownSlot();
            OutputMapping();
            DistortionRing();
            GlowingLines();
            BlendOverride();
        }
        finally
        {
            RenderTargets.ResetCurrent();
        }
    }

    private static string RepositoryRoot()
    {
        foreach (var start in new[] { Environment.CurrentDirectory, AppContext.BaseDirectory })
            for (var directory = new DirectoryInfo(start); directory is not null; directory = directory.Parent)
                if (File.Exists(Path.Combine(directory.FullName, "LiberaFx.slnx"))) return directory.FullName;
        throw new InvalidOperationException("Run from the repository: the shared cases of the slot list are read there.");
    }

    private static void Slots()
    {
        var defaults = RenderTargets.DefaultSlots;
        Require(defaults.Count == 1, "The default slot list is Distortion only.");
        var distortion = defaults[0];
        Require(distortion.Name == Slot && distortion.Blend == RenderTargetSlot.BlendAdd && distortion.DepthTest &&
            distortion.Clear.SequenceEqual([0d, 0, 0, 0]) && PostProcessModules.ReadsBuffer(Slot) &&
            distortion.Channels.Count == 4 &&
            distortion.Channels.Take(2).All(channel => channel.Range == RenderTargetChannel.Signed && channel.Label.Length > 0) &&
            distortion.Channels.Skip(2).All(channel => channel.Range == RenderTargetChannel.Unit),
            "Distortion: RG signed (U / V offset), Add, clear 0, depth test on, read by the module Distortion.");
        Require(ReferenceEquals(RenderTargets.Current, RenderTargets.DefaultSlots) || RenderTargets.Current.SequenceEqual(defaults),
            "Without a project list the defaults apply.");

        // Round trip and limits.
        var json = RenderTargets.SerializeSlots(defaults);
        Require(RenderTargets.ParseSlots(json).Single() is { Name: Slot, Blend: "Add" }, "A slot list round-trips: " + json);
        RenderTargetSlot Make(string name, string blend = "Max") => distortion with { Name = name, Blend = blend };
        RenderTargets.Validate(Enumerable.Range(0, RenderTargets.MaximumSlots).Select(i => Make("Slot" + i)).ToArray());
        RequireRejected(() => RenderTargets.Validate(Enumerable.Range(0, RenderTargets.MaximumSlots + 1).Select(i => Make("Slot" + i)).ToArray()),
            "at most 8", "Nine slots");
        RequireRejected(() => RenderTargets.Validate([Make("Mask"), Make("mask")]), "defined twice", "Duplicate names");
        RequireRejected(() => RenderTargets.Validate([Make("1Mask")]), "starts with a letter", "A name starting with a digit");
        RequireRejected(() => RenderTargets.Validate([Make("Mask", "Subtract")]), "Add, Max, Alpha or Multiply", "An unknown blend");
        RenderTargets.Validate([Make("Fade", RenderTargetSlot.BlendMultiply) with { ClearMode = RenderTargetSlot.ClearInUse }]);
        RequireRejected(() => RenderTargets.Validate([Make("Mask") with { ClearMode = "Never" }]), "EveryFrame or InUse", "An unknown clear mode");
        Require(distortion.ClearMode == RenderTargetSlot.ClearEveryFrame, "Distortion clears every frame.");
        Require(RenderTargets.ParseSlots("""[{"name":"Old","channels":[{},{},{},{}],"blend":"Add","clear":[0,0,0,0],"depthTest":true}]""")
            .Single().ClearMode == RenderTargetSlot.ClearEveryFrame, "A slot without clearMode clears every frame.");
        Require(RenderTargets.ParseSlots(RenderTargets.SerializeSlots([Make("Trail", RenderTargetSlot.BlendMultiply) with { ClearMode = RenderTargetSlot.ClearInUse }]))
            .Single() is { Blend: "Multiply", ClearMode: "InUse" }, "Multiply and InUse round-trip.");
        RequireRejected(() => RenderTargets.Validate([Make("Mask") with { Channels = distortion.Channels.Take(3).ToArray() }]),
            "four channels", "Three channels");
        RequireRejected(() => RenderTargets.Validate([Make("Mask") with { Clear = [0, 0, double.NaN, 0] }]), "finite RGBA clear", "A NaN clear");

        // The project's list is what the compiler resolves against.
        RenderTargets.Current = [distortion, Make("Mask")];
        Require(RenderTargets.FindSlot("Mask") is not null && RenderTargets.FreeSlots([Slot]).Single().Name == "Mask" &&
            RenderTargets.TargetOrder(["Mask", null, "Gone", Slot]).SequenceEqual([null, Slot, "Mask", "Gone"]) &&
            RenderTargets.TargetOrder([Slot]).SequenceEqual([Slot]) && RenderTargets.TargetOrder([]).Count == 0 &&
            RenderTargets.FramebufferFree([Slot]) && !RenderTargets.FramebufferFree([null, Slot]),
            "Target order: Framebuffer (only when a renderer draws into it), project slots in order, unknown last; " +
            "free slots exclude those in use.");
        RenderTargets.ResetCurrent();
    }

    /// <summary>#589: LiberaFxConverter slots writes the block of the project's list; Core's tests check what is in it.</summary>
    private static void SlotBlock()
    {
        var root = Directory.CreateTempSubdirectory("libera-slots").FullName;
        try
        {
            var (settings, output) = (Path.Combine(root, "project.lfxsettings"), Path.Combine(root, "game", "slots.bytes"));
            string Exits(int code, string label, params string[] arguments)
            {
                var start = new System.Diagnostics.ProcessStartInfo(TestEnvironment.ConverterExecutable())
                    { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true, WorkingDirectory = root };
                foreach (var argument in (string[])["slots", .. arguments]) start.ArgumentList.Add(argument);
                using var process = System.Diagnostics.Process.Start(start)!;
                var error = process.StandardError.ReadToEndAsync();
                var text = process.StandardOutput.ReadToEnd();
                process.WaitForExit();
                Require(process.ExitCode == code, $"slots, {label}: exit code {process.ExitCode}, expected {code}. {text}{error.Result}");
                return text + error.Result;
            }
            string[] Both(params string[] more) => ["--project", settings, "--output", output, .. more];
            ProjectSettingsFile.Save(settings, ProjectSettings.Empty);
            Exits(1, "--verify without a block", Both("--verify"));
            Require(!Directory.Exists(Path.GetDirectoryName(output)), "--verify writes nothing.");
            Exits(0, "a project without a list", Both());
            var standard = File.ReadAllBytes(output);
            Require(standard.AsSpan().StartsWith("LFRS"u8) && standard.Length == 75 && standard.AsSpan().EndsWith("Distortion\0"u8), "It gives the default slot.");
            ProjectSettingsFile.Save(settings, ProjectSettings.Empty with { RenderTargetSlots = [RenderTargets.DefaultSlots[0] with { Name = "Mask" }, RenderTargets.DefaultSlots[0]] });
            Exits(1, "--verify after a change", Both("--verify"));
            Require(File.ReadAllBytes(output).SequenceEqual(standard), "--verify leaves the old block.");
            Exits(0, "after a change", Both());
            Require(File.ReadAllBytes(output).AsSpan().EndsWith("Mask\0Distortion\0"u8), "The block holds the project's slots, in their order.");
            var old = new DateTime(2020, 1, 1, 0, 0, 0, DateTimeKind.Utc);
            File.SetLastWriteTimeUtc(output, old);
            Exits(0, "nothing to do", Both());
            Exits(0, "--verify", Both("--verify"));
            Require(File.GetLastWriteTimeUtc(output) == old, "An unchanged block is not written again.");
            File.WriteAllText(settings, File.ReadAllText(settings).Replace("\"Add\"", "\"Subtract\""));
            Require(Exits(1, "a wrong list", Both()).Contains("Subtract") && File.GetLastWriteTimeUtc(output) == old, "A wrong list is named, and the block stays.");
            Exits(1, "a missing project", "--project", settings + "x", "--output", output);
            Exits(2, "no output", "--project", settings);
            ProjectSettingsFile.Save(settings, ProjectSettings.Empty);
            File.WriteAllText(output, "something else");
            Exits(1, "a file of something else", Both());
            Require(File.ReadAllText(output) == "something else", "It is left as it is.");
        }
        finally
        {
            Directory.Delete(root, true);
        }
    }

    /// <summary>#574: Core reads the same list for the engines. Both readers follow Core/tests/Renderer/RenderTargetSlotCases.json.</summary>
    private static void SharedCases()
    {
        using var file = JsonDocument.Parse(File.ReadAllText(Path.Combine(RepositoryRoot(), "Core", "tests", "Renderer", "RenderTargetSlotCases.json")));
        var files = file.RootElement.GetProperty("files").EnumerateArray().Where(item => item.GetProperty("file") is { ValueKind: JsonValueKind.Object } root &&
            root.TryGetProperty("version", out _)).ToArray();
        var cases = file.RootElement.GetProperty("lists").EnumerateArray().Concat(files).ToArray();
        Require(cases.Length > 40 && files.Length >= 5, "The shared cases of the slot list are there.");
        var wrong = new List<string>();
        foreach (var item in cases)
        {
            var name = item.GetProperty("case").GetString();
            IReadOnlyList<RenderTargetSlot>? slots = null;
            var error = "";
            try { slots = item.TryGetProperty("file", out var project) ? Project(project.GetRawText()) : RenderTargets.ParseSlots(item.GetProperty("list").GetRawText()); }
            catch (Exception ex) when (ex is InvalidDataException or JsonException) { error = ex.Message; }
            if (item.TryGetProperty("refused", out var refused))
            {
                if (slots is not null || !error.Contains(refused.GetString()!, StringComparison.Ordinal)) wrong.Add($"{name}: refused ({refused}), here: {(slots is null ? error : "read")}");
                continue;
            }
            var expected = item.GetProperty("slots").EnumerateArray().ToArray();
            if (slots is null || slots.Count != expected.Length || !slots.Zip(expected).All(pair => Same(pair.First, pair.Second))) wrong.Add($"{name}: read, here: {error}");
        }
        Require(wrong.Count == 0, "The editor reads a slot list as Core does.\n" + string.Join("\n", wrong));

        static IReadOnlyList<RenderTargetSlot> Project(string text)
        {
            var path = Path.Combine(Path.GetTempPath(), $"libera-slots-{Guid.NewGuid():N}.lfxsettings");
            try
            {
                File.WriteAllText(path, text);
                return ProjectSettingsFile.Load(path).EffectiveRenderTargetSlots;
            }
            finally { File.Delete(path); }
        }

        static bool Same(RenderTargetSlot slot, JsonElement expected) =>
            slot.Name == expected.GetProperty("name").GetString() && slot.Blend == expected.GetProperty("blend").GetString() &&
            slot.Clear.SequenceEqual(expected.GetProperty("clear").EnumerateArray().Select(value => value.GetDouble())) &&
            slot.ClearMode == (expected.GetProperty("inUse").GetBoolean() ? RenderTargetSlot.ClearInUse : RenderTargetSlot.ClearEveryFrame) &&
            slot.DepthTest == expected.GetProperty("depthTest").GetBoolean() &&
            Enumerable.Range(0, 5).Last(used => used == 0 || slot.Channels[used - 1].Label.Length > 0) == expected.GetProperty("usedChannels").GetInt32();
    }

    private static void Cards()
    {
        Require(RenderTargets.Cards.Count == 2 &&
            RenderTargets.Card(RenderTargets.Framebuffer) is { Removable: true, PicksSlot: false } &&
            RenderTargets.Card(RenderTargets.RenderTexture) is { Removable: true, PicksSlot: true },
            "Target cards come from Editor/Assets/RenderTargets: Framebuffer and Render Texture (picks a slot), both removable.");
        foreach (var typeName in new[] { "CpuParticleSpriteDraw", "CpuParticleModelDraw", "CpuParticleMetaballRenderer", RibbonRendererSchema.CpuKindName,
                     "GpuParticleSpriteRenderer", "GpuParticleModelRenderer", "GpuParticleMetaballRenderer", RibbonRendererSchema.GpuKindName })
        {
            var definition = Definition(typeName);
            Require(definition.RendererCards!.Values.All(card => card.Accepts(RenderTargets.Framebuffer) && card.Accepts(RenderTargets.RenderTexture)),
                $"{typeName}'s cards accept both targets.");
            Require(definition.Parameters.Single(p => p.Id == RenderTargets.ParameterId) is { Hidden: true, Type: "string" },
                $"{typeName} has the hidden renderTarget parameter.");
        }
        // A card without a targets list sits under the Framebuffer only.
        Require(new RendererCard("Project renderer", null) is var bare && bare.Accepts(RenderTargets.Framebuffer) &&
            !bare.Accepts(RenderTargets.RenderTexture), "A card without rendererCards.*.targets takes the Framebuffer only.");
    }

    private static void Menus()
    {
        var all = GraphNodeDefinition.All;
        static string Label(RendererCard card) => card.Name;
        foreach (var context in new[] { RendererCardContext.CpuParticle, RendererCardContext.DirectDraw, RendererCardContext.GpuParticle })
        {
            var framebuffer = RendererCardContext.Offered(all, context, Label, RenderTargets.Framebuffer);
            var texture = RendererCardContext.Offered(all, context, Label, RenderTargets.RenderTexture);
            Require(texture.Count > 0 && texture.All(framebuffer.Contains) && texture.Any(def => def.TypeName.Contains("Metaball")),
                $"{context}: a Render Texture target offers a subset of the Framebuffer's renderers, Metaball included (#132).");
            Require(framebuffer.Any(def => def.TypeName.Contains("Sprite")) && texture.Any(def => def.TypeName.Contains("Sprite")) &&
                texture.Any(def => CpuParticleSchema.IsRibbonRenderer(def.Kind)),
                $"{context}: both targets offer a sprite and a ribbon.");
            if (context != RendererCardContext.DirectDraw)
                Require(framebuffer.Any(def => def.TypeName.Contains("Metaball")), $"{context}: the Framebuffer offers a Metaball.");
        }

        // Target card text and + Add Target.
        var text = LocalizationService.Shared;
        var framebufferStage = CpuParticleFlowView.TargetStage(text, null, true, canRemove: true);
        var slotStage = CpuParticleFlowView.TargetStage(text, Slot, true, canRemove: true);
        Require(framebufferStage is { IsTarget: true, TargetSlot: null, HasAction: false, CanRemove: true } && framebufferStage.Title.Contains("Framebuffer") &&
            slotStage is { IsTarget: true, TargetSlot: Slot, CanRemove: true } && slotStage.Title.Contains(Slot) && slotStage.Detail.Contains("Add") &&
            !CpuParticleFlowView.TargetStage(text, null, true).CanRemove,
            $"Target cards name their target and every one is removable when editable: '{framebufferStage.Title}', '{slotStage.Title}' ({slotStage.Detail}).");
        IReadOnlyList<GraphNodeDefinition> Cpu(string kind) => RendererCardContext.Offered(all, RendererCardContext.CpuParticle, Label, kind);
        var menu = CpuParticleFlowView.BuildAddTargetMenu([null], Cpu, def => def.Name, (_, _) => { });
        var slotItem = menu.Items.OfType<Avalonia.Controls.MenuItem>().Single();
        Require(slotItem.Tag as string == Slot && slotItem.Items.Count == Cpu(RenderTargets.RenderTexture).Count,
            "+ Add Target offers each free slot with the renderers a Render Texture takes.");
        var withoutFramebuffer = CpuParticleFlowView.BuildAddTargetMenu([Slot], Cpu, def => def.Name, (_, _) => { })
            .Items.OfType<Avalonia.Controls.MenuItem>().ToArray();
        Require(withoutFramebuffer.Single().Tag as string == RenderTargets.Framebuffer &&
            withoutFramebuffer[0].Items.Count == Cpu(RenderTargets.Framebuffer).Count,
            "Without a Framebuffer target, + Add Target offers it (Metaball included).");
        var empty = CpuParticleFlowView.BuildAddTargetMenu([], Cpu, def => def.Name, (_, _) => { })
            .Items.OfType<Avalonia.Controls.MenuItem>().Select(item => item.Tag as string).ToArray();
        Require(empty.SequenceEqual([RenderTargets.Framebuffer, Slot]), "With no targets, both the Framebuffer and Distortion are offered.");
        var full = CpuParticleFlowView.BuildAddTargetMenu([null, Slot], Cpu, def => def.Name, (_, _) => { });
        Require(full.Items.OfType<Avalonia.Controls.MenuItem>().Single() is { IsEnabled: false, Tag: null },
            "With the Framebuffer and every slot in use, + Add Target offers nothing (one Framebuffer, one Target per slot per node).");
    }

    private static JsonElement Render(GraphSnapshot graph)
    {
        using var scene = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)).RootRenderConfiguration);
        return scene.RootElement.Clone();
    }

    private static void RequireTarget(JsonElement item, string? slot, string label)
    {
        var target = item.GetProperty("target");
        Require(target.GetProperty("kind").GetString() == RenderTargets.Kind(slot) &&
            (slot is null ? !target.TryGetProperty("slot", out _) : target.GetProperty("slot").GetString() == slot),
            $"{label} carries target {RenderTargets.Kind(slot)} {slot}: {item.GetRawText()}");
    }

    /// <summary>#129: a renderer's Slot blend override reaches the package as target.blend (Render Texture only).</summary>
    private static void BlendOverride()
    {
        foreach (var typeName in new[] { "CpuParticleSpriteDraw", "GpuParticleSpriteRenderer" })
            Require(Definition(typeName).Parameters.Single(p => p.Id == RenderTargets.BlendParameterId) is
                    { Hidden: false, Advanced: true, EnabledWhen.Parameter: RenderTargets.ParameterId, Editor.Choices.Count: 5 },
                $"{typeName} offers Slot blend (slot's, Add, Max, Alpha, Multiply), enabled under a Render Texture target.");
        GraphSnapshot WithBlend(GraphSnapshot graph, string blend)
        {
            GraphSnapshot Visit(GraphSnapshot g) => g with
            {
                Nodes = g.Nodes.Select(node => GraphNodeDefinition.Find(node.Kind) is { RendererCards.Count: > 0 }
                    ? node with { Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != RenderTargets.BlendParameterId),
                        new(RenderTargets.BlendParameterId, "string", JsonSerializer.SerializeToElement(blend))] }
                    : node.ChildGraph is { } child ? node with { ChildGraph = Visit(child) } : node).ToArray()
            };
            return Visit(graph);
        }
        var item = Render(WithBlend(CpuSample(out _), RenderTargetSlot.BlendMultiply)).GetProperty("cpuParticles")[0].GetProperty("target");
        Require(item.GetProperty("blend").GetString() == "Multiply", "A CPU sprite with Slot blend Multiply: " + item.GetRawText());
        var plain = Render(CpuSample(out _)).GetProperty("cpuParticles")[0].GetProperty("target");
        Require(!plain.TryGetProperty("blend", out _), "Without an override the target has no blend: " + plain.GetRawText());
        var framebuffer = Render(WithBlend(CpuSample(out _, null, material: false), RenderTargetSlot.BlendMultiply))
            .GetProperty("cpuParticles")[0].GetProperty("target");
        Require(!framebuffer.TryGetProperty("blend", out _), "Under the Framebuffer the override is ignored: " + framebuffer.GetRawText());
        RequireRejected(() => Render(WithBlend(CpuSample(out _), "Subtract")), "overrides its slot blend", "An unknown override");
    }

    private static void Cpu()
    {
        var render = Render(CpuSample(out var system));
        var item = render.GetProperty("cpuParticles").EnumerateArray().Single(entry => entry.GetProperty("systemNodeId").GetGuid() == system.Id);
        RequireTarget(item, Slot, "A CPU sprite under the Distortion target");
        Require(render.GetProperty(RenderTargetCompilation.SlotsProperty).EnumerateArray().Select(e => e.GetString()).SequenceEqual([Slot]),
            "The package lists the slot names its renderers use.");
        Require(item.TryGetProperty("proceduralMaterial", out _), "The renderer itself is unchanged: its material is the ring.");

        var plain = Render(CpuSample(out _, null, material: false));
        RequireTarget(plain.GetProperty("cpuParticles")[0], null, "A default CPU sprite");
        Require(!plain.TryGetProperty(RenderTargetCompilation.SlotsProperty, out _), "Framebuffer-only packages list no slots.");
    }

    private static void Direct()
    {
        var graph = DirectSample(out var draw);
        CpuParticleSchema.ValidateContext(graph);
        var render = Render(graph);
        var item = render.GetProperty("cpuParticles").EnumerateArray().Single(entry => entry.GetProperty("systemNodeId").GetGuid() == draw.Id);
        RequireTarget(item, Slot, "A Direct Draw sprite under the Distortion target");
        Require(render.GetProperty(RenderTargetCompilation.SlotsProperty)[0].GetString() == Slot, "Direct Draw lists its slot.");
        RequireTarget(Render(DirectSample(out _, null)).GetProperty("cpuParticles")[0], null, "A default Direct Draw sprite");
    }

    private static void Gpu()
    {
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(GpuSample(out _)));
        using var payload = JsonDocument.Parse(package.RootGpuPrograms);
        var binding = payload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings").EnumerateArray().Single();
        RequireTarget(binding, Slot, "A GPU sprite binding under the Distortion target");
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        Require(render.RootElement.GetProperty(RenderTargetCompilation.SlotsProperty)[0].GetString() == Slot, "GPU packages list their slot.");

        using var plain = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(GpuSample(out _, null))).RootGpuPrograms);
        RequireTarget(plain.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0], null,
            "A default GPU sprite binding");
    }

    // #132: CPU and GPU Metaball cards under a Render Texture target carry the slot like every other renderer.
    private static void Metaballs()
    {
        var cpu = MetaballRendererTests.CpuSample(out var system);
        cpu = cpu with
        {
            Nodes = cpu.Nodes.Select(node => node.Id != system.Id ? node : node with { ChildGraph = Targeted(node.ChildGraph!, Slot) }).ToArray()
        };
        var render = Render(cpu);
        var item = render.GetProperty("cpuParticles").EnumerateArray().Single(entry => entry.GetProperty("systemNodeId").GetGuid() == system.Id);
        Require(item.GetProperty("kind").GetString() == "metaball", "The CPU metaball payload keeps its kind under a slot.");
        RequireTarget(item, Slot, "A CPU metaball under the Distortion target");
        Require(render.GetProperty(RenderTargetCompilation.SlotsProperty)[0].GetString() == Slot, "A CPU metaball lists its slot.");

        var gpu = MetaballRendererTests.GpuSample(out var gpuNode);
        gpu = gpu with
        {
            Nodes = gpu.Nodes.Select(node => node.Id != gpuNode.Id ? node : node with
            {
                ChildGraph = node.ChildGraph! with
                {
                    Nodes = node.ChildGraph.Nodes.Select(child => GpuRenderGraph.IsRenderer(child.Kind) ? WithTarget(child, Slot) : child).ToArray()
                }
            }).ToArray()
        };
        using var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(gpu)).RootGpuPrograms);
        var binding = payload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings").EnumerateArray().Single();
        Require(binding.GetProperty("renderer").GetString() == "builtin:metaball", "The GPU metaball binding keeps its renderer under a slot.");
        RequireTarget(binding, Slot, "A GPU metaball binding under the Distortion target");
    }

    // A place with no Targets (no renderers) draws nothing; it is not an error (it may only write Fields).
    private static void NoTargets()
    {
        CpuSample(out var system, null, material: false);
        var bare = system with
        {
            ChildGraph = system.ChildGraph! with
            {
                Nodes = system.ChildGraph.Nodes.Where(node => !CpuParticleSchema.IsRenderer(node.Kind) && !CpuParticleSchema.IsRibbonRenderer(node.Kind)).ToArray(),
                Connections = system.ChildGraph.Connections.Where(edge => system.ChildGraph.Nodes.Any(node => node.Id == edge.TargetNodeId &&
                    !CpuParticleSchema.IsRenderer(node.Kind) && !CpuParticleSchema.IsRibbonRenderer(node.Kind))).ToArray()
            }
        };
        var render = Render(new GraphSnapshot([bare], []) { AutoDestroyWhenIdle = false });
        Require(!render.TryGetProperty(RenderTargetCompilation.SlotsProperty, out _) &&
            (!render.TryGetProperty("cpuParticles", out var draws) || draws.EnumerateArray().All(entry => !entry.TryGetProperty("target", out _) || entry.GetProperty("systemNodeId").GetGuid() != bare.Id)),
            "A CPU particle without renderers compiles and draws nothing: " + render.GetRawText());

        GpuSample(out var gpu);
        var state = GpuParticleEditorService.ReadState(gpu);
        state.Program.Flow.RemoveAll(flow => flow.Kind == FlowKind.RenderSprite);
        state.RendererSettings.Clear();
        var gpuBare = gpu with
        {
            ChildGraph = GpuRenderGraph.Synchronize(gpu.ChildGraph, state, gpu.Id),
            Parameters = [.. (gpu.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId),
                new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]
        };
        using var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(new GraphSnapshot([gpuBare], []) { AutoDestroyWhenIdle = false })).RootGpuPrograms);
        Require(payload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings").GetArrayLength() == 0,
            "A GPU particle without render steps compiles and draws nothing.");
    }

    private static void UnknownSlot()
    {
        RequireRejected(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(CpuSample(out _, "Missing"))), "which this project does not define",
            "A CPU renderer drawing into an unknown slot");
        RequireRejected(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(GpuSample(out _, "Missing"))), "which this project does not define",
            "A GPU renderer drawing into an unknown slot");
        RequireRejected(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(DirectSample(out _, "Missing"))), "which this project does not define",
            "A Direct Draw renderer drawing into an unknown slot");
        // Metaball cards take a Render Texture (#132): the slot reaches the payload like any renderer's.
        foreach (var metaball in GraphNodeDefinition.All.Where(def => def.TypeName.Contains("Metaball") && def.RendererCards is { Count: > 0 }))
        {
            var node = new GraphNodeSnapshot(Guid.NewGuid(), metaball.Kind, metaball.Name, 0, 0, metaball.PortType, metaball.PortCategory,
                Parameters: [TargetParameter(Slot)]);
            Require(RenderTargets.Resolve(node) is { Kind: RenderTargets.RenderTexture, Slot: Slot },
                $"{metaball.TypeName} under a Render Texture resolves to the slot.");
        }
        // A slot removed from the project list fails the next compile.
        RenderTargets.Current = [RenderTargets.DefaultSlots[0] with { Name = "Other" }];
        try
        {
            RequireRejected(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(CpuSample(out _))), "Known slots: Other", "A slot the project no longer defines");
        }
        finally { RenderTargets.ResetCurrent(); }
    }

    private static void OutputMapping()
    {
        // R = a constant -0.5, G = the Color op's blue, B = UV's u, A = a constant 2 (signed and out-of-range values kept).
        var color = ProceduralResourceSchema.CreatePixel(1, 0) with { Values = [0.1f, 0.2f, 0.3f, 0.4f, 0, 0, 0, 0, 0, 0, 0, 0] };
        var uv = ProceduralResourceSchema.CreatePixel(0, 1);
        var recipe = new ProceduralRecipe
        {
            Operations = [color, uv],
            OutputRegister = 1,
            OutputChannels = [new() { Constant = -0.5f }, new() { Register = 1, Channel = 2 }, new() { Register = 2, Channel = 0 }, new() { Constant = 2 }]
        };
        ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
        var compiled = ProceduralPixelCompilation.Compile(recipe);
        var last = compiled.Operations[^1];
        Require(compiled.OutputChannels is null && last.Kind == ProceduralResourceSchema.OutputChannelsKind &&
            compiled.OutputRegister == compiled.Operations.Length && last.InputA == 0 && last.InputB == 0 &&
            last.Values.Take(4).SequenceEqual([-1f, 1, 2, -1]) && last.Values.Skip(4).Take(4).SequenceEqual([0f, 2, 0, 0]) &&
            last.Values.Skip(8).Take(4).SequenceEqual([-0.5f, 0, 0, 2]),
            "The compiler lowers the mapping to one Output Channels operation (kind 46) as the program output.");
        // Pruning keeps the operations the mapping reads even when the Output operation is another.
        Require(compiled.Operations.Length == 3, "Both mapped operations survive pruning.");

        var material = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), recipe);
        var rgba = ProceduralTexturePreview.SampleParticle(material, 0.25f, 0.75f, [1, 1, 1, 1]);
        Require(Near(rgba[0], -0.5) && Near(rgba[1], 0.3) && Near(rgba[2], 0.25) && Near(rgba[3], 2),
            $"The native evaluator applies the mapping unclamped: {string.Join(", ", rgba)}");
        // Without a mapping the Output operation's colour is the result (the Framebuffer behaviour).
        var plain = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), recipe with { OutputChannels = null });
        var colour = ProceduralTexturePreview.SampleParticle(plain, 0.25f, 0.75f, [1, 1, 1, 1]);
        Require(Near(colour[0], 0.1) && Near(colour[3], 0.4), "No mapping keeps the default colour.");

        RequireRejected(() => ProceduralResourceSchema.Validate(recipe with { OutputChannels = recipe.OutputChannels!.Take(3).ToArray() }, "ProceduralMaterial"),
            "four channels", "Three mapped channels");
        RequireRejected(() => ProceduralResourceSchema.Validate(recipe with { OutputChannels = [new() { Register = 3 }, new(), new(), new()] }, "ProceduralMaterial"),
            "four channels", "A mapped register past the operations");
        RequireRejected(() => ProceduralResourceSchema.Validate(recipe, "ProceduralTexture"), "four channels", "A mapping on a Procedural Texture");
    }

    private static bool Near(double a, double b, double epsilon = 1e-4) => Math.Abs(a - b) <= epsilon;

    // LiberaDistortionRing (Core/Shared/Shaders/Distortion/Distortion.lsl) transcribed: the reference for the preset.
    private static (double X, double Y) Ring(double u, double v, double radius, double width)
    {
        static double Smooth(double lo, double hi, double x)
        {
            var t = Math.Clamp((x - lo) / (hi - lo), 0, 1);
            return t * t * (3 - 2 * t);
        }
        double px = u * 2 - 1, py = 1 - v * 2;
        var r = Math.Sqrt(px * px + py * py);
        var w = Math.Max(width, 0.0001);
        var bump = 1 - Smooth(0, w, Math.Abs(r - radius));
        var edge = 1 - Smooth(1 - 0.5 * w, 1, r);
        return r > 0.000001 ? (px * bump * edge / r, py * bump * edge / r) : (0, 0);
    }

    private static void DistortionRing()
    {
        Require(ProceduralResourceSchema.MaterialPresets.Contains(ProceduralResourceSchema.DistortionRingPreset), "builtin:distortion-ring is a preset.");
        var recipe = ProceduralResourceSchema.MaterialPreset(ProceduralResourceSchema.DistortionRingPreset);
        ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
        var ring = recipe.Operations.Single(op => op.Kind == ProceduralResourceSchema.DistortionRingKind);
        Require(ring.Values[0] == 0.65f && ring.Values[1] == 0.25f && ring.Values[2] == 0.03f &&
            ProceduralResourceSchema.PixelParameterName((int)ring.Kind, 0) == "Radius" &&
            ProceduralResourceSchema.PixelParameterName((int)ring.Kind, 1) == "Width" &&
            ProceduralResourceSchema.PixelParameterName((int)ring.Kind, 2) == "Strength",
            "Radius 0.65, Width 0.25, Strength 0.03 UV units, named so their pins drive them.");
        var material = RingMaterial();
        var exposed = ProceduralPixelGraph.WithRecipe(material, recipe with
        {
            Operations = recipe.Operations.Select(op => op.Id == ring.Id ? op with { Exposed = 0b111 } : op).ToArray()
        });
        var effective = ProceduralResourceSchema.Effective(GraphNodeDefinition.Find(exposed.Kind)!, exposed.Parameters, exposed.ChildGraph);
        Require(effective.InputPorts!.Count(port => port.Id.StartsWith("stage_", StringComparison.Ordinal) &&
                port.Id.Contains(ring.Id.ToString("N"), StringComparison.Ordinal)) == 3,
            "The ring's Radius / Width / Strength can be material inputs.");

        foreach (var (u, v, alpha) in new[] { (0.5, 0.5, 1.0), (0.5 + 0.65 / 2, 0.5, 1.0), (0.3, 0.2, 1.0), (0.75, 0.9, 0.5), (0.95, 0.95, 1.0), (0.42, 0.61, 0.25) })
        {
            var (x, y) = Ring(u, v, 0.65, 0.25);
            var rgba = ProceduralTexturePreview.SampleParticle(material, (float)u, (float)v, [1, 1, 1, (float)alpha]);
            // RG = the offset in the quad's UV directions (v grows against Up) × strength × alpha; B, A = 0.
            Require(Near(rgba[0], x * 0.03 * alpha, 1e-5) && Near(rgba[1], -y * 0.03 * alpha, 1e-5) && rgba[2] == 0 && rgba[3] == 0,
                $"Ring at ({u}, {v}) alpha {alpha}: expected ({x * 0.03 * alpha}, {-y * 0.03 * alpha}, 0, 0), got ({string.Join(", ", rgba)}).");
        }
        var onRing = ProceduralTexturePreview.SampleParticle(material, 0.5f + 0.65f / 2, 0.5f, [1, 1, 1, 1]);
        Require(onRing[0] > 0.02, "On the ring the offset points outwards at almost full strength.");
    }

    // #368: the material preset Glowing Line, across, along and with a weaker alpha.
    private static void GlowingLines()
    {
        foreach (var (preset, sprite) in new[] { (ProceduralResourceSchema.GlowingLinePreset, false), (ProceduralResourceSchema.GlowingLineSpritePreset, true) })
        {
            Require(ProceduralResourceSchema.MaterialPresets.Contains(preset), $"{preset} is a preset.");
            var recipe = ProceduralResourceSchema.MaterialPreset(preset);
            ProceduralResourceSchema.Validate(recipe, "ProceduralMaterial");
            var key = ProceduralResourceSchema.MaterialPresetKey(preset);
            foreach (var part in new[] { "", ".Help", ".Search" })
                Require(LiberaFx.Services.Settings.LocalizationService.Shared.GetOrDefault(key + part, "") != "", $"{key}{part} has a text.");
            var material = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial", 0, 300), recipe);
            float[] At(double across, double along = .5, float alpha = 1) =>
                ProceduralTexturePreview.SampleParticle(material, (float)(sprite ? across : along), (float)(sprite ? along : across), [1, 1, 1, alpha]);
            // What a screen without bloom shows of the brightest channel and of the darkest one.
            static double Shown(double light) => light <= .0031308 ? 12.92 * Math.Max(0, light) : Math.Min(1, 1.055 * Math.Pow(Math.Min(1, light), 1 / 2.4) - .055);

            var core = At(.5);
            Require(core.Take(3).All(value => value > 1) && core[3] == 1, $"{preset}: the core is above 1 in every channel: {string.Join(", ", core)}.");
            Require(At(0).Take(3).All(value => value == 0) && At(1).Take(3).All(value => value == 0), $"{preset}: nothing is left at the edges.");
            for (var step = 0; step < 200; ++step)
            {
                var (inner, outer) = (At(.5 + step / 400d), At(.5 + (step + 1) / 400d));
                for (var channel = 0; channel < 3; ++channel)
                {
                    var fall = Shown(inner[channel]) - Shown(outer[channel]);
                    Require(fall is >= -1e-4 and < .12, $"{preset}: channel {channel} falls by {fall} at {step / 200d} of the way to the edge; the course has no border and never rises.");
                }
                Require(Math.Abs(At(.5 - step / 400d)[2] - inner[2]) < Math.Max(1e-3, inner[2] * .02), $"{preset}: both sides are the same at {step / 200d}: {At(.5 - step / 400d)[2]} and {inner[2]}.");
            }
            Require(At(.5, 0).Take(3).All(value => value == 0) && At(.5, 1).Take(3).All(value => value == 0) && At(.5, .1)[2] == core[2], $"{preset}: the ends are soft and the middle is whole.");
            // A weaker line is narrower: it ends earlier, and what is left keeps the full color at its edge.
            double Width(float alpha) => Enumerable.Range(0, 200).Count(step => At(.5 + step / 400d, alpha: alpha)[2] > .2) / 200d;
            Require(Width(.4f) < Width(1) * .7 && Width(.4f) > 0, $"{preset}: alpha 0.4 gives a narrower line ({Width(.4f)} of {Width(1)}).");
        }
    }

    private static void RequireRejected(Action action, string expected, string label)
    {
        try
        {
            action();
        }
        catch (Exception error) when (error.ToString().Contains(expected, StringComparison.Ordinal))
        {
            return;
        }
        catch (Exception error)
        {
            throw new InvalidOperationException($"{label} must be rejected with '{expected}', got: {error.Message}");
        }
        throw new InvalidOperationException($"{label} must be rejected with '{expected}'.");
    }

    private static void RequireRejected(Func<object> action, string expected, string label) => RequireRejected(() => { action(); }, expected, label);
}
