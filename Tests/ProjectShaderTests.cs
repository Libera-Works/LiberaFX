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
            Refused("both", Curve, Operators(extra: "\"graph\": \"value\","), "cannot be used together");
            Refused("policy", Curve, Operators().Replace("FloatBroadcast", "ArithmeticBroadcast"), "FloatUnary and FloatBroadcast");

            // What the package says of the pack: the table is how its operators are called, the source is the text of the functions.
            (string Version, string Table, string Source) Record(string name, string shader, string pack)
            {
                var folder = Path.Combine(root, name);
                Pack(folder, shader, pack);
                ProjectNodePacks.Use([folder], "studio");
                var entry = Kernel(Compile(project: true)).GetProperty("operatorPacks").EnumerateArray().Single(item => item.GetProperty("id").GetString() == "studio.nodes.fx");
                string Text(string field) => entry.GetProperty(field).GetString()!;
                return (Text("version"), Text("table"), Text("source"));
            }
            const string other = """{ "id": "Another", "typePolicy": "FloatUnary", "lsl": "StudioRamp", "inputs": [{ "id": "t", "type": "Float" }] }""";
            var first = Record("first", Curve, Operators());
            Require(first.Version == "1.0.0", "The package has the pack's version: " + first.Version);
            Require(Record("lines", Curve.Replace("\r\n", "\n").Replace("\n", "\r\n"), Operators()) == first, "Line ends change nothing");
            var changed = Record("changed", Curve.Replace("3.0", "3.1"), Operators("1.3.0"));
            Require(changed.Version == "1.3.0" && changed.Table == first.Table && changed.Source != first.Source, "A changed function changes the source, not the table");
            Require(Record("more", Curve, Operators().Replace("\"operators\": [", $"\"operators\": [{other},")) == first, "Another operator of the pack changes nothing");
            foreach (var (from, to) in new[] { ("\"value\"", "\"amount\""), ("\"id\": \"edge0\", \"type\": \"Float\" }, { \"id\": \"edge1\"", "\"id\": \"edge1\", \"type\": \"Float\" }, { \"id\": \"edge0\"") })
                Require(Operators().Contains(from) && Record("call", Curve, Operators().Replace(from, to)).Table != first.Table, "Another call changes the table: " + to);
            SharedExample(Path.Combine(root, "example"));

            Fingerprint(root, first.Source);
            UnityFiles(root);
            Checked(root);
            WithDll(root);
            ProjectNodePacks.Use([Path.Combine(root, "first")], "studio");
            var own = Kernel(Compile(project: true));
            var builtIn = own.GetProperty("operatorPacks")[0].GetRawText();
            Require(builtIn == $$"""{"id":"libera.nodes.gpu","table":"{{GpuOperatorNames.Packs[0].Table}}"}""", "The built-in pack has its id and table only: " + builtIn);
            Require(own.GetProperty("operators").EnumerateArray().Any(item => item.GetProperty("op").GetUInt32() == 1024 && item.GetProperty("name").GetString() == "studio.nodes.fx/Step"), "The packet names the operator");
            // Only the simulation has the project's functions; another interpreter would give 0 without a word.
            Require(GpuOperatorNames.TryParse("studio.nodes.fx/Step", out var step, out _), "The operator is known");
            try
            {
                GpuRenderKernel.Compile(new KernelGraph { Id = "render", Stage = KernelStage.Render, Writes = [new("w", "output:0", "s")],
                    Nodes = [new() { Id = "a", Op = GpuOp.Constant, Type = GpuType.Float, Value = [1] }, new() { Id = "s", Op = step, Type = GpuType.Float, Inputs = ["a", "a", "a"] }] }, GpuParticleRecord.Fixed);
                throw new InvalidOperationException("A Render Graph took a project's shader function.");
            }
            catch (GpuValidationException error) { Require(error.Message.Contains("studio.nodes.fx/Step", StringComparison.Ordinal), "The refusal names the operator: " + error.Message); }
            var plain = Kernel(Compile(project: false)).GetRawText();
            Require(!plain.Contains("studio", StringComparison.Ordinal), "An effect without it names the built-in pack only");
            ProjectNodePacks.Use([], null);
            Require(Kernel(Compile(project: false)).GetRawText() == plain, "The project's pack does not change other effects");
        }
        finally { ProjectNodePacks.Use([], null); }
        Console.WriteLine("Project shader operators: refusals, names, and what a package says about the pack.");
    }

    // The hashed text, with the pack and the hash of Core's projectOperators() in GpuPayloadTests.cpp: the two sides must not drift apart.
    private static void SharedExample(string folder)
    {
        const string table = "83b095d9";
        string[] calls = ["Ramp FloatUnary t:Float", "Step FloatBroadcast edge:Float value:Float"];
        Pack(folder, """
            float StudioRamp(float t) { return t; }
            float StudioStep(float edge, float value) { return value - edge; }
            """, """
            { "schemaVersion": 1, "id": "studio.nodes.fx", "version": "1.2.0", "operators": [
              { "id": "Step", "typePolicy": "FloatBroadcast", "lsl": "StudioStep", "inputs": [{ "id": "edge", "type": "Float" }, { "id": "value", "type": "Float" }] },
              { "id": "Ramp", "typePolicy": "FloatUnary", "lsl": "StudioRamp", "inputs": [{ "id": "t", "type": "Float" }] }] }
            """);
        ProjectNodePacks.Use([folder], "studio");
        var operators = (ProjectNodePacks.Found.Single().Pack ?? throw new InvalidOperationException(ProjectNodePacks.Found.Single().Error)).Operators;
        Require(operators.Select(NodePackShader.Call).Order(StringComparer.Ordinal).SequenceEqual(calls), "The calls: " + string.Join(" | ", operators.Select(NodePackShader.Call)));
        Require(NodePackShader.Table(operators) == table, "The hash of the calls: " + NodePackShader.Table(operators));
        var native = File.ReadAllText(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Core/tests/Gpu/GpuPayloadTests.cpp"));
        foreach (var part in calls.Append("0x" + table)) Require(native.Contains(part, StringComparison.Ordinal), $"Core's test has not the same example: {part}");
    }

    // The plugin takes the file only when it was made from the very text that is compiled into it, whatever the line ends of the checkout.
    private static void Fingerprint(string root, string source)
    {
        var repository = GodotPackagePreviewTests.FindRepositoryRoot();
        string settings = Path.Combine(root, "project.lfxsettings"), output = Path.Combine(root, "shader");
        File.WriteAllText(settings, """{ "version": 1, "owner": "studio" }""");
        RunConverter(0, "--root", repository, "--project", settings, "--nodes", Path.Combine(root, "first"), "--outdir", output);
        using var file = JsonDocument.Parse(PackageBlock.Read(PackageBlocks.ShaderBlock, File.ReadAllBytes(Path.Combine(output, "libera-interpreter.lfxshaders"))));
        var plugin = File.ReadAllText(Path.Combine(repository, "Plugins/Godot/src/Gpu/Shaders/LiberaGpuParticle.cpp")).Replace("\r\n", "\n");
        var start = plugin.IndexOf("kLbGpuParticleSimulate", StringComparison.Ordinal);
        var embedded = string.Concat(Regex.Matches(plugin[start..plugin.IndexOf("const char*", start, StringComparison.Ordinal)], "R\"LFX\\((.*?)\\)LFX\"", RegexOptions.Singleline).Select(piece => piece.Groups[1].Value));
        Require(embedded.Length > 1000 && file.RootElement.GetProperty("shipped").GetString() == Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(embedded))),
            "The file names the plugin's own text");
        Require(Encoding.UTF8.GetString(file.RootElement.GetProperty("simulate").GetBytesFromBase64()).Contains("#line 1 1\n// The same curve", StringComparison.Ordinal), "A message of the compiler names the project's line");
        var pack = file.RootElement.GetProperty("packs")[0];
        Require(pack.GetProperty("version").GetString() == "1.0.0" && pack.GetProperty("source").GetString() == source, "The file has the version and the source of a package");
        var step = pack.GetProperty("operators")[0];
        Require(step.GetProperty("typePolicy").GetString() == "FloatBroadcast" && string.Join(' ', step.GetProperty("inputs").EnumerateArray()
            .Select(input => $"{input.GetProperty("id").GetString()}:{input.GetProperty("type").GetString()}")) == "edge0:Float edge1:Float value:Float", "The file says how the operator is called");
    }

    private static string RunConverter(int exitCode, params string[] arguments)
    {
        using var converter = Process.Start(new ProcessStartInfo(TestEnvironment.ConverterExecutable(), ["shaders", .. arguments]) { RedirectStandardError = true, RedirectStandardOutput = true })!;
        var printed = converter.StandardOutput.ReadToEndAsync();
        var error = converter.StandardError.ReadToEnd();
        converter.WaitForExit();
        Require(converter.ExitCode == exitCode, $"shaders --project ended with {converter.ExitCode}: {printed.Result}{error}");
        return printed.Result + error;
    }

    // #327: Unity's files, written with the sources that the converter has beside it.
    private static void UnityFiles(string root)
    {
        string settings = Path.Combine(root, "project.lfxsettings"), output = Path.Combine(root, "Assets", "Resources");
        string Write(string pack, int exitCode = 0, string? to = null) =>
            RunConverter(exitCode, "--project", settings, "--nodes", Path.Combine(root, pack), "--engine", "unity", "--outdir", to ?? output);
        JsonElement Read(string path)
        {
            using var file = JsonDocument.Parse(PackageBlock.Read(PackageBlocks.ShaderBlock, File.ReadAllBytes(path)));
            return file.RootElement.Clone();
        }
        Require(Write("first", 1, Path.Combine(root, "Shaders")).Contains("named Resources", StringComparison.Ordinal), "Unity finds the files in a Resources folder only");
        Write("first");
        var package = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Plugins/Unity/Runtime/Resources");
        var list = Read(Path.Combine(output, "LiberaProjectShaders.bytes"));
        Require(File.ReadAllText(Path.Combine(package, "LiberaGpuParticle.hash.txt")) == list.GetProperty("shipped").GetString(), "The list names the package's own shader");
        var table = list.GetProperty("table").GetString()!;
        var path = Path.Combine(output, "LiberaProjectGpuParticle.compute");
        var text = File.ReadAllText(path);
        foreach (var part in new[] { $"#pragma kernel LiberaTable_{table}\n", "\n#line 1 \"studio.nodes.fx/shaders/step.lsl\"\n// The same curve", "if (op == 1024u) return StudioStep(a, b, c);" })
            Require(text.Contains(part, StringComparison.Ordinal), "The shader has not: " + part);
        // Without what was added it is the shipped shader.
        var rest = Regex.Replace(text, @"^#pragma kernel LiberaTable_\w+\n|\n\[numthreads\(1, 1, 1\)\] void LiberaTable_\w+\(\) \{\}\n$|\n// The project's node packs.*?return 0\.0;\n\}\n\n|    else if \(op >= 1024u\)\n    \{.*?\n    \}\n", "", RegexOptions.Singleline);
        Require(rest == File.ReadAllText(Path.Combine(package, "LiberaGpuParticle.compute")).Replace("\r\n", "\n"), "It is the shipped shader and the project's functions");
        // Direct3D 12 gets the same text for the other compiler, in the package (#577) and in the project's files.
        string Shipped(string name) => File.ReadAllText(Path.Combine(package, name)).Replace("\r\n", "\n");
        Require(Shipped("LiberaGpuParticleD3D12.compute") == "#pragma use_dxc\n" + Shipped("LiberaGpuParticle.compute"), "The package has the shader for DXC too");
        var other = File.ReadAllText(Path.Combine(output, "LiberaProjectGpuParticleD3D12.compute"));
        Require(!text.Contains("use_dxc", StringComparison.Ordinal) && other.StartsWith("#pragma use_dxc\n", StringComparison.Ordinal)
            && Regex.Replace(other["#pragma use_dxc\n".Length..], "#line [0-9]+ \"LiberaProject.*", "") == Regex.Replace(text, "#line [0-9]+ \"LiberaProject.*", ""), "Direct3D 12 has the same shader for DXC");
        var time = File.GetLastWriteTimeUtc(path);
        Require(Write("first").Split("unchanged:").Length == 4 && File.GetLastWriteTimeUtc(path) == time, "A second run writes nothing");
        Pack(Path.Combine(root, "newer"), Curve, Operators("1.0.1"));
        var printed = Write("newer");
        Require(printed.Split("unchanged:").Length == 3 && printed.Contains("wrote:", StringComparison.Ordinal), "A new version number alone writes the list only: " + printed);
        Write("changed");
        Require(Read(Path.Combine(output, "LiberaProjectShaders.bytes")).GetProperty("table").GetString() != table, "Another function gives the kernel another name");
        var none = Directory.CreateDirectory(Path.Combine(root, "none")).Name;
        Require(Write(none).Split("no longer needed").Length == 4 && Directory.GetFiles(output).Length == 3, "Files that nobody needs are named, not deleted");
    }

    // #327: with the compiler that the user can get, a mistake in a function is told before anything is written, with its place in the author's file.
    private static void Checked(string root)
    {
        var settings = Path.Combine(root, "project.lfxsettings");
        string Write(string name, string shader, int exitCode, string engine)
        {
            Pack(Path.Combine(root, name), shader, Operators());
            return RunConverter(exitCode, "--project", settings, "--nodes", Path.Combine(root, name), "--engine", engine, "--outdir", Path.Combine(root, name, "Resources"));
        }
        // LiberaMath functions, a loop with the portable hint and a choice between vectors are what a function may have.
        const string body = "return t * t * (3.0 - 2.0 * t);";
        var allowed = Curve.Replace(body, "float3 v = t > 0.5 ? float3(t, t, t) : float3(0.0, 1.0, t);\n    LIBERA_LOOP for (int i = 0; i < 3; i++) v.x += LiberaMathSin(v.y);\n    return v.x;");
        if (!ShaderCheckCompiler.IsSupported)
        {
            Require(Write("unchecked", allowed, 0, "godot").Contains("for Windows (x64) only", StringComparison.Ordinal), "The command says that nothing was checked, and why");
            TestEnvironment.Skip("os:windows", "the check of project shader functions: its compiler is for Windows only.");
            return;
        }
        using var file = new ShaderCheckCompilerTests.StandIn(root);
        ShaderCheckCompilerTests.Store(file);
        var without = Write("unchecked", Curve.Replace("return t * t", "return missing * t"), 0, "godot");
        Require(without.Contains("Settings > Project > Node Packs", StringComparison.Ordinal), "Without the compiler the files are written, and the command says where to get it: " + without);
        file.Install();
        var fine = Write("checked", allowed, 0, "godot");
        Require(!fine.Contains("not checked", StringComparison.Ordinal), "With it, nothing is said: " + fine);
        foreach (var engine in new[] { "godot", "unity" })
        {
            var printed = Write("undeclared-" + engine, Curve.Replace("return t * t", "return missing * t"), 1, engine);
            foreach (var part in new[] { "Node pack 'studio.nodes.fx', shaders/step.lsl, line 4: the function 'StudioRamp' does not compile: ", "'missing'", "Nothing was written." })
                Require(printed.Contains(part, StringComparison.Ordinal), $"{engine}: '{part}' is not in: {printed}");
            Require(!Directory.Exists(Path.Combine(root, "undeclared-" + engine, "Resources")), engine + ": nothing is written");
        }
        // Only a compiler that really compiles the function finds this one.
        var endless = Write("endless", Curve.Replace(body, "float s = 0.0;\n    LIBERA_UNROLL for (float i = 0.0; i < t; i += 0.1) s += i;\n    return s;"), 1, "godot");
        Require(endless.Contains("'StudioRamp' does not compile", StringComparison.Ordinal), "A loop that cannot be unrolled: " + endless);
    }

    // #325: the project's shader is made from the text files alone. A pack with a DLL that nobody allowed still gives its shader operators, and nothing of the DLL runs.
    private static void WithDll(string root)
    {
        string folder = Path.Combine(root, "dll"), output = Path.Combine(root, "dll-shader"), ran = Path.Combine(root, "ran.txt"), settings = Path.Combine(root, "dll.lfxsettings");
        Pack(folder, Curve, Operators().Replace("\"version\": \"1.0.0\",", "\"version\": \"1.0.0\", \"assembly\": \"StudioTestNodes.dll\",")
            .Replace("\"operators\": [", """ "operators": [{ "id": "Pulse", "typePolicy": "FloatUnary", "handler": true, "inputs": [{ "id": "x", "type": "Float" }] },"""));
        File.Copy(Path.Combine(AppContext.BaseDirectory, "TestPack", "StudioTestNodes.dll"), Path.Combine(folder, "fx", "StudioTestNodes.dll"));
        File.WriteAllText(settings, """{ "version": 1, "owner": "studio" }""");
        var start = new ProcessStartInfo(TestEnvironment.ConverterExecutable(),
            ["shaders", "--root", GodotPackagePreviewTests.FindRepositoryRoot(), "--project", settings, "--nodes", folder, "--outdir", output]) { RedirectStandardError = true, RedirectStandardOutput = true };
        start.Environment["LIBERAFX_TEST_PACK"] = "pulse";
        start.Environment["LIBERAFX_TEST_PACK_RAN"] = ran;
        using var converter = Process.Start(start)!;
        var printed = converter.StandardOutput.ReadToEndAsync();
        var error = converter.StandardError.ReadToEnd();
        converter.WaitForExit();
        Require(converter.ExitCode == 0, "shaders --project with a DLL: " + printed.Result + error);
        Require(!File.Exists(ran), "No code of the DLL has run");
        using var file = JsonDocument.Parse(PackageBlock.Read(PackageBlocks.ShaderBlock, File.ReadAllBytes(Path.Combine(output, "libera-interpreter.lfxshaders"))));
        Require(file.RootElement.GetProperty("packs")[0].GetProperty("operators").EnumerateArray().Single().GetProperty("id").GetString() == "Step", "The shader operator is there, and only it");
    }

    /// <summary>
    /// good/, broken/ and changed/ (a node pack each: regen-fixtures.py runs the converter over them; changed/ is a later version whose function
    /// gives 1 - the curve), own.lfxp and broken.lfxp with the project's operator, plain.lfxp without. In each, Color is the curve over (Age, 2 Age, Age / 2, 1) and Rotation the curve over Age.
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        foreach (var (name, shader, version) in new[] { ("good", Curve, "1.0.0"), ("broken", Curve.Replace("return t * t", "return missing * t"), "1.0.0"),
            ("changed", Curve.Replace("return t * t * (3.0 - 2.0 * t)", "return 1.0 - t * t * (3.0 - 2.0 * t)"), "1.3.0") })
        {
            var folder = Path.Combine(directory, name);
            Pack(folder, shader, Operators(version));
            File.WriteAllText(Path.Combine(folder, "project.lfxsettings"), """{ "version": 1, "owner": "studio" }""");
            if (name == "changed") continue;
            ProjectNodePacks.Use([folder], "studio");
            Write(name == "good" ? "own" : "broken", project: true);
        }
        ProjectNodePacks.Use([], null);
        Write("plain", project: false);
        NodePackCpuTests.WriteFixtures(directory);

        // Beside each package the id of its GPU particle: without the pack in the game's shaders Core does not read the package's programs.
        void Write(string name, bool project)
        {
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(Compile(project, out var particle)));
            File.WriteAllText(Path.Combine(directory, name + ".node.txt"), particle.ToString("D"));
        }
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

    private static string Operators(string version = "1.0.0", string extra = "") => $$"""
        { "schemaVersion": 1, "id": "studio.nodes.fx", "version": "{{version}}", "operators": [
          { "id": "Step", "typePolicy": "FloatBroadcast", "lsl": "StudioStep", {{extra}} "inputs": [
            { "id": "edge0", "type": "Float" }, { "id": "edge1", "type": "Float" }, { "id": "value", "type": "Float" }] }] }
        """;

    private static void Pack(string folder, string shader, string pack)
    {
        var shaders = Directory.CreateDirectory(Path.Combine(folder, "fx", NodePackShader.Folder)).FullName;
        File.WriteAllText(Path.Combine(folder, "fx", NodePackFile.FileName), pack);
        File.WriteAllText(Path.Combine(shaders, "step.lsl"), shader);
    }

    private static SpawnableGroupPackage Compile(bool project) => Compile(project, out _);

    private static SpawnableGroupPackage Compile(bool project, out Guid particle)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var gpu = GpuParticleEditorService.Create(workspace);
        particle = gpu.Id;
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
