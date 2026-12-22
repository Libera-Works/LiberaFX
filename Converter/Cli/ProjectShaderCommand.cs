using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.Shaders;
using LiberaFx.Shaders.Backends;

/// <summary>
/// "shaders --project" (#326, a trial: docs/design/shared-contracts.md 8.7): the project's own GPU particle interpreter, which is the
/// shipped one and the shader functions of the project's node packs. Godot reads the folder it writes; the files for Unity and
/// Unreal are for measuring their compilers only.
/// </summary>
internal static partial class ProjectShaderCommand
{
    public const string FileName = "libera-interpreter.json";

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
            return 0;
        }
        root ??= ShaderCommand.FindRepositoryRoot(Environment.CurrentDirectory) ?? throw new DirectoryNotFoundException("Run inside the LiberaFX repository or pass --root.");
        var shipped = ShaderModule.LoadAll(Path.Combine(root, ShaderCommand.ModulesFolder)).Single(module => module.Id == "gpu-particle");
        var (own, files) = Compose(shipped, packs);
        Directory.CreateDirectory(outdir);
        void Write(string name, string text)
        {
            File.WriteAllText(Path.Combine(outdir, name), text, new UTF8Encoding(false));
            Console.WriteLine($"wrote: {Path.Combine(outdir, name)}");
        }
        if (engine == "godot")
        {
            var backend = new GodotShaderBackend();
            string Kernel(ShaderModule module) => backend.Kernel(module, module.Kernels.Single(kernel => kernel.Name == "Simulate")).Text.Replace("\r\n", "\n");
            // One file: its text and its table are always of the same version.
            Write(FileName, JsonSerializer.Serialize(new
            {
                schemaVersion = 1,
                // The plugin's own text, as it is compiled into it: another plugin has other bindings or another packet layout.
                shipped = Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes("\n" + Kernel(shipped)))),
                files,
                packs = packs.Select(pack => new
                {
                    id = pack.Pack.Id, version = pack.Pack.Version, source = pack.Pack.ShaderSource,
                    operators = pack.Operators.Select(item => new
                    {
                        op = item.Number, id = item.Operator.Id, typePolicy = item.Operator.Descriptor.Policy.ToString(),
                        inputs = item.Operator.Descriptor.Inputs.Select(input => new { id = input.Id, type = input.DefaultType.ToString() })
                    })
                }),
                simulate = Lines(Kernel(own))
            }, new JsonSerializerOptions { WriteIndented = true }).Replace("\r\n", "\n") + "\n");
        }
        else
        {
            var output = BuiltInShaderBackends.CreateRegistry().Get(engine).Emit(own, ShaderProfiles.Compute, ShaderEmitContext.Current);
            Write(Path.GetFileName(output.Path), output.Content.Replace("\r\n", "\n"));
        }
        Console.WriteLine($"{packs.Sum(pack => pack.Operators.Count)} operator(s) of {packs.Count} node pack(s).");
        return 0;
    }

    // The shipped source has no place for this, so that the shipped shaders do not change; both places must be found once.
    private const string Before = "bool LiberaGpuPureOperation(uint op,", After = "    else return false;\n    return true;\n}\n";

    private static (ShaderModule Module, IReadOnlyList<string> Files) Compose(ShaderModule shipped, IReadOnlyList<ProjectShaderPack> packs)
    {
        var files = new List<string>();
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
        functions.Append("    return 0.0;\n}\n\n");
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
        return (shipped with { SourceText = source }, files);
    }

    // Each project file keeps its own line numbers in the compiler's messages ("ERROR: 2:14: ..." is line 14 of files[1]).
    private static string Lines(string text)
    {
        var lines = text.Split('\n');
        for (var index = 0; index < lines.Length; index++)
            if (Marker().Match(lines[index]) is { Success: true } marker)
                lines[index] = marker.Groups[1].Value == "0" ? $"#line {index + 2} 0" : $"#line 1 {marker.Groups[1].Value}";
        return string.Join('\n', lines);
    }

    [GeneratedRegex("^// LIBERA_PROJECT_FILE ([0-9]+)$")] private static partial Regex Marker();
}
