using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Models.Commands;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.Tests;

/// <summary>
/// The compiler of pixel programs in the row form (#114, #356, docs/design/procedural-textures-2.md): the fixture packet that
/// Core reads, the costs of section 1, registers, wired values, and every texture and material of the samples and past assets.
/// A program is compared by what its result is made of (<see cref="Meaning"/>), so the order of steps and rows does not matter.
/// </summary>
internal static class PixelProgramCompilerTests
{
    public static void Run(string repository)
    {
        Numbers(repository);
        Fixture(repository);
        Costs();
        EditorCosts();
        Registers();
        Shapes();
        Wires();
        // Every kind of today has a lowering.
        foreach (var asset in Kinds()) Rules(asset.Program);
        foreach (var (name, played, saved) in Played())
        {
            Rules(played);
            Rules(saved);
            Require(played.Bindings.Length > 0, $"{name} writes no row.");
        }
        var assets = Assets(repository);
        Console.WriteLine($"Pixel program compiler passed: contract numbers, fixture, costs, registers, wires; {assets.Count} pictures of the assets, " +
            $"at most {assets.Max(asset => asset.Program.Steps.Length)} steps and {assets.Max(asset => asset.Program.Registers)} registers.");
    }

    /// <summary>Writes each picture of the assets, and of each kind of node with several values, to compare their pixels with other evaluators outside.</summary>
    public static void Write(string repository, string path) => File.WriteAllText(path, JsonSerializer.Serialize(Assets(repository).Concat(Kinds())
        .Concat(Groups()).Select(asset => new { asset.File, asset.Node, New = Convert.ToBase64String(asset.Bytes),
            Rows = asset.Program.Bindings.Select(binding => binding.Row) })));

    // Programs with one name must give one picture with any number of registers.
    private static IEnumerable<Asset> Groups()
    {
        PictureNode[] normal = [.. Flame(), Node(PictureKind.NormalMap, [9], 2, .005f)];
        var graphs = Enumerable.Range(1, 8).Select(seed => ($"Graph {seed}", Graph(seed))).Append(("Dark flame with a Normal Map", (normal, 10)));
        foreach (var (name, (nodes, output)) in graphs)
            foreach (var registers in new[] { 16, 32, 128 })
            {
                var program = PixelProgramCompiler.Compile(nodes, output, registers);
                yield return new(name, Guid.Empty, program.Encode("ProceduralTexture", new ProceduralRecipe()), program, program);
            }
        foreach (var (name, played, saved) in Played())
            foreach (var program in new[] { played, saved, saved })
                yield return new(name, Guid.Empty, program.Encode("ProceduralMaterial", new ProceduralRecipe()), program, program);
    }

    // The numbers and limits of the C++ contract are those of PixelProgram.cs.
    private static void Numbers(string repository)
    {
        string Header(string name) => File.ReadAllText(Path.Combine(repository, "Core", "include", "liberafx", "engine", "Procedural", name));
        var (header, operations) = (Header("LbPixelProgram.h"), Header("LbPixelOperations.generated.h"));
        var counted = 0;
        foreach (var type in new[] { "SharedPixelOperation", "FusedPixelOperation", "PixelOperation" })
        {
            var body = Regex.Replace(Regex.Match(operations, $@"enum class {type} : std::uint32_t\s*\{{(.*?)\n\}};", RegexOptions.Singleline).Groups[1].Value, "//[^\n]*", "");
            var next = 0;
            foreach (var entry in body.Split(',', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries))
            {
                var parts = entry.Split('=', StringSplitOptions.TrimEntries);
                if (parts.Length == 2) next = int.Parse(parts[1]);
                if (parts[0] == "End") continue;
                Require(Enum.TryParse<PixelStepKind>(parts[0], out var kind) && (int)kind == next, $"{type}::{parts[0]} is {next} in LbPixelOperations.generated.h.");
                ++next;
                ++counted;
            }
        }
        Require(counted == Enum.GetValues<PixelStepKind>().Length, $"LbPixelOperations.generated.h has {counted} operations.");
        foreach (var (name, value) in new[] { ("kPixelNoInput", PixelProgram.NoInput), ("kPixelRegisters", PixelProgram.MaximumRegisters),
            ("kPixelBakeRegisters", PixelProgram.BakeRegisters), ("kPixelMaximumRows", PixelProgram.MaximumRows), ("kPixelCurveHolds", PixelProgram.CurveHolds), ("kPixelSaturate", PixelProgram.Saturate) })
            Require(Regex.IsMatch(header, $@"\b{name} = {value};"), $"{name} is not {value}.");
        foreach (var kind in Enum.GetValues<PixelStepKind>().Where(kind => (int)kind < 1000))
            Require(Enum.IsDefined((GpuInstructionOpcode)(uint)kind), $"{kind} is not in the shared table.");
        Require((uint)GpuInstructionOpcode.Lerp == 30 && (uint)GpuInstructionOpcode.Smoothstep == 31 && (uint)GpuInstructionOpcode.Pow == 26 &&
            (uint)GpuInstructionOpcode.Saturate == 36 && (uint)GpuInstructionOpcode.Round == 22 && (uint)GpuInstructionOpcode.Clamp == 9, "The shared table moved.");
    }

    private static void Fixture(string repository)
    {
        var program = PixelProgramCompiler.Compile(Flame(), 9);
        Require(program.Steps.Length == 9 && program.Registers == 3, "The dark flame needs 9 steps and 3 registers.");
        Require(File.ReadAllText(Path.Combine(repository, "Core", "tests", "Procedural", "PixelProgramPacketFixture.h")).ReplaceLineEndings("\n") == FixtureText(),
            "The dark flame's packet is not PixelProgramPacketFixture.h. If the change is meant, write it again: --pixel-program-fixture <path>.");
    }

    public static void WriteFixture(string path) => File.WriteAllText(path, FixtureText());

