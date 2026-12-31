using System.Diagnostics;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;

/// <summary>
/// #329: the sample project with nodes of its own (Samples/NodePack.Studio). A copy of it goes through the steps of the page
/// docs/site/node-packs.md on the command line, and what the page shows is what the sample has.
/// </summary>
internal static class NodePackSampleTests
{
    private const string Pack = "studio.nodes.fx/";
    private const int Count = 16;
    private static readonly string[] Effects = ["Pulse", "Wobble"];

    public static void Run()
    {
        var repository = GodotPackagePreviewTests.FindRepositoryRoot();
        var root = Path.Combine(AppDataDirectory.Root, "node-pack-sample", Guid.NewGuid().ToString("N")[..8]);
        var sample = Copy(Path.Combine(repository, "Samples", "NodePack.Studio"), Path.Combine(root, "NodePack.Studio"));
        var shipped = Path.Combine(AppContext.BaseDirectory, "Samples", "NodePack.Studio");
        string[] Files(string folder) => [.. Directory.GetFiles(folder, "*", SearchOption.AllDirectories).Select(file => Path.GetRelativePath(folder, file)).Order(StringComparer.Ordinal)];
        Require(Files(shipped).SequenceEqual(Files(sample)), "The editor ships the whole sample: " + string.Join(", ", Files(shipped)));

        try
        {
            Use(sample);
            foreach (var name in Effects)
            {
                // The files are what this code makes today; if not: --node-pack-sample <the sample's effects folder>.
                var saved = Load(File.ReadAllBytes(Path.Combine(sample, "effects", name + ".lfxproj")));
                Require(GraphSnapshot.SameModule(Load(SampleRegeneration.Bytes(Create(name))), saved), $"The sample {name} is as its generator makes it");
            }
        }
        finally { ProjectNodePacks.Use([], null); }

        // The page's steps, in its words.
        string settings = Path.Combine(sample, "project.lfxsettings"), nodes = Path.Combine(sample, "nodes"), output = Path.Combine(root, "out");
        Converter(0, "batch", Path.Combine(sample, "effects"), output, "--nodes", nodes, "--project", settings);
        Require(Operators(output, "Pulse") is var pulse && pulse.Contains("libera.nodes.gpu/Sin") && !pulse.Any(name => name.StartsWith(Pack, StringComparison.Ordinal)),
            "Pulse is made of built-in operators, so it needs nothing in the game: " + string.Join(", ", pulse));
        var wobble = Operators(output, "Wobble").Where(name => name.StartsWith(Pack, StringComparison.Ordinal)).ToArray();
        Require(wobble.SequenceEqual([Pack + "Wobble"]), "Wobble calls the shader function only: " + string.Join(", ", wobble));
        foreach (var (engine, folder, file) in new[] { ("godot", "godot", "libera-interpreter.lfxshaders"), ("unity", "Assets/Resources", "LiberaProjectShaders.bytes") })
        {
            Converter(0, "shaders", "--project", settings, "--nodes", nodes, "--engine", engine, "--outdir", Path.Combine(root, folder));
            Require(File.ReadAllText(Path.Combine(root, folder, file)).Contains("Wobble", StringComparison.Ordinal), $"{engine}: the list names the function's node");
        }
        Require(Converter(1, "batch", Path.Combine(sample, "effects"), Path.Combine(root, "without"), "--project", settings).Contains("Pulse", StringComparison.Ordinal),
            "Without --nodes the message names the missing node");

        Pages(repository, sample);
        Console.WriteLine("The sample node pack: made by its generator, shipped, converted and its shaders written by the page's steps, and shown by the page.");
    }

    /// <summary>Saves the effects of the sample again from code.</summary>
    public static void Write(string effects)
    {
        var sample = Path.GetFullPath(Path.Combine(effects, ".."));
        Use(sample);
        foreach (var name in Effects) File.WriteAllBytes(Path.Combine(effects, name + ".lfxproj"), SampleRegeneration.Bytes(Create(name)));
        ProjectNodePacks.Use([], null);
    }

