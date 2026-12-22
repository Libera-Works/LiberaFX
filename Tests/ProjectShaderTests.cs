using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

/// <summary>
/// #326: an operator written as a shader function in a project's node pack: what is refused, what a package says about it, and the
/// fixtures of Godot's project_shader_smoke (docs/design/shared-contracts.md 8.7).
/// </summary>
internal static class ProjectShaderTests
{
    private const string Curve = """
        // The same curve as the built-in Smoothstep.
        float StudioRamp(float t)
        {
            return t * t * (3.0 - 2.0 * t);
        }

        float StudioStep(float edge0, float edge1, float value)
        {
            if (edge0 == edge1) return 0.0;
            return StudioRamp(saturate((value - edge0) / (edge1 - edge0)));
        }
        """;

    public static void Run()
    {
        var root = Path.Combine(AppDataDirectory.Root, "project-shader-tests", Guid.NewGuid().ToString("N")[..8]);
        void Refused(string name, string shader, string pack, params string[] expected)
        {
            var folder = Path.Combine(root, name);
            Pack(folder, shader, pack);
            ProjectNodePacks.Use([folder], "studio");
            var error = ProjectNodePacks.Found.Single().Error ?? throw new InvalidOperationException($"{name}: must be refused.");
            foreach (var part in expected) Require(error.Contains(part, StringComparison.Ordinal), $"{name}: '{part}' is not in: {error}");
        }
        try
        {
            Refused("buffer", Curve.Replace("return t * t", "return LiberaGpuParticles[0].Age * t"), Operators(), "step.lsl, line 4", "'LiberaGpuParticles'");
            Refused("directive", "#include \"other.lsl\"\n" + Curve, Operators(), "step.lsl, line 1", "'#'");
            Refused("name", Curve.Replace("StudioRamp", "Ramp"), Operators(), "line 2", "must start with 'Studio'");
            Refused("missing", Curve.Replace("StudioStep", "StudioOther"), Operators(), "operator 'Step'", "has the function 'StudioStep'");
            Refused("arguments", Curve.Replace("float edge1, ", ""), Operators(), "line 7", "float StudioStep(float edge0, float edge1, float value)");
            Refused("vector", Curve.Replace("float value", "float3 value"), Operators(), "expected");
            Refused("both", Curve, Operators("\"graph\": \"value\","), "cannot be used together");
            Refused("policy", Curve, Operators().Replace("FloatBroadcast", "ArithmeticBroadcast"), "FloatUnary and FloatBroadcast");

            // The text is part of the hash: a package made with another text must not run.
            string Table(string shader, string name)
            {
                var folder = Path.Combine(root, name);
                Pack(folder, shader, Operators());
                ProjectNodePacks.Use([folder], "studio");
                return ProjectNodePacks.Interpreter().Single().Table;
            }
            var table = Table(Curve, "first");
            Require(Table(Curve.Replace("\n", "\r\n").Replace("\r\r", "\r"), "lines") == table, "Line ends do not change the hash");
            Require(Table(Curve.Replace("3.0", "3.1"), "changed") != table, "A changed function changes the hash");

            Fingerprint(root, table);
            ProjectNodePacks.Use([Path.Combine(root, "first")], "studio");
            var own = Kernel(Compile(project: true));
            var packs = own.GetProperty("operatorPacks").EnumerateArray().Select(item => item.GetProperty("id").GetString() + "=" + item.GetProperty("table").GetString()).ToArray();
            Require(packs.SequenceEqual(["libera.nodes.gpu=" + GpuOperatorNames.Packs[0].Table, "studio.nodes.fx=" + table]), "The packet names the pack and its table: " + string.Join(" ", packs));
            Require(own.GetProperty("operators").EnumerateArray().Any(item => item.GetProperty("op").GetUInt32() == 1024 && item.GetProperty("name").GetString() == "studio.nodes.fx/Step"), "The packet names the operator");
            // Only the simulation has the project's functions; another interpreter would give 0 without a word.
            Require(GpuOperatorNames.TryParse("studio.nodes.fx/Step", out var step, out _), "The operator is known");
            try
            {
                GpuRenderKernel.Compile(new KernelGraph { Id = "render", Stage = KernelStage.Render, Writes = [new("w", "output:0", "s")],
                    Nodes = [new() { Id = "a", Op = GpuOp.Constant, Type = GpuType.Float, Value = [1] }, new() { Id = "s", Op = step, Type = GpuType.Float, Inputs = ["a", "a", "a"] }] }, ParticleAbi.Attributes);
                throw new InvalidOperationException("A Render Graph took a project's shader function.");
            }
            catch (GpuValidationException error) { Require(error.Message.Contains("studio.nodes.fx/Step", StringComparison.Ordinal), "The refusal names the operator: " + error.Message); }
            var plain = Kernel(Compile(project: false)).GetRawText();
            Require(!plain.Contains("studio", StringComparison.Ordinal), "An effect without it names the built-in pack only");
            ProjectNodePacks.Use([], null);
            Require(Kernel(Compile(project: false)).GetRawText() == plain, "The project's pack does not change other effects");
        }
        finally { ProjectNodePacks.Use([], null); }
        Console.WriteLine("Project shader operators: refusals, names and hash.");
    }

