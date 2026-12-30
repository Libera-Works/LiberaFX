using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.Shaders;
using LiberaFx.Shaders.Backends;

/// <summary>
/// "shaders --project" (#326 and #327, docs/design/shared-contracts.md 8.7): the project's own GPU particle interpreter, which is the
/// shipped one and the shader functions of the project's node packs. Godot reads one file; Unity a "Resources" folder with the compute
/// shader and the list of operators. The file for Unreal is for measuring its compiler only.
/// </summary>
internal static partial class ProjectShaderCommand
{
    public const string FileName = "libera-interpreter.lfxshaders";
    /// <summary>What Unity loads by name (LiberaFxProjectShaders.cs): the list of operators, and the shipped shader with "Project" in its name.</summary>
    public const string UnityList = "LiberaProjectShaders.bytes";
    // The lists of converters before #589, in JSON: no engine reads them any more.
    private static readonly string[] Old = ["libera-interpreter.json", "LiberaProjectInterpreter.json"];
    public static string UnityName(string shipped) => "LiberaProject" + Path.GetFileName(shipped)["Libera".Length..];
    /// <summary>The same shader for Direct3D 12, where Unity can use its fast compiler.</summary>
    public static string UnityDirect3D12Name(string shipped) => Path.GetFileNameWithoutExtension(UnityName(shipped)) + "D3D12.compute";
    // The simulation is the only place where an author can put such an operator. Four more modules have a copy of the interpreter
    // (GpuRenderGraph, GpuRenderGraphBatch, GpuTopologyCustom, GpuTopologyRender): they join when a Render Graph can have one, not
    // before, because Unity's compiler needs minutes for each.
    private const string Module = "GpuParticle";

    public static int Run(IReadOnlyList<string> args)
    {
        string? project = null, outdir = null, root = null;
        var engine = "godot";
        var nodes = new List<string>();
        for (var index = 0; index < args.Count; index++)
            switch (args[index])
            {
                case "--project" when index + 1 < args.Count: project = Path.GetFullPath(args[++index]); break;
                case "--nodes" when index + 1 < args.Count: nodes.Add(Path.GetFullPath(args[++index])); break;
                case "--outdir" when index + 1 < args.Count: outdir = Path.GetFullPath(args[++index]); break;
                case "--engine" when index + 1 < args.Count: engine = args[++index]; break;
                case "--root" when index + 1 < args.Count: root = Path.GetFullPath(args[++index]); break;
                default: Console.Error.WriteLine($"Unknown shaders --project option '{args[index]}'."); return 2;
            }
        if (project is null || outdir is null || nodes.Count == 0)
        {
            Console.Error.WriteLine("shaders --project needs --nodes <directory> and --outdir <directory>.");
            return 2;
        }
        if (!File.Exists(project)) throw new FileNotFoundException($"The project settings file {project} does not exist.");
        var settings = ProjectSettingsFile.Load(project);
        ProjectNodePacks.Use(nodes, settings.Owner, settings.NodePacksOff);
        // A pack that is refused would be missing from the shader without a word.
        if (ProjectNodePacks.Found.FirstOrDefault(item => item.Error is not null) is { } refused) throw new InvalidDataException(refused.Error);
        var packs = ProjectNodePacks.Interpreter();
        if (packs.Count == 0)
        {
            Console.WriteLine("No node pack of the project has a shader function; the shipped interpreter runs everything.");
            // Not deleted: the folder is the project's.
            string[] present = Directory.Exists(outdir) ? Directory.GetFiles(outdir) : [];
            foreach (var old in present.Order(StringComparer.Ordinal))
                if (Path.GetFileName(old) is var name && (name == FileName || name == UnityList || Old.Contains(name) || name.StartsWith("LiberaProject", StringComparison.Ordinal) && name.EndsWith(".compute", StringComparison.Ordinal)))
                    Console.WriteLine($"no longer needed, delete it: {old}");
            return 0;
        }
        // The converter has the sources beside it, of its own version; --root takes a checkout's.
        var folder = root is null ? Path.Combine(AppContext.BaseDirectory, "Shaders") : Path.Combine(root, ShaderCommand.ModulesFolder);
        var shipped = ShaderModule.Load(Path.Combine(folder, Module, Module + ".shader.json"));
        var files = new List<string>();
        var functions = Functions(packs, files);
        if (ProjectShaderCheck.Run(packs) is { } problem)
            throw new InvalidDataException($"Node pack '{problem.Pack}', {problem.File}, line {problem.Line}: {(problem.Function.Length > 0 ? $"the function '{problem.Function}'" : "the file")} does not compile: {problem.Message}{(problem.Message.EndsWith('?') ? "" : ".")} Nothing was written.");
        if (!ProjectShaderCheck.IsAvailable)
            Console.WriteLine("The functions were not checked: " + (ShaderCheckCompiler.IsSupported ? "this computer does not have the compiler for it. The editor gets it: Settings > Project > Node Packs."
                : "the compiler for it is for Windows (x64) only.") + " The engine reports a mistake when it compiles them.");
        Directory.CreateDirectory(outdir);
        if (engine == "godot") WriteGodot(outdir, shipped, functions, files, packs);
        else if (engine == "unity") WriteUnity(outdir, shipped, functions, files, packs);
        else
        {
            var output = BuiltInShaderBackends.CreateRegistry().Get(engine).Emit(Compose(shipped, functions), ShaderProfiles.Compute, ShaderEmitContext.Current);
            Write(outdir, Path.GetFileName(output.Path), output.Content);
        }
        foreach (var old in Old.Select(name => Path.Combine(outdir, name)).Where(File.Exists)) Console.WriteLine($"no longer needed, delete it: {old}");
        Console.WriteLine($"{packs.Sum(pack => pack.Operators.Count)} operator(s) of {packs.Count} node pack(s).");
        return 0;
    }