    private static void Use(string sample)
    {
        var nodes = Path.Combine(sample, "nodes");
        ProjectNodePacks.Use([nodes], ProjectSettingsFile.Load(Path.Combine(sample, "project.lfxsettings")).Owner);
        if (ProjectNodePacks.Found.Single().Error is { } error) throw new InvalidOperationException(error);
        PackNodes.Load(GraphNodeDefinition.LoadDirectory(nodes, out var warnings), out var unmade);
        Require(warnings.Count + unmade.Count == 0, string.Join(Environment.NewLine, [.. warnings, .. unmade]));
    }

    // What a page shows of the pack must be in the sample's files, but for spaces and line ends: a reader copies one and compares it with the other.
    private static void Pages(string repository, string sample)
    {
        static string Plain(string text) => string.Concat(text.Where(letter => !char.IsWhiteSpace(letter)));
        var files = string.Concat(Directory.GetFiles(sample, "*", SearchOption.AllDirectories).Where(file => !file.EndsWith(".lfxproj", StringComparison.Ordinal)).Select(file => Plain(File.ReadAllText(file))));
        foreach (var page in new[] { "docs/site/node-packs.md", "docs/site/ja/node-packs.md" })
        {
            var text = File.ReadAllText(Path.Combine(repository, page));
            foreach (var shown in new[] { "\"graph\": \"0.5 + 0.5 * sin(time)\"", "\"graph\": \"0.5 + 0.5 * sin(time)\", \"cpu\": \"graph\"", "\"lsl\": \"StudioWobble\"", "float StudioWobble(float time, float speed)" })
            {
                Require(text.Contains(shown, StringComparison.Ordinal), $"{page} shows {shown}");
                Require(files.Contains(Plain(shown), StringComparison.Ordinal), $"The sample has what {page} shows: {shown}");
            }
        }
    }

    internal static GraphSnapshot Load(byte[] file) => new ProjectFileService().LoadAsync(new MemoryStream(file)).GetAwaiter().GetResult().Graph;

    internal static HashSet<string> Operators(string folder, string effect)
    {
        var package = SpawnableGroupPackageBinary.Deserialize(File.ReadAllBytes(Path.Combine(folder, effect + ".godot.lfxp")));
        using var programs = JsonDocument.Parse(package.RootGpuPrograms);
        return [.. programs.RootElement.GetProperty("programs").EnumerateArray()
            .SelectMany(program => program.GetProperty("delivery").GetProperty("registerKernels").EnumerateArray())
            .SelectMany(kernel => kernel.GetProperty("operators").EnumerateArray()).Select(item => item.GetProperty("name").GetString()!)];
    }

    internal static string Converter(int exitCode, params string[] arguments)
    {
        using var process = Process.Start(new ProcessStartInfo(TestEnvironment.ConverterExecutable(), arguments) { RedirectStandardError = true, RedirectStandardOutput = true })!;
        var printed = process.StandardOutput.ReadToEndAsync();
        var error = process.StandardError.ReadToEnd();
        process.WaitForExit();
        Require(process.ExitCode == exitCode, $"{string.Join(' ', arguments)} ended with {process.ExitCode}: {printed.Result}{error}");
        return printed.Result + error;
    }

    internal static string Copy(string from, string to)
    {
        foreach (var file in Directory.GetFiles(from, "*", SearchOption.AllDirectories))
        {
            var target = Path.Combine(to, Path.GetRelativePath(from, file));
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(file, target);
        }
        return to;
    }