    // The same words for Core's tests.
    private static string FixtureText()
    {
        var bytes = PixelProgramCompiler.Compile(Flame(), 9).Encode("ProceduralMaterial", new ProceduralRecipe { Blend = "additive", Emission = 1.5f });
        var words = Enumerable.Range(0, bytes.Length / 4).Select(index => $"0x{BitConverter.ToUInt32(bytes, index * 4):x8}u,");
        return """
            #pragma once
            #include <cstdint>

            // #356: one PFX1 packet of the row form (liberafx/engine/Procedural/LbPixelProgram.h), as little-endian words: the dark
            // flame of docs/design/procedural-textures-2.md, 9 steps in 3 registers. Stripes -> Curve moved by Perlin noise is the
            // map that moves Worley cells, with Linear -> Curve as the mask, then a Color Ramp of 5 keys. The converter writes this file
            // (Tests/PixelProgramCompilerTests.cs, --pixel-program-fixture <path>), and Core reads exactly these words.
            inline constexpr std::uint32_t kLbPixelProgramFixture[] = {

            """.ReplaceLineEndings("\n") + string.Concat(words.Chunk(8).Select(line => "    " + string.Join(' ', line) + "\n")) + "};\n";
    }

    // The dark flame of section 7: stripes moved by Perlin noise are the map that moves Worley cells.
    private static PictureNode[] Flame() =>
    [
        Node(PictureKind.Stripes, [0], 3, 0, .25f),
        Node(PictureKind.Curve, [1]) with { Curve = Curve([0, 4096, 16384, 40960, 65535]) },
        Noise(2, 4, 4, 7),
        Node(PictureKind.Displace, [2, 3, 0], .35f, 90, .5f),
        Node(PictureKind.Linear, [0], 0, 1),
        Node(PictureKind.Curve, [5]) with { Curve = Curve([65535, 32768, 0], held: 2) },
        Noise(4, 6, 3, 0x12345678),
        Node(PictureKind.Displace, [7, 4, 6], .5f, 90, .5f),
        Node(PictureKind.ColorRamp, [8]) with { Variant = 1, Keys = [new(0, new(0, 0, 0, 0)), new(.3f, new(.05f, 0, .1f, .6f)),
            new(.55f, new(.9f, .1f, .02f, 1)), new(.8f, new(1, .6f, .1f, 1)), new(1, new(1, 1, .8f, 1))] }
    ];

    internal static GpuCurveTable Curve(uint[] levels, uint? held = null)
    {
        var words = new uint[GpuCurveTable.WordCount(levels.Length, 16, held is not null)];
        for (var index = 0; index < levels.Length; ++index) words[index / 2] |= levels[index] << index % 2 * 16;
        if (held is { } marks) words[^1] = marks;
        return new(0, (levels.Length - 1) * 256, MathF.ScaleB(1, -24), 0, levels.Length, 16, words, held is not null);
    }

    internal static PictureNode Node(PictureKind kind, int[] inputs, params float[] values)
    {
        Array.Resize(ref values, 12);
        return new(Guid.NewGuid(), kind, inputs, values);
    }

    internal static PictureNode Noise(int kind, float u, float v, uint seed) =>
        Node(PictureKind.Noise, [0], u, v, 0, 0, 1, .5f) with { Variant = kind, Seed = seed };