    // A file with the same text is left alone, so an engine imports only what changed: a compiler may need minutes for one shader.
    private static void Write(string outdir, string name, string text)
    {
        string path = Path.Combine(outdir, name), content = text.Replace("\r\n", "\n");
        if (File.Exists(path) && File.ReadAllText(path).Replace("\r\n", "\n") == content)
        {
            Console.WriteLine($"unchanged: {path}");
            return;
        }
        File.WriteAllText(path, content, new UTF8Encoding(false));
        Console.WriteLine($"wrote: {path}");
    }

    // The list as the block LFSH (Editor/Assets/Package/Blocks.json): a game reads no JSON (#589).
    private static void WriteList(string outdir, string name, object list)
    {
        var path = Path.Combine(outdir, name);
        var block = PackageBlock.Write(PackageBlocks.ShaderBlock, JsonSerializer.SerializeToUtf8Bytes(list));
        var same = File.Exists(path) && File.ReadAllBytes(path).AsSpan().SequenceEqual(block);
        if (!same) File.WriteAllBytes(path, block);
        Console.WriteLine($"{(same ? "unchanged" : "wrote")}: {path}");
    }

    // What Core needs to know of the packs (setProjectOperators), the same for every engine.
    private static object[] List(IReadOnlyList<ProjectShaderPack> packs) => [.. packs.Select(pack => new
    {
        id = pack.Pack.Id, version = pack.Pack.Version, source = pack.Pack.ShaderSource,
        operators = pack.Operators.Select(item => new
        {
            op = item.Number, id = item.Operator.Id, typePolicy = item.Operator.Descriptor.Policy.ToString(),
            inputs = item.Operator.Descriptor.Inputs.Select(input => new { id = input.Id, type = input.DefaultType.ToString() })
        })
    })];