    // --- The two effects ---------------------------------------------------------------------------------------------------
    /// <summary>
    /// Pulse: 16 GPU particles above 16 CPU particles; each particle's size is Pulse over its age and place, so the rows look the same.
    /// Wobble: 16 GPU particles whose height is the shader function and whose brightness is Glow, a formula that uses Pulse.
    /// </summary>
    private static GraphSnapshot Create(string name) => name == "Pulse"
        ? new([Gpu("Pulse (GPU)", 1, "@Size = float2(1, 1) * (0.1 + sin(@Age * 3 + @Position.x) * 0.3);", (GpuOp.Sin, "Pulse")), Cpu()], [])
            { AutoDestroyWhenIdle = false }
        : new([Gpu("Wobble (GPU)", 0, """
            let height = pow(@Age + @Position.x * 0.2, 2);
            @Position = float3(@Position.x, height * 1.5, 0);
            let brightness = smoothstep(@Age * 3, 0.3, 1);
            @Color = float4(0.3, 0.8, 1, 1) * brightness;
            """, (GpuOp.Pow, "Wobble"), (GpuOp.Smoothstep, "Glow"))], []) { AutoDestroyWhenIdle = false };

    // A kernel's text cannot name a project's node, so the text has a built-in one with the same inputs in its place.
    // Nodes keep their place in the text, so it must not depend on the line ends of the checkout.
    internal static GraphNodeSnapshot Gpu(string name, double y, string update, params (GpuOp Place, string Operator)[] own) =>
        Row(name, Count, $"particleId * 0.5 - 3.75, {y}, 0", "0.3", update, own);