    // The table of section 1: what is asked at one place once is computed once.
    private static void Costs()
    {
        var flame = Flame();
        Check("the dark flame", flame, 9, 9, 2);
        PictureNode[] normal = [.. flame, Node(PictureKind.NormalMap, [9], 2, .005f)];
        Check("the dark flame with a Normal Map", normal, 10, 41, 8);
        PictureNode[] twice = [Noise(2, 4, 4, 1), Noise(2, 4, 4, 2), Noise(2, 4, 4, 3), Node(PictureKind.Displace, [1, 2, 0], .1f, 0, .5f), Node(PictureKind.Displace, [4, 3, 0], .1f, 0, .5f)];
        Check("one picture displaced twice", twice, 5, 5, 3);
        Check("the once and the twice moved picture mixed", [.. twice, Node(PictureKind.Lerp, [4, 5], .5f)], 6, 9, 5);
        PictureNode[] itself = [Noise(2, 4, 4, 1), .. Enumerable.Range(1, 8).Select(level => Node(PictureKind.Displace, [level, level, 0], .1f, 0, .5f))];
        Check("a picture moved by itself, 4 deep", itself, 5, 31, 16);
        Check("a picture moved by itself, 8 deep", itself, 9, 511, 256);

        var cost = PixelProgramCompiler.Compile(normal, 10).Cost;
        Require(cost.CanBecomeTexture && cost.Nodes[normal[8].Id] is { Runs: 4 } ramp && ramp.AskedBy.SequenceEqual([normal[9].Id]), "The ramp runs 4 times for the Normal Map.");
        Require(cost.Nodes[normal[9].Id].Runs == 1 && cost.Nodes[normal[6].Id].AskedBy.SequenceEqual([normal[7].Id]), "The Displace asks for the cells.");
        Require(Math.Abs(cost.Nodes.Values.Sum(node => node.Calculations) - cost.Calculations) < 1e-9, "The calculations of the nodes make the whole.");
        // What an author reads is a ratio to this number, so it changes only on purpose.
        var simple = SimpleMaterial.Recipe();
        var shown = PixelProgramCompiler.Compile("ProceduralMaterial", simple, new(Guid.NewGuid(), new("ProceduralMaterial"), "Simple", 0, 0, "Material", GraphPortCategory.Parameter), Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId)).Cost;
        Require(shown.Calculations == SimpleMaterial.Calculations && shown.TimesSimple == 1 && shown.TextureReads == 1, $"The simple material has {shown.Calculations} calculations now, and the ratio of every picture stands on {SimpleMaterial.Calculations}. Decide which is right.");
        // The age does not depend on the place: it is one step pair for all four heights.
        PictureNode[] age = [Node(PictureKind.ParticleAge, []), Noise(2, 4, 4, 1), Node(PictureKind.Multiply, [1, 2]), Node(PictureKind.NormalMap, [3], 2, .005f)];
        var aged = PixelProgramCompiler.Compile(age, 4).Cost;
        Require(aged.Steps == 4 + 2 + 4 * 2 + 1 && aged.Nodes[age[0].Id].Runs == 1 && !aged.CanBecomeTexture, "The age is shared by the heights.");
    }

    // What the editor shows of a picture: the names of who asks, and the borders of a texture that is baked once.
    private static void EditorCosts()
    {
        ProceduralPixelOperation Operation(uint kind, uint input, string? name = null) => ProceduralResourceSchema.CreatePixel(kind, input) with { Name = name };
        var still = Operation(ProceduralResourceSchema.NoiseKind, 0);
        var normal = Operation(32, 1, "Bumps");
        var noise = still with { Values = [.. still.Values.Take(3), 1, .. still.Values.Skip(4)] };
        PictureCost? Of(string kind, params ProceduralPixelOperation[] operations)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
            return CompiledPictureCosts.Of(ProceduralPixelGraph.WithRecipe(new(Guid.NewGuid(), definition.Kind, kind, 0, 0, definition.PortType, definition.PortCategory),
                new() { Operations = operations, OutputRegister = (uint)operations.Length }), []).Cost;
        }
        var moving = Of("ProceduralTexture", noise, normal);
        Require(moving is { Noises: 4, CanBecomeTexture: false, Calculated: PictureCalculated.EveryFrame, Resolution: > 0 }, "A texture that moves is drawn in every frame.");
        var marks = moving!.Cards.Values.Single(card => card.Runs == 4);
        Require(marks.AskedBy.SequenceEqual(["Bumps"]), "The mark names the Normal Map.");
        Require(Of("ProceduralTexture", still, normal) is { Calculated: PictureCalculated.Once } && Of("ProceduralMaterial", still, normal) is { CanBecomeTexture: true } material &&
            material is { Calculated: PictureCalculated.ForEachPixel, Resolution: 0, Moves: false } && material.Shares[0].Part > .5 && material.Shares.Zip(material.Shares.Skip(1)).All(pair => pair.First.Part >= pair.Second.Part), "A still texture is baked once; a material could be one.");
        var driven = Of("ProceduralMaterial", still, Operation(37, 0), ProceduralResourceSchema.WithPixelInput(Operation(18, 1), 1, 2), Operation(32, 3, "Bumps"));
        Require(moving.NormalMap == "Bumps" && Of("ProceduralTexture", still)!.NormalMap is null && driven is { NormalMap: null }, "The cost names a Normal Map whose height can be a texture.");
        Require(Of("ProceduralMaterial", Operation(37, 0))!.CanBecomeTexture == false, "The particle's colour cannot be baked.");
        Require(CompiledPictureCosts.Of(null, []) is (null, null), "No picture has no cost.");
        // A picture that is refused says why, with the node to change.
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "ProceduralMaterial");
        var large = ProceduralPixelGraph.WithRecipe(new(Guid.NewGuid(), definition.Kind, "Large", 0, 0, definition.PortType, definition.PortCategory), TooLarge());
        var (cost, refusal) = CompiledPictureCosts.Of(large, []);
        Require(cost is null && refusal is { TooLarge: true, CanBecomeTexture: true } && refusal.Message.EndsWith("Make 'Copies 1' a texture.", StringComparison.Ordinal) &&
            refusal.Node == TooLarge().Operations[6].Id, "The refusal names the node: " + refusal);
        Require(PixelProgramCompiler.TooLarge("ProceduralMaterial", TooLarge(), large, Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId))?.Message == refusal!.Message,
            "The quick check has the same message.");
        Again();
        Reported();
    }

    // Every noise is read early and again late, so they do not all fit.
    private static GraphNodeSnapshot Material(string name, int noises)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "ProceduralMaterial");
        var operations = new List<ProceduralPixelOperation>();
        for (var index = 0; index < noises; ++index)
            operations.Add(ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.NoiseKind, 0) with { Name = $"Cloud {index + 1}", Seed = (uint)index + 1 });
        for (var round = 0; round < 2; ++round)
            for (var index = 1; index <= noises; ++index)
                operations.Add(ProceduralResourceSchema.WithPixelInput(ProceduralResourceSchema.CreatePixel((uint)(round == 0 ? PictureKind.Add : PictureKind.Multiply), (uint)operations.Count), 1, (uint)index));
        // The particle's colour, so the whole cannot be a texture.
        operations.Add(ProceduralResourceSchema.CreatePixel((uint)PictureKind.ParticleColor, 0));
        operations.Add(ProceduralResourceSchema.WithPixelInput(ProceduralResourceSchema.CreatePixel((uint)PictureKind.Multiply, (uint)operations.Count - 1), 1, (uint)operations.Count));
        return ProceduralPixelGraph.WithRecipe(new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory),
            new() { Operations = [.. operations], OutputRegister = (uint)operations.Count });
    }

    /// <summary>#356: the converter program converts an effect with a heavy material, and says so.</summary>
    public static void ToldByTheConverter(string root)
    {
        foreach (var (material, told) in new[] { (Material("Heavy", 24), true), (Material("Light", 2), false) })
        {
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(new([material], []));
            using var saved = new MemoryStream();
            new ProjectFileService().SaveAsync(saved, workspace).GetAwaiter().GetResult();
            var effect = Path.Combine(Directory.CreateDirectory(Path.Combine(root, material.Name)).FullName, "effect.lfxproj");
            File.WriteAllBytes(effect, saved.ToArray());
            var start = new System.Diagnostics.ProcessStartInfo(TestEnvironment.ConverterExecutable(), ["convert", effect, Path.ChangeExtension(effect, ".lfxp")])
                { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true };
            using var process = System.Diagnostics.Process.Start(start)!;
            var error = process.StandardError.ReadToEndAsync();
            _ = process.StandardOutput.ReadToEnd();
            process.WaitForExit();
            Require(process.ExitCode == 0 && error.Result.Contains($"effect.lfxproj: Material '{material.Name}': ", StringComparison.Ordinal) == told, $"{material.Name}: exit code {process.ExitCode}, {error.Result}");
        }
    }

    // #356: a conversion without the editor says the same of a material as the editor does.
    private static void Reported()
    {
        var (light, heavy) = (Material("Light", 2), Material("Heavy", 24));
        var group = GraphNodeDefinition.All.Single(item => item.TypeName == "GraphGroup");
        var inner = new GraphNodeSnapshot(Guid.NewGuid(), group.Kind, "Inside", 0, 0, group.PortType, group.PortCategory) { ChildGraph = new([heavy], []) };
        var cost = CompiledPictureCosts.Of(heavy, []).Cost;
        Require(cost is { ComputesMuchAgain: true } && CompiledPictureCosts.Of(light, []).Cost is { ComputesMuchAgain: false }, "The heavy picture computes much again: " + cost?.ComputedAgain);
        var lines = MaterialCostReport.Of(new([light, heavy, inner], []));
        Require(lines.Count == 2 && lines[0] == lines[1] && lines[0].StartsWith($"Material 'Heavy': {Math.Round(cost!.ComputedAgain * 100)} % of its work", StringComparison.Ordinal),
            "Only the heavy material is told, in a group too: " + string.Join(" | ", lines));
        Require(lines[0].Contains(cost!.Texture is { } hint ? $"make '{hint.Node}' a texture: that saves about {Math.Round(hint.Saves * 100)} %" : "Fewer branches", StringComparison.Ordinal), "It names the editor's node: " + lines[0]);
        Require(MaterialCostReport.Of(new([ProceduralPixelGraph.WithRecipe(heavy, TooLarge())], [])).Count == 0, "A material that the conversion refuses is told there.");
    }

    private static readonly Guid[] LargeIds = [.. Enumerable.Range(0, 32).Select(_ => Guid.NewGuid())];

    /// <summary>
    /// A picture of few nodes that a material refuses: four displaced copies side by side, of four displaced copies, and so on.
    /// The ids are always the same.
    /// </summary>
    internal static ProceduralRecipe TooLarge()
    {
        List<ProceduralPixelOperation> operations = [ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.NoiseKind, 0) with { Mode = NoiseCard.Fbm }, ProceduralResourceSchema.CreatePixel((uint)PictureKind.Radial, 0)];
        for (var level = 1; level <= 4; ++level)
        {
            var copied = level == 1 ? 1u : (uint)operations.Count;
            var together = ProceduralResourceSchema.CreatePixel((uint)PictureKind.Compose4, 0) with { Name = $"Copies {level}" };
            for (var copy = 0; copy < 4; ++copy)
            {
                var displace = ProceduralResourceSchema.WithPixelInput(ProceduralResourceSchema.CreatePixel((uint)PictureKind.Displace, copied), 1, 2);
                displace.Values[1] = 90 * copy + 10 * level;
                operations.Add(displace with { Name = $"Copy {level}.{copy + 1}" });
                together = ProceduralResourceSchema.WithPixelInput(together, copy, (uint)operations.Count);
            }
            operations.Add(together);
        }
        return new() { Operations = [.. operations.Select((op, index) => op with { Id = LargeIds[index] })], OutputRegister = (uint)operations.Count };
    }

    // What the registers cost is told apart, and the node that is named really helps.
    private static void Again()
    {
        PictureNode[] few = [Noise(2, 4, 4, 1), Noise(2, 4, 4, 2), Node(PictureKind.Add, [1, 2])];
        Require(PixelProgramCompiler.Compile(few, 3).Cost.ComputedAgain == 0, "Nothing is computed again in a small picture.");
        var named = 0;
        for (var seed = 1; seed <= 12; ++seed)
        {
            var (nodes, output) = Drawn(64, seed);
            List<PictureNode> list = [.. nodes, Node(PictureKind.ParticleColor, [])];
            // Some of it takes the particle's colour, so the whole cannot be a texture.
            for (var index = 3; index < 64; ++index)
                if (list[index].Kind == PictureKind.Multiply && index % 3 == 0) list[index] = list[index] with { Inputs = [list[index].Inputs[0], list.Count] };
            var cost = PixelProgramCompiler.Compile(list, output).Cost;
            var free = PixelProgramCompiler.Compile(list, output, 1024).Cost;
            Require(cost.ComputedAgain >= 0 && cost.ComputedAgain < cost.Calculations && free.ComputedAgain == 0, "Without a limit nothing is computed again.");
            var found = PixelProgramCompiler.TextureFor(list, output, cost);
            Require(found == PixelProgramCompiler.TextureFor(list, output, cost), "The same picture names the same node.");
            if (found is not var (id, weight)) continue;
            ++named;
            var at = list.FindIndex(node => node.Id == id);
            list[at] = Node(PictureKind.TextureSample, [0]) with { Id = id };
            Require(Math.Abs(PixelProgramCompiler.Compile(list, output).Cost.Calculations - weight) < 1e-9 && weight <= cost.Calculations * .8 + 1e-9, "The named node saves what is said.");
        }
        Require(named > 0, "Some pictures must name a node to prove something.");
    }

    private static void Check(string name, PictureNode[] nodes, int output, int steps, int noises)
    {
        var program = PixelProgramCompiler.Compile(nodes, output);
        Require(program.Cost.Steps == steps && program.Steps.Length == steps && program.Cost.Noises == noises,
            $"{name}: {program.Cost.Steps} steps and {program.Cost.Noises} noises, not {steps} and {noises}.");
        Rules(program);
    }

    private static (PictureNode[] Nodes, int Output) Graph(int seed)
    {
        var random = new Random(seed);
        var nodes = new List<PictureNode>();
        PictureKind[] kinds = [PictureKind.Add, PictureKind.Multiply, PictureKind.Subtract, PictureKind.Max, PictureKind.Compose3, PictureKind.Saturate];
        for (var index = 0; index < 220; ++index)
        {
            int Earlier() => random.Next(Math.Max(1, index - 40), index + 1);
            nodes.Add(index < 5 || random.Next(6) == 0 ? Noise(2, 4, 4, (uint)index) : Node(kinds[random.Next(kinds.Length)], [Earlier(), Earlier(), Earlier()]));
        }
        var read = nodes.SelectMany(node => node.Inputs).ToHashSet();
        var output = 220;
        for (var index = 1; index < 220 && nodes.Count < 300; ++index)
            if (!read.Contains(index)) { nodes.Add(Node(PictureKind.Add, [output, index])); output = nodes.Count; }
        return ([.. nodes], output);
    }

    /// <summary>A graph as many nodes read earlier ones at random: harsher than what is drawn by hand.</summary>
    internal static (PictureNode[] Nodes, int Output) Drawn(int size, int seed)
    {
        var random = new Random(seed * 1000 + size);
        var nodes = new List<PictureNode>();
        PictureKind[] kinds = [PictureKind.Add, PictureKind.Multiply, PictureKind.Subtract, PictureKind.Max, PictureKind.Compose3, PictureKind.Saturate, PictureKind.Curve];
        for (var index = 0; index < size; ++index)
        {
            int Earlier() => random.Next(Math.Max(1, index - 40), index + 1);
            if (index < 3 || random.Next(6) == 0) { nodes.Add(Noise(2, 4, 4, (uint)index)); continue; }
            var kind = kinds[random.Next(kinds.Length)];
            nodes.Add(kind == PictureKind.Curve ? Node(kind, [Earlier()]) with { Curve = Curve([0, 4096, 65535]) } : Node(kind, [Earlier(), Earlier(), Earlier()]));
        }
        // What nobody reads is mixed into the result.
        var read = nodes.SelectMany(node => node.Inputs).ToHashSet();
        var output = size;
        for (var index = 1; index < size; ++index)
            if (!read.Contains(index)) { nodes.Add(Node(PictureKind.Add, [output, index])); output = nodes.Count; }
        return ([.. nodes], output);
    }

    private static void Registers()
    {
        // A graph of 300 nodes gives one result with few and with many registers.
        for (var seed = 1; seed <= 8; ++seed)
        {
            var (nodes, output) = Graph(seed);
            var many = PixelProgramCompiler.Compile(nodes, output, 1024, false);
            var meaning = Meaning(many);
            foreach (var registers in new[] { 16, 32, 128 })
            {
                var program = PixelProgramCompiler.Compile(nodes, output, registers, false);
                Require(program.Registers <= registers && Meaning(program) == meaning, $"Graph {seed} has another result with {registers} registers.");
                Rules(program);
                if (registers == 32) Require(program.Steps.Length < many.Steps.Length * 4, $"Graph {seed} runs {program.Steps.Length} steps instead of {many.Steps.Length}.");
            }
            Require(many.Registers > 32, "The graphs must need more than 32 registers to prove something.");
        }
        // 60 noises, read again and again by 120 products that are added up: 300 nodes, more than 32 noises alive, and 8 registers do.
        var wide = new Random(9);
        PictureNode[] sums = [.. Enumerable.Range(0, 60).Select(index => Noise(2, 4, 4, (uint)index)),
            .. Enumerable.Range(0, 120).SelectMany(index => (PictureNode[])[Node(PictureKind.Multiply, [wide.Next(1, 61), wide.Next(1, 61)]),
                Node(PictureKind.Add, [60 + index * 2, 61 + index * 2])])];
        var free = PixelProgramCompiler.Compile(sums, 300, 1024, false);
        Require(free.Registers > 32, "The sums must need more than 32 registers to prove something.");
        foreach (var registers in new[] { 8, 32, 128 })
            Require(PixelProgramCompiler.Compile(sums, 300, registers, false) is var program && program.Registers <= registers && Meaning(program) == Meaning(free),
                $"The sums have another result with {registers} registers.");
        // What cannot fit is refused, not wrong.
        Refused(() => PixelProgramCompiler.Compile(sums, 300, 2), "needs more than 2 values");
        // 48 different noises put together four by four, twice, need nine registers at once: the smallest picture that a material refuses.
        // The message names what to change.
        List<PictureNode> tree = [.. Enumerable.Range(0, 48).Select(index => Noise(2, 4, 4, (uint)index))];
        for (var first = 1; tree.Count < 63; first += 4) tree.Add(Node(PictureKind.Compose4, [first, first + 1, first + 2, first + 3]) with { Name = $"Part {tree.Count}" });
        Require(PixelProgramCompiler.Compile(tree, 63).Registers <= 8, "A third of it fits.");
        tree.Add(Node(PictureKind.Compose3, [61, 62, 63]) with { Name = "All" });
        Refused(() => PixelProgramCompiler.Compile(tree, 64), "needs more than 8 values at one time, at 'All'. Make 'Part 60' a texture.");
        Require(PixelProgramCompiler.Compile(tree, 64, PixelProgram.BakeRegisters).Registers > 8, "A texture has more registers.");
        // Chains and wide sums of any length.
        PictureNode[] chain = [Noise(2, 4, 4, 1), .. Enumerable.Range(1, 9999).Select(index => Node(PictureKind.Saturate, [index]))];
        Require(PixelProgramCompiler.Compile(chain, 10000, optimise: false) is { Steps.Length: 10000, Registers: 1 or 2 }, "A chain needs one register beside the UV.");
        Refused(() => PixelProgramCompiler.Compile([Node(PictureKind.Add, [2, 2]), Node(PictureKind.Add, [1, 1])], 1), "circle");
        Refused(() => PixelProgramCompiler.Compile([Noise(2, 4, 4, 1), .. Enumerable.Range(1, 40).Select(level => Node(PictureKind.Displace, [level, level, 0], .1f, 0, .5f))], 41), "make one of them a texture");
    }

    private static void Shapes()
    {
        // A picture that is one colour has no steps; a picture that is the UV neither.
        var colour = PixelProgramCompiler.Compile([Node(PictureKind.Constant, [], 1, 2, 3, 4)], 1);
        Require(colour is { Steps.Length: 0, Output: -1, Registers: 1 } && colour.Constants.SequenceEqual([new PixelRow(1, 2, 3, 4)]), "A constant is its row.");
        Require(PixelProgramCompiler.Compile([Node(PictureKind.Uv, [])], 1) is { Steps.Length: 0, Output: 0, Constants.Length: 0 }, "The UV is register 0.");
        // Keys are sorted, and one more row holds the fifth position.
        var ramp = PixelProgramCompiler.Compile([Node(PictureKind.ColorRamp, [0]) with { Keys = [.. Enumerable.Range(0, 5).Select(key => new PictureKey(1 - key * .25f, new(key, 0, 0, 1)))] }], 1);
        Require(ramp.Constants.Length == 1 + 2 + 5 && ramp.Constants[1] == new PixelRow(0, .25f, .5f, .75f) && ramp.Constants[2] == new PixelRow(1, 0, 0, 0) &&
            ramp.Constants[3].X == 4 && ramp.Constants[7].X == 0, "The keys of a ramp stand in order.");
        // Two equal curves share their levels.
        var curves = PixelProgramCompiler.Compile([Node(PictureKind.Curve, [0]) with { Curve = Curve([0, 9, 7, 5]) },
            Node(PictureKind.Curve, [1]) with { Curve = Curve([0, 9, 7, 5]), Variant = 1 }], 2);
        Require(curves.Constants.Length == 2 + 1 + 2 && curves.Constants[1].Y == curves.Constants[4].Y, "Equal curves share their levels.");
        // A scale is whole; a scroll is a step only if something moves.
        var noise = PixelProgramCompiler.Compile([Node(PictureKind.Noise, [0], 3.4f, 0, 1, 0, 1, .5f, 0, 0, 0, 0, 0, 2)], 1);
        Require(noise.Steps.Length == 2 && noise.Steps[0].Kind == PixelStepKind.ScrollUv && noise.Constants[-1 - noise.Steps[1].B].X == 3 &&
            noise.Constants[-1 - noise.Steps[1].B].Y == 1, "A scale of 3.4 x 0 is 3 x 1.");
        // The two-colour ramp of today with its positions the wrong way round.
        var turned = PixelProgramCompiler.Compile([Node(PictureKind.TwoColorRamp, [0], 1, 0, 0, 1, 0, 0, 1, 1, .8f, .2f)], 1);
        Require(turned.Constants[1] == new PixelRow(.2f, .8f, 0, 0) && turned.Constants[2] == new PixelRow(0, 0, 1, 1), "A ramp from .8 to .2 has its keys in order.");
    }

    // A wired value writes its lane of its row, and only that.
    private static void Wires()
    {
        PictureNode[] nodes = [Noise(2, 4, 4, 1), Noise(2, 4, 4, 2), Node(PictureKind.Lerp, [1, 2], .25f) with { Wired = [1, 0, 0] }];
        var lerp = PixelProgramCompiler.Compile(nodes, 3);
        var step = lerp.Steps[^1];
        Require(lerp.Bindings is [var blend] && blend.Row == -1 - step.C && blend.Lanes.SequenceEqual([0, 0, 0, 0]) && blend.Port == ProceduralResourceSchema.Port(nodes[2].Id, 0) &&
            lerp.Constants[blend.Row] == new PixelRow(.25f, .25f, .25f, .25f), "Lerp's blend goes to all four lanes.");
        // A row that a wire writes is not shared with an equal one.
        PictureNode[] two = [Node(PictureKind.Constant, [], 1, 1, 1, 1) with { Wired = [2] }, Node(PictureKind.Constant, [], 1, 1, 1, 1), Node(PictureKind.Add, [1, 2])];
        var sum = PixelProgramCompiler.Compile(two, 3);
        Require(sum.Constants.Length == 2 && sum.Bindings is [var green] && green.Lanes.SequenceEqual([-1, 1, -1, -1]) && green.Row == -1 - sum.Steps[0].A, "Only the wired lane is written.");
        // Normal Map with a wired step: the four offsets come from one value, limited as today.
        var normal = PixelProgramCompiler.Compile([Noise(2, 4, 4, 1), Node(PictureKind.NormalMap, [1], 2, .01f, 1) with { Wired = [2] }], 2);
        Require(normal.Steps.Count(item => item.Kind == PixelStepKind.Add) == 4 && normal.Steps.Count(item => item.Kind == PixelStepKind.Clamp) == 1 &&
            normal.Bindings is [var distance] && distance.Lanes.SequenceEqual([1, 1, 1, 1]), "A wired step moves all four heights.");
        // The picture is asked at two places and reads one row, so a wire is written once.
        PictureNode[] ring = [Node(PictureKind.Radial, [0], .5f, .5f, 2) with { Wired = [7] }, Node(PictureKind.Displace, [1, 1, 0], .1f, 0, .5f)];
        Require(PixelProgramCompiler.Compile(ring, 2) is { Steps.Length: 3, Bindings: [{ X: 0, Y: 1, Z: 2, W: -1 }] }, "Copies of a node share the wired row.");
        foreach (var program in new[] { lerp, sum, normal }) Rules(program);
    }

    /// <summary>Plain: the program without the optimiser.</summary>
    internal sealed record Asset(string File, Guid Node, byte[] Bytes, PixelProgram Program, PixelProgram Plain);

    internal static List<Asset> Assets(string repository)
    {
        var assets = new List<Asset>();
        foreach (var path in new[] { Path.Combine(repository, "Editor", "Assets", "Samples"), Path.Combine(repository, "Tests", "PastAssets") }
            .SelectMany(folder => Directory.GetFiles(folder, "*" + ProjectFileService.FileExtension, SearchOption.AllDirectories))
            .Concat(Directory.GetFiles(Path.Combine(repository, "Editor", "Assets", "Modules"), "*.lfxgroup")).Order(StringComparer.Ordinal))
        {
            // From memory, so that loading never waits: this thread is the UI's.
            using var stream = new MemoryStream(File.ReadAllBytes(path));
            Visit(ProceduralLowering.Lower(path.EndsWith(".lfxgroup", StringComparison.Ordinal) ? GroupAssetLibrary.ReadAsset(stream).Graph
                : ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph));

            void Visit(GraphSnapshot graph)
            {
                var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
                foreach (var node in graph.Nodes)
                {
                    if (ProceduralResourceSchema.Name(node.Kind) is "ProceduralTexture" or "ProceduralMaterial" && ProceduralResourceSchema.Name(node.Kind) is { } kind)
                    {
                        var recipe = ProceduralResourceSchema.ReadEffective(node);
                        var program = PixelProgramCompiler.Compile(kind, recipe, node, incoming);
                        Rules(program);
                        // A texture has 128 registers. A material has 8 and pays in every pixel for a value that it computes again (#163); the limit is where the editor warns.
                        Require(kind == "ProceduralTexture" ? program.Registers <= PixelProgram.BakeRegisters : program.Registers <= PixelProgram.MaximumRegisters && program.Cost.ComputedAgain <= program.Cost.Calculations * PixelProgramCost.ClearPart,
                            $"{path}, {node.Name}: {program.Registers} registers, {program.Cost.ComputedAgain:0.##} of its {program.Cost.Calculations:0.##} computed again.");
                        foreach (var port in incoming[node.Id].Select(edge => edge.TargetPortId).OfType<string>().Where(port => Reached(recipe).Contains(port)))
                            Require(program.Bindings.Any(binding => binding.Port == port), $"{path}: the wire to {port} writes no row.");
                        assets.Add(new(Path.GetRelativePath(repository, path).Replace('\\', '/'), node.Id,
                            program.Encode(kind, recipe), program, PixelProgramCompiler.Compile(kind, recipe, node, incoming, false)));
                    }
                    if (node.ChildGraph is { } child) Visit(child);
                }
            }
        }
        Require(assets.Count > 100, $"Only {assets.Count} pictures.");
        return assets;
    }

    // Each kind of node on noises, on the UV and on a moved UV, with its default values and with others.
    internal static IEnumerable<Asset> Kinds()
    {
        var random = new Random(356);
        foreach (var kind in Enumerable.Range(0, ProceduralResourceSchema.PixelNames.Length).Select(kind => (uint)kind).Where(kind => !ProceduralResourceSchema.IsRetired(kind) && !ProceduralResourceSchema.IsTextureOnly(kind)))
            for (var round = 0; round < 6; ++round)
            {
                float Near(float value) => value * (.7f + .6f * random.NextSingle());
                ProceduralPixelOperation Of(uint of, uint a, uint b, params float[] values)
                {
                    var created = ProceduralResourceSchema.CreatePixel(of, a);
                    values.CopyTo(created.Values, 0);
                    return created with { InputB = b, Seed = (uint)random.Next() };
                }
                ProceduralPixelOperation[] sources = [Of(3, 0, 0, 1.5f, .8f, .1f, .2f, 25, .5f, .5f), Of(ProceduralResourceSchema.NoiseKind, 0, 0, 5, 4, 1, 2, 3, .6f) with { Mode = NoiseCard.Fbm, Stretch = true }, Of(ProceduralResourceSchema.NoiseKind, 1, 0, 6, 6) with { Mode = 2 }, Of(5, 1, 0),
                    Of(40, 3, 4), Of(1, 0, 0, 1.4f, -.3f, .25f, .8f)];
                var op = ProceduralResourceSchema.CreatePixel(kind, 0);
                var values = op.Values;
                if (round > 0) for (var index = 0; index < 12; ++index) values[index] = Near(values[index]);
                switch (kind)
                {
                    case 23 when round == 3: values[0] = -1.5f; break;
                    case 24 or 25 or 28 or 44 or 45: values[0] = kind == 44 ? round % 2 : round % 4; break;
                    case 26 when round > 2: (values[0], values[1]) = round switch { 3 => (.4f, .4f), 4 => (.8f, .1f), _ => (.2f, .7f) }; break;
                    case 27 when round > 2:
                        for (var index = 0; index < 8; ++index) values[index] = random.NextSingle();
                        (values[8], values[9]) = round switch { 3 => (.5f, .5f), 4 => (.8f, .1f), _ => (.2f, .7f) };
                        break;
                    case 30 or 43: values[0] = round % 4; break;
                    case 32: (values[1], values[2]) = (round == 1 ? 0 : values[1], round % 2); break;
                    case 38:
                        values = round < 4 ? [round, 0, 1 + round, 0, 0, 0, 0, 0, 0, 0, 0, 0] : [0, 0, 4, round - 3, 3, 5, 9, 14, 0, 1, 2, 3];
                        break;
                    case 39: (values[0], values[1], values[2], values[3]) = (4, 2, round % 2, round); break;
                    case ProceduralResourceSchema.TilesKind: (values[2], values[3]) = (.5f, round / 3); break;
                    case ProceduralResourceSchema.ShapeKind: (values[4], values[5], values[6]) = (3 + round, .5f, round * .1f); break;
                    case 41 or 42: (values[0], values[1]) = (6, kind == 42 ? 3 : 0); break;
                    case ProceduralResourceSchema.MaskKind: (values[0], values[1], values[2], values[3]) = (round % 4, 3 - round % 4, 1, round / 2); break;
                    case ProceduralResourceSchema.OutputChannelsKind: values = [5, 6, -1, 3, 1, 2, 0, 0, 0, 0, .4f, 0]; break;
                }
                var count = ProceduralResourceSchema.PixelInputCount(kind);
                var place = round % 2 == 0 ? 0u : 1u;
                var takesUv = kind is >= 3 and <= 8 or 16 or 30 or 39 or 43 or 44 or 47 or >= 51 and <= 58;
                op = op with { InputA = count == 0 ? 0 : takesUv ? place : round == 5 ? 6u : 5u, InputB = count < 2 ? 0u : 3u, Values = values, Seed = (uint)random.Next(),
                    InputC = kind == ProceduralResourceSchema.DisplaceKind ? 4u : 0u, Mode = kind >= ProceduralResourceSchema.DisplaceKind && ProceduralResourceSchema.PixelMode(kind) is { } mode ? round * 2 % mode.Names.Length : 0 };
                // With a wire, and with the node's own values.
                if (kind is ProceduralResourceSchema.DivideKind or ProceduralResourceSchema.ClampKind or ProceduralResourceSchema.StepKind)
                    op = op with { InputB = round < 3 ? 0u : 3u, InputC = kind == ProceduralResourceSchema.ClampKind && round > 3 ? 4u : 0u };
                if (kind == ProceduralResourceSchema.TilesKind) op = op with { Stretch = round % 2 == 1, InputB = round < 4 ? 0u : 3u };
                // Each output of a node that has several.
                var recipe = new ProceduralRecipe { Operations = [.. sources, op], OutputRegister = PixelSource.Of(7, round % Math.Max(1, PixelSource.Outputs(kind).Count)) };
                var node = new GraphNodeSnapshot(Guid.NewGuid(), new GraphNodeKind(ProceduralResourceSchema.MaterialId), "", 0, 0, "", default);
                var none = Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId);
                var program = PixelProgramCompiler.Compile("ProceduralMaterial", recipe, node, none);
                yield return new($"{ProceduralResourceSchema.PixelNames[(int)kind]} {round}", node.Id,
                    program.Encode("ProceduralMaterial", recipe), program, PixelProgramCompiler.Compile("ProceduralMaterial", recipe, node, none, false));
            }
    }

    // Each kind of node whose values can have a wire: the program with wires after Core wrote other values into its rows, and the program of a
    // picture that is saved with these values.
    private static IEnumerable<(string Name, PixelProgram Played, PixelProgram Saved)> Played()
    {
        for (var kind = 0u; kind < (uint)ProceduralResourceSchema.PixelNames.Length; ++kind)
        {
            if (ProceduralResourceSchema.IsRetired(kind)) continue;
            var exposed = Enumerable.Range(0, 12).Where(index => ProceduralResourceSchema.CanExpose(kind, index)).ToArray();
            if (exposed.Length == 0) continue;
            var before = ProceduralResourceSchema.CreatePixel(kind, 0);
            var after = (float[])before.Values.Clone();
            foreach (var index in exposed) after[index] = after[index] * 1.2f + .05f;
            switch (kind)
            {
                case 27: (after[8], after[9]) = (.8f, .3f); break; // the other way round, which wired positions must follow
                case ProceduralResourceSchema.NoiseKind or ProceduralResourceSchema.CurlNoiseKind: // whole numbers stay whole
                    (after[0], after[1], after[2], after[3], after[4]) = (6, 5, 1, -2, 3);
                    break;
                case ProceduralResourceSchema.ScrollUvKind: (after[0], after[1]) = (1, -2); break;
                case ProceduralResourceSchema.TilesKind: (after[0], after[1]) = (5, 7); break;
                case ProceduralResourceSchema.ShapeKind: after[4] = 7; break;
                case 28 or 44 or 45: after[0] = 1; break;
                case 32: after[2] = 1; break;
                case 39: (after[0], after[1], after[2], after[3]) = (5, 3, 1, 2); break;
            }
            ProceduralRecipe Recipe(float[] values) => new() { Operations = [ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.NoiseKind, 0) with { Mode = NoiseCard.Fbm, Id = Guid.Empty },
                before with { InputA = kind is 1 or 45 ? 0u : kind is >= 22 and <= 32 ? 1u : 0u, InputB = kind is 16 or 39 ? 1u : 0u, Values = values }], OutputRegister = 2 };
            var node = new GraphNodeSnapshot(Guid.NewGuid(), new GraphNodeKind(ProceduralResourceSchema.MaterialId), "", 0, 0, "", default);
            var bits = exposed.Aggregate(0u, (all, index) => all | 1u << index);
            var played = PixelProgramCompiler.Compile("ProceduralMaterial", Recipe(before.Values), node, (id, block) => id == before.Id ? bits >> block * 4 & 15 : 0);
            var rows = (PixelRow[])played.Constants.Clone();
            foreach (var binding in played.Bindings)
            {
                float Lane(int lane) => binding.Lanes[lane] < 0 ? rows[binding.Row][lane] : after[binding.Block * 4 + binding.Lanes[lane]];
                rows[binding.Row] = new(Lane(0), Lane(1), Lane(2), Lane(3));
            }
            yield return ("Wired " + ProceduralResourceSchema.PixelNames[kind], played with { Constants = rows },
                PixelProgramCompiler.Compile("ProceduralMaterial", Recipe(after), node, (_, _) => 0));
        }
    }

    private static HashSet<string> Reached(ProceduralRecipe recipe) => [.. ProceduralPixelCompilation.Compile(recipe).Operations
        .SelectMany(op => Enumerable.Range(0, 3).Where(block => Enumerable.Range(block * 4, 4).Any(value => ProceduralResourceSchema.PixelParameterName((int)op.Kind, value) is not null))
            .Select(block => ProceduralResourceSchema.Port(op.Id, block)))];

    /// <summary>The rules of LbPixelProgram.h that Core checks: whole numbers, registers that were written, rows that exist.</summary>
    internal static void Rules(PixelProgram program)
    {
        var written = new bool[Math.Max(1, program.Registers)];
        written[0] = true;
        void Readable(int input) => Require(input == PixelProgram.NoInput || (input < 0 ? -1 - input < program.Constants.Length : input < program.Registers && written[input]), $"Input {input} cannot be read.");
        foreach (var step in program.Steps)
        {
            Readable(step.A); Readable(step.B); Readable(step.C); Readable(step.D);
            Require(step.Destination >= 0 && step.Destination < program.Registers && step.Table >= 0 && (step.Table == 0 || step.Table < program.Constants.Length), "A step is out of range.");
            written[step.Destination] = true;
        }
        Readable(program.Output);
        Require(program.Output != PixelProgram.NoInput && program.Constants.All(row => Enumerable.Range(0, 4).All(lane => float.IsFinite(row[lane]))), "A row is not finite.");
        Require(program.Bindings.All(binding => binding.Row >= 0 && binding.Row < program.Constants.Length && binding.Lanes.All(lane => lane is >= -1 and <= 3)), "A wire writes outside.");
    }

    /// <summary>What the result is made of: each register as a number for its operation, the meanings of its inputs, and its rows.</summary>
    private static string Meaning(PixelProgram program)
    {
        var registers = new string[Math.Max(1, program.Registers)];
        registers[0] = "uv";
        string Input(int input) => input == PixelProgram.NoInput ? "-" : input < 0 ? program.Constants[-1 - input].ToString() : registers[input];
        foreach (var step in program.Steps)
        {
            IEnumerable<PixelRow> Rows(int first, int count) => program.Constants.Skip(first).Take(count);
            var table = step.Kind switch
            {
                PixelStepKind.NormalFromHeights => Rows(step.Table, 1),
                PixelStepKind.OutputChannels => Rows(step.Table, 2),
                PixelStepKind.ParticleParam => Rows(step.Table, 3),
                PixelStepKind.ColorRamp when (int)program.Constants[step.Table].X is var keys => Rows(step.Table, 1 + (keys + 3) / 4 + keys),
                PixelStepKind.Curve when program.Constants[step.Table + 1] is var range => [program.Constants[step.Table], range with { Y = 0 }, .. Rows((int)range.Y, ((int)range.X + 3) / 4)],
                _ => []
            };
            var text = $"{step.Kind}/{step.Variant}({Input(step.A)};{Input(step.B)};{Input(step.C)};{Input(step.D)})[{string.Join(' ', table)}]";
            registers[step.Destination] = Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(text)), 0, 12);
        }
        return Input(program.Output);
    }

    /// <summary>The twelve values of a compiled material's first Particle Param.</summary>
    internal static float[] ParticleParam(byte[] definition) => ParticleParams(definition).First();

    /// <summary>The same of each of them, in the order of the steps.</summary>
    internal static IEnumerable<float[]> ParticleParams(byte[] definition)
    {
        float Number(int index) => BitConverter.ToSingle(definition, 48 + index * 4);
        var kinds = StepKinds(definition);
        for (var step = 0; step < kinds.Length; ++step)
            if (kinds[step] == PixelStepKind.ParticleParam)
                yield return [.. Enumerable.Range(kinds.Length * 8 + (int)Number(step * 8 + 6) * 4, 12).Select(Number)];
    }

    internal static PixelStepKind[] StepKinds(byte[] definition) =>
        [.. Enumerable.Range(0, BitConverter.ToInt32(definition, 32)).Select(step => (PixelStepKind)(int)BitConverter.ToSingle(definition, 48 + step * 32))];

    private static void Refused(Action compile, string part)
    {
        try { compile(); }
        catch (InvalidDataException error) when (error.Message.Contains(part, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected a refusal with '{part}'.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