    // The plugin takes the file only when it was made from the very text that is compiled into it, whatever the line ends of the checkout.
    private static void Fingerprint(string root, string table)
    {
        var repository = GodotPackagePreviewTests.FindRepositoryRoot();
        string settings = Path.Combine(root, "project.lfxsettings"), output = Path.Combine(root, "shader");
        File.WriteAllText(settings, """{ "version": 1, "owner": "studio" }""");
        using var converter = Process.Start(new ProcessStartInfo(TestEnvironment.ConverterExecutable(),
            ["shaders", "--root", repository, "--project", settings, "--nodes", Path.Combine(root, "first"), "--outdir", output]) { RedirectStandardError = true, RedirectStandardOutput = true })!;
        var printed = converter.StandardOutput.ReadToEndAsync();
        var error = converter.StandardError.ReadToEnd();
        converter.WaitForExit();
        Require(converter.ExitCode == 0, "shaders --project: " + printed.Result + error);
        using var file = JsonDocument.Parse(File.ReadAllText(Path.Combine(output, "libera-interpreter.json")));
        var source = File.ReadAllText(Path.Combine(repository, "Plugins/Godot/src/Gpu/Shaders/LiberaGpuParticle.cpp")).Replace("\r\n", "\n");
        var start = source.IndexOf("kLbGpuParticleSimulate", StringComparison.Ordinal);
        var embedded = string.Concat(Regex.Matches(source[start..source.IndexOf("const char*", start, StringComparison.Ordinal)], "R\"LFX\\((.*?)\\)LFX\"", RegexOptions.Singleline).Select(piece => piece.Groups[1].Value));
        Require(embedded.Length > 1000 && file.RootElement.GetProperty("shipped").GetString() == Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(embedded))),
            "The file names the plugin's own text");
        Require(file.RootElement.GetProperty("simulate").GetString()!.Contains("#line 1 1\n// The same curve", StringComparison.Ordinal), "A message of the compiler names the project's line");
        Require(file.RootElement.GetProperty("packs")[0].GetProperty("table").GetString() == table, "The file has the same hash as a package");
    }

    /// <summary>
    /// good/ and broken/ (a node pack each: regen-fixtures.py runs the converter over them), own.lfxp and broken.lfxp with the project's
    /// operator, plain.lfxp without. In each, Color is the curve over (Age, 2 Age, Age / 2, 1) and Rotation the curve over Age.
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        foreach (var (name, shader) in new[] { ("good", Curve), ("broken", Curve.Replace("return t * t", "return missing * t")) })
        {
            var folder = Path.Combine(directory, name);
            Pack(folder, shader, Operators());
            File.WriteAllText(Path.Combine(folder, "project.lfxsettings"), """{ "version": 1, "owner": "studio" }""");
            ProjectNodePacks.Use([folder], "studio");
            File.WriteAllBytes(Path.Combine(directory, name == "good" ? "own.lfxp" : "broken.lfxp"), SpawnableGroupPackageBinary.Serialize(Compile(project: true)));
        }
        ProjectNodePacks.Use([], null);
        File.WriteAllBytes(Path.Combine(directory, "plain.lfxp"), SpawnableGroupPackageBinary.Serialize(Compile(project: false)));
    }

    /// <summary>
    /// For Tools/Benchmarks/Measure-ProjectShader.py: an Update of eight smoothsteps on four lanes each, 100000 particles a child, with the
    /// built-in operator (builtin.lfxp), as a formula (formula.lfxp), and as a project's shader function that is the only one (one/) or the
    /// last of 32 (many/).
    /// </summary>
    public static void WriteBenchmark(string directory)
    {
        Directory.CreateDirectory(directory);
        void Write(string name, GpuOp? step) => File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(
            SpawnableGroupPackage.Compile(LiberaFx.Tests.DrawOrderTests.GpuChildrenDocument(100_000, 50_000, change: program => Steps(program, step)))));
        GpuOp Own(string folder, string id)
        {
            File.WriteAllText(Path.Combine(directory, folder, "project.lfxsettings"), """{ "version": 1, "owner": "studio" }""");
            ProjectNodePacks.Use([Path.Combine(directory, folder)], "studio");
            return GpuOperatorNames.TryParse("studio.nodes.fx/" + id, out var found, out var problem) ? found : throw new InvalidOperationException(problem);
        }
        try
        {
            Write("builtin", null);
            Pack(Path.Combine(directory, "one"), Curve, Operators());
            Write("one", Own("one", "Step"));
            // Every function differs, so that no compiler can make one of them.
            var curves = string.Join("\n\n", Enumerable.Range(1, 32).Select(index => Curve.Replace("StudioRamp", $"StudioRamp{index}").Replace("StudioStep", $"StudioStep{index}")
                .Replace("3.0 -", index == 32 ? "3.0 -" : $"3.{index:00} -")));
            var entries = string.Join(", ", Enumerable.Range(1, 32).Select(index => Entry("Step" + index, $"\"lsl\": \"StudioStep{index}\"")));
            Pack(Path.Combine(directory, "many"), curves, PackFile(entries));
            Write("many", Own("many", "Step32"));
            Directory.CreateDirectory(Path.Combine(directory, "formula", "fx"));
            File.WriteAllText(Path.Combine(directory, "formula", "fx", NodePackFile.FileName), PackFile(
                """{ "id": "Ramp", "typePolicy": "FloatUnary", "graph": "t * t * (3.0 - 2.0 * t)", "inputs": [{ "id": "t", "type": "Float" }] }, """ +
                Entry("Step", "\"graph\": \"Ramp(saturate((value - edge0) / (edge1 - edge0)))\"")));
            Write("formula", Own("formula", "Step"));
        }
        finally { ProjectNodePacks.Use([], null); }

        static string PackFile(string operators) => $$"""{ "schemaVersion": 1, "id": "studio.nodes.fx", "version": "1.0.0", "operators": [{{operators}}] }""";
        static string Entry(string id, string body) => $$"""
            { "id": "{{id}}", "typePolicy": "FloatBroadcast", {{body}}, "inputs": [
              { "id": "edge0", "type": "Float" }, { "id": "edge1", "type": "Float" }, { "id": "value", "type": "Float" }] }
            """;
    }

    private static GpuProgram Steps(GpuProgram program, GpuOp? step)
    {
        var spawn = GpuDsl.Compile("""
            @Position = emitterPosition + float3(random(@Seed, 1000u), random(@Seed, 1001u), random(@Seed, 1002u)) * 4.0;
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1.9;
            @Size = float2(0.01, 0.01);
            @Color = float4(0.12, 0.65, 1, 0.4);
            """, "spawn", KernelStage.Spawn);
        var lines = string.Concat(Enumerable.Range(1, 8).Select(index => $"let c{index} = smoothstep(0.1, 0.9, c{index - 1});\n"));
        var update = GpuDsl.Compile("let c0 = float4(@Age * 0.5, @Age * 0.3, @Age * 0.7, 0.5);\n" + lines + "@Color = c8;", "update", KernelStage.Update);
        if (step is { } own) update = update with { Nodes = [.. update.Nodes.Select(node => node.Op == GpuOp.Smoothstep ? node with { Op = own } : node)] };
        return program with { Kernels = [spawn, update] };
    }

    private static string Operators(string extra = "") => $$"""
        { "schemaVersion": 1, "id": "studio.nodes.fx", "version": "1.0.0", "operators": [
          { "id": "Step", "typePolicy": "FloatBroadcast", "lsl": "StudioStep", {{extra}} "inputs": [
            { "id": "edge0", "type": "Float" }, { "id": "edge1", "type": "Float" }, { "id": "value", "type": "Float" }] }] }
        """;

    private static void Pack(string folder, string shader, string pack)
    {
        var shaders = Directory.CreateDirectory(Path.Combine(folder, "fx", NodePackShader.Folder)).FullName;
        File.WriteAllText(Path.Combine(folder, "fx", NodePackFile.FileName), pack);
        File.WriteAllText(Path.Combine(shaders, "step.lsl"), shader);
    }

    private static SpawnableGroupPackage Compile(bool project)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var gpu = GpuParticleEditorService.Create(workspace);
        GpuNode Node(string id, GpuOp op, GpuType type, params string[] inputs) => new() { Id = id, Op = op, Type = type, Inputs = [.. inputs] };
        GpuNode Number(string id, double value) => Node(id, GpuOp.Constant, GpuType.Float) with { Value = [value] };
        GpuEdit Add(GpuNode node) => new() { Action = "add", KernelId = "update", Node = node };
        var step = project ? (GpuOperatorNames.TryParse("studio.nodes.fx/Step", out var found, out var problem) ? found : throw new InvalidOperationException(problem)) : GpuOp.Smoothstep;
        var update = GpuParticleEditorService.ReadProgram(workspace.CreateSnapshot().Nodes.Single(node => node.Id == gpu.Id)).Kernels.Single(kernel => kernel.Id == "update");
        GpuParticleEditorService.Apply(workspace, gpu.Id, [
            .. update.Writes.Select(write => new GpuEdit { Action = "write-remove", KernelId = "update", NodeId = write.Id }),
            .. Enumerable.Reverse(update.Nodes).Select(node => new GpuEdit { Action = "remove", KernelId = "update", NodeId = node.Id }),
            Add(Node("age", GpuOp.ReadAttribute, GpuType.Float) with { Attribute = "Age" }), Add(Number("from", 0.1)), Add(Number("to", 0.9)),
            Add(Number("two", 2)), Add(Number("half", 0.5)), Add(Number("one", 1)),
            Add(Node("faster", GpuOp.Mul, GpuType.Float, "age", "two")), Add(Node("slower", GpuOp.Mul, GpuType.Float, "age", "half")),
            Add(Node("lanes", GpuOp.Compose, GpuType.Float4, "age", "faster", "slower", "one")),
            Add(Node("curve", step, GpuType.Float, "from", "to", "age")), Add(Node("curves", step, GpuType.Float4, "from", "to", "lanes")),
            new() { Action = "write", KernelId = "update", Write = new("turn", "Rotation", "curve") },
            new() { Action = "write", KernelId = "update", Write = new("tint", "Color", "curves") }
        ], requireValid: true);
        return SpawnableGroupPackage.Compile(workspace.CreateSnapshot());
    }

    private static JsonElement Kernel(SpawnableGroupPackage package)
    {
        using var programs = JsonDocument.Parse(package.RootGpuPrograms);
        return programs.RootElement.GetProperty("programs").EnumerateArray().Single().GetProperty("delivery").GetProperty("registerKernels")
            .EnumerateArray().Single(item => item.GetProperty("id").GetString() == "update").Clone();
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