    // Particles that stay where they start, until the update moves them.
    internal static GraphNodeSnapshot Row(string name, uint count, string position, string size, string update, params (GpuOp Place, string Operator)[] own)
    {
        var spawn = GpuDsl.Compile($"""
            @Position = float3({position});
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000;
            @Size = float2({size}, {size});
            @Color = float4(0.3, 0.8, 1, 1);
            """.ReplaceLineEndings("\n"), "spawn", KernelStage.Spawn);
        var kernel = GpuDsl.Compile(update.ReplaceLineEndings("\n"), "update", KernelStage.Update);
        var program = GpuSamples.CreateEmitter(count) with { Id = name.Split(' ')[0].ToLowerInvariant(), InitialBurst = count, SpawnRate = 0, Kernels = [spawn, kernel] };
        var state = new GpuEditorState { Program = program, ResourceAssetPaths = program.Resources.ToDictionary(resource => resource.Id, _ => "builtin:white") };
        var old = Node("GpuParticle", name, null, (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        // The renderer and emission cards first, as every saved file of that form has them: the conversion reads the material and the births there.
        old = old with { ChildGraph = GpuRenderGraph.Synchronize(null, state, old.Id) };
        var card = SampleRegeneration.Today(ParticleEmission.Migrate(new([old], []))).Nodes.Single();
        return card with { ChildGraph = card.ChildGraph! with { Nodes = [.. card.ChildGraph.Nodes.Select(stage => CpuParticleSchema.Name(stage.Kind) == "CpuParticleUpdate" ? stage with { ChildGraph = Own(stage.ChildGraph!, own) } : stage)] } };
    }

    // The cards of the pack in the places of the built-in ones, pin by pin in the order of their inputs.
    private static GraphSnapshot Own(GraphSnapshot graph, (GpuOp Place, string Operator)[] own)
    {
        foreach (var (place, id) in own)
        {
            var old = graph.Nodes.Single(node => node.Kind.Value == place.ToString());
            var definition = GraphNodeDefinition.All.Single(node => node.QualifiedName == (id.Contains('/') ? id : Pack + id).Replace('/', '.'));
            string[] pins = place == GpuOp.Smoothstep ? ["b", "c", "a"] : ["a", "b"];
            var names = pins.Zip(definition.InputPorts!, (from, to) => (from, to.Id)).ToDictionary(pair => pair.from, pair => pair.Id);
            graph = graph with
            {
                Nodes = [.. graph.Nodes.Select(node => node != old ? node : old with { Kind = definition.Kind, Name = definition.Name, PortType = definition.PortType,
                    Parameters = [.. (old.Parameters ?? []).Select(item => item with { Id = names[item.Id] })] })],
                Connections = [.. graph.Connections.Select(wire => wire.TargetNodeId == old.Id ? wire with { TargetPortId = names[wire.TargetPortId!] }
                    : wire.SourceNodeId == old.Id ? wire with { SourcePortId = "value" } : wire)]
            };
        }
        return graph;
    }

    private static GraphNodeSnapshot Cpu()
    {
        var (entry, spawned, index) = (Node("CpuParticleStageEvent", "Spawn"), Node("CpuParticleAttributesOutput", "Spawn output"), Node("CpuParticleSpawnIndex", "Spawn index"));
        var (step, left) = (Node("Multiply", "Index × 0.5", null, ("b", "float", .5)), Node("Subtract", "x", null, ("b", "float", 3.75)));
        var place = Node("ComposeVector3", "Row position", null, ("y", "float", -1d), ("z", "float", 0d));
        var (life, color) = (Node("Float", "Lifetime", null, ("value", "float", 1000d)), Node("Color", "Tint", null, ("value", "color", new[] { .3, .8, 1, 1 })));
        var spawn = new GraphSnapshot([entry, spawned, index, step, left, place, life, color],
            [new(entry.Id, spawned.Id, "signal", "then"), Wire(index, "a", step), Wire(step, "a", left), Wire(left, "x", place),
                Wire(place, "position", spawned), Wire(life, "life", spawned), Wire(color, "color", spawned)]);

        var (tick, attributes, updated) = (Node("CpuParticleStageEvent", "Update"), Node("CpuParticleAttributesInput", "Particle attributes"), Node("CpuParticleAttributesOutput", "Update output"));
        var (axes, faster, time) = (Node("BreakVector3", "Position"), Node("Multiply", "Age × 3", null, ("b", "float", 3d)), Node("Add", "Time"));
        var definition = GraphNodeDefinition.All.Single(node => node.QualifiedName == "studio.nodes.fx.Pulse");
        var pulse = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
        var (grown, bigger, size) = (Node("Multiply", "Pulse × 0.3", null, ("b", "float", .3)), Node("Add", "Size", null, ("b", "float", .1)), Node("ScalarToVector2", "Square"));
        var update = new GraphSnapshot([tick, attributes, axes, faster, time, pulse, grown, bigger, size, updated],
            [new(tick.Id, updated.Id, "signal", "then"), new(attributes.Id, axes.Id, "a", "position"), new(attributes.Id, faster.Id, "a", "age"),
                Wire(faster, "a", time), new(axes.Id, time.Id, "b", "x"), Wire(time, "time", pulse), Wire(pulse, "a", grown),
                Wire(grown, "a", bigger), Wire(bigger, "a", size), Wire(size, "size", updated)]);

        var child = CpuParticleSchema.CreateChild(Node("CpuParticle", "").Kind);
        GraphNodeSnapshot Stage(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind) switch
        {
            "CpuParticleSpawn" => node with { ChildGraph = spawn },
            "CpuParticleUpdate" => node with { ChildGraph = update },
            _ => node
        };
        child = child with { Nodes = [Node("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, Count).ChildGraph), .. child.Nodes.Select(Stage)] };
        return Node("CpuParticle", "Pulse (CPU)", child, ("capacity", "int", Count));
    }

    // From the node's only output: most nodes name it "value", the simple maths does not name it.
    private static GraphConnectionSnapshot Wire(GraphNodeSnapshot from, string port, GraphNodeSnapshot to) =>
        new(from.Id, to.Id, port, GraphNodeDefinition.Find(from.Kind)!.OutputPorts?.Single().Id);

    private static GraphNodeSnapshot Node(string kind, string name, GraphSnapshot? child = null, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind || item.TypeName == kind && item.Namespace == "LiberaFx");
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child,
            Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, value.Value is JsonElement json ? json : JsonSerializer.SerializeToElement(value.Value)))]);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