    // One file: its text and its list are always of the same version.
    private static void WriteGodot(string outdir, ShaderModule shipped, string functions, IReadOnlyList<string> files, IReadOnlyList<ProjectShaderPack> packs)
    {
        var backend = new GodotShaderBackend();
        string Kernel(ShaderModule module) => backend.Kernel(module, module.Kernels.Single(kernel => kernel.Name == "Simulate")).Text.Replace("\r\n", "\n");
        WriteList(outdir, FileName, new
        {
            // The plugin's own text, as it is compiled into it: another plugin has other bindings or another packet layout.
            shipped = Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes("\n" + Kernel(shipped)))),
            files,
            packs = List(packs),
            simulate = Encoding.UTF8.GetBytes(Lines(Kernel(Compose(shipped, functions)), index => index.ToString(), "0"))
        });
    }

    // Unity imports a compute shader as an asset of its own, so the list is a file beside it. "table" is the hash of the list, and the
    // shader has a kernel of that name: files of two different runs (a half copied folder, a merge) are found when they are loaded.
    private static void WriteUnity(string outdir, ShaderModule shipped, string functions, IReadOnlyList<string> files, IReadOnlyList<ProjectShaderPack> packs)
    {
        if (Path.GetFileName(outdir) != "Resources") throw new InvalidDataException($"{outdir}: Unity loads the files by name, so --outdir must be a folder named Resources under the project's Assets.");
        var backend = new UnityShaderBackend();
        string Emit(ShaderModule module) => backend.Emit(module, ShaderProfiles.Compute, ShaderEmitContext.Current).Content;
        var fingerprint = ShaderGenerator.TextHash(Emit(shipped)); // as LiberaGpuParticle.hash.txt in the Unity package
        var list = List(packs);
        // Without the packs' versions: a new number alone must not start the shader compiler.
        var table = ShaderGenerator.TextHash(fingerprint + string.Concat(packs.Select(pack => $"{pack.Pack.Id} {pack.Pack.ShaderSource}\n" +
            string.Concat(pack.Operators.Select(item => $"{item.Number} {NodePackShader.Call(item.Operator)}\n")))))[..8];
        var output = backend.OutputPath(shipped, ShaderProfiles.Compute);
        var text = $"#pragma kernel LiberaTable_{table}\n" + Emit(Compose(shipped, functions)).Replace("\r\n", "\n") +
            $"\n[numthreads(1, 1, 1)] void LiberaTable_{table}() {{}}\n";
        // The second file is the same text for the DXC compiler: seconds instead of minutes (user, 2026-12-23). It is a file of its own because Unity
        // cannot limit the pragma to Direct3D 12, and on Direct3D 11 such a shader does nothing without an error.
        foreach (var (file, compiler) in new[] { (UnityName(output), ""), (UnityDirect3D12Name(output), UnityShaderBackend.UseDxc) })
            Write(outdir, file, Lines(compiler + text, index => $"\"{files[index - 1]}\"", $"\"{file}\""));
        WriteList(outdir, UnityList, new { shipped = fingerprint, table, packs = list });
    }

    // The shipped source has no place for this, so that the shipped shaders do not change; both places must be found once.
    private const string Before = "bool LiberaGpuPureOperation(uint op,", After = "    else return false;\n    return true;\n}\n";

    // The project's functions and the one that calls them by number. files: where each came from, for messages.
    private static string Functions(IReadOnlyList<ProjectShaderPack> packs, List<string> files)
    {
        var functions = new StringBuilder("\n// The project's node packs (#326).\n");
        var names = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var pack in packs)
            foreach (var file in pack.Pack.Shaders)
            {
                var errors = PortableSource.Check(file.Text, file.Path);
                if (errors.Count > 0) throw new InvalidDataException("portable source rules:\n" + string.Join("\n", errors));
                foreach (var name in NodePackShader.FunctionNames(file.Text))
                    if (!names.TryAdd(name, file.Path)) throw new InvalidDataException($"{file.Path}: function '{name}' is in {names[name]} too. All packs of a project share one interpreter.");
                files.Add($"{pack.Pack.Id}/{file.Name}");
                functions.Append($"// LIBERA_PROJECT_FILE {files.Count}\n").Append(file.Text.TrimEnd('\n')).Append("\n// LIBERA_PROJECT_FILE 0\n");
            }
        functions.Append("float LiberaGpuProjectScalar(uint op, float a, float b, float c, float d)\n{\n");
        foreach (var item in packs.SelectMany(pack => pack.Operators))
            functions.Append($"    if (op == {item.Number}u) return {item.Operator.Lsl}({string.Join(", ", new[] { "a", "b", "c", "d" }.Take(item.Operator.Descriptor.MaxInputs))});\n");
        return functions.Append("    return 0.0;\n}\n\n").ToString();
    }

    private static ShaderModule Compose(ShaderModule shipped, string functions)
    {
        const string branch = """
                else if (op >= 1024u)
                {
                    float4 x = LiberaGpuFloatInput(a, first.z, type);
                    float4 y = LiberaGpuFloatInput(b, first.w, type);
                    float4 z = LiberaGpuFloatInput(c, second.x, type);
                    float4 w = LiberaGpuFloatInput(d, second.y, type);
                    float4 r = float4(0.0, 0.0, 0.0, 0.0);
                    LIBERA_LOOP for (uint lane = 0u; lane < LiberaGpuLanes(type); ++lane)
                        r = LiberaGpuWithLane(r, lane, LiberaGpuFiniteOrZero(LiberaGpuProjectScalar(op, LiberaGpuLane(x, lane),
                            LiberaGpuLane(y, lane), LiberaGpuLane(z, lane), LiberaGpuLane(w, lane))));
                    result = asuint(r);
                }

            """;
        var source = shipped.SourceText;
        int before = source.IndexOf(Before, StringComparison.Ordinal), after = source.IndexOf(After, Math.Max(before, 0), StringComparison.Ordinal);
        if (before < 0 || after < 0 || source.LastIndexOf(Before, StringComparison.Ordinal) != before)
            throw new InvalidDataException("The interpreter's source has changed: the place for a project's operators is not found.");
        source = source[..before] + functions + source[before..after] + branch.Replace("\r\n", "\n") + source[after..];
        return shipped with { SourceText = source };
    }

    // Each project file keeps its own line numbers in the compiler's messages. GLSL has numbers for files ("ERROR: 2:14: ..." is line 14
    // of files[1]), HLSL has names.
    private static string Lines(string text, Func<int, string> file, string own)
    {
        var lines = text.Split('\n');
        for (var index = 0; index < lines.Length; index++)
            if (Marker().Match(lines[index]) is { Success: true } marker)
                lines[index] = marker.Groups[1].Value == "0" ? $"#line {index + 2} {own}" : $"#line 1 {file(int.Parse(marker.Groups[1].Value))}";
        return string.Join('\n', lines);
    }

    [GeneratedRegex("^// LIBERA_PROJECT_FILE ([0-9]+)$")] private static partial Regex Marker();
}
