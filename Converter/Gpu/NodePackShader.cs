using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace LiberaFx.Converter.Gpu;

/// <summary>A shader file of a pack, with LF line ends. <paramref name="Name"/> is relative to the pack's folder.</summary>
public sealed record NodePackShaderFile(string Name, string Path, string Text);

/// <summary>An operator of the project's interpreter, with the number its instructions have there.</summary>
public sealed record ProjectShaderOperator(uint Number, NodePackOperator Operator);
public sealed record ProjectShaderPack(NodePackFile Pack, IReadOnlyList<ProjectShaderOperator> Operators);

/// <summary>
/// #326, a trial (docs/design/shared-contracts.md 8.7): an operator whose <c>lsl</c> field names a function in the pack's <c>shaders</c>
/// folder. The function gets one float for each input and gives one float; it runs for each component of the value. It becomes one
/// instruction of the project's own interpreter. It is shader text only: nothing of it runs in the converter.
/// </summary>
public static partial class NodePackShader
{
    public const string Folder = "shaders";
    public const int MaximumInputs = 4;
    private const int MaximumBytes = 256 * 1024;

    // Functions the text declares, and what it may not name: the interpreter's own functions and data (its record layout changes
    // freely), intrinsics that read or write resources, and the preprocessor.
    [GeneratedRegex(@"^[ \t]*(?:float[234]?|u?int[234]?|bool[234]?|void|float[234]x[234])[ \t]+([A-Za-z_]\w*)[ \t]*\(([^)]*)\)\s*\{", RegexOptions.Multiline)]
    private static partial Regex Functions();
    [GeneratedRegex(@"\b(?:Libera(?!Math)\w*|LIBERA_(?!LOOP\b|UNROLL\b)\w*|_\w+|gl_\w+|(?:image|texture|texel|atomic|Interlocked|barrier|memoryBarrier|groupMemoryBarrier|RW|Buffer|StructuredBuffer|ByteAddressBuffer|Texture|Sampler)\w*)\b|#")]
    private static partial Regex Foreign();

    /// <summary>The start of the names of a project's shader functions: <c>my_studio</c> gives <c>MyStudio</c>.</summary>
    public static string Prefix(string pack) =>
        string.Concat(pack[..pack.IndexOf('.')].Split('_').Select(part => char.ToUpperInvariant(part[0]) + part[1..]));

    /// <summary>The functions a shader file declares.</summary>
    public static IEnumerable<string> FunctionNames(string text) => Functions().Matches(WithoutComments(text)).Select(match => match.Groups[1].Value);

    /// <summary>The function that holds a line of a shader file: the last one that starts there or before. Empty before the first.</summary>
    internal static string FunctionAt(string text, int line)
    {
        var code = WithoutComments(text);
        return Functions().Matches(code).LastOrDefault(match => code.AsSpan(0, match.Groups[1].Index).Count('\n') < line)?.Groups[1].Value ?? "";
    }

    internal static IReadOnlyList<NodePackShaderFile> Read(string packFile)
    {
        var folder = Path.Combine(Path.GetDirectoryName(packFile)!, Folder);
        if (!Directory.Exists(folder)) return [];
        return [.. Directory.EnumerateFiles(folder, "*.lsl").Order(StringComparer.Ordinal).Select(path =>
        {
            if (new FileInfo(path).Length > MaximumBytes) throw new InvalidDataException($"{path}: larger than {MaximumBytes / 1024} KB.");
            return new NodePackShaderFile($"{Folder}/{Path.GetFileName(path)}", path, File.ReadAllText(path).Replace("\r\n", "\n"));
        })];
    }

    /// <summary>Checks what can be seen without a shader compiler. Throws InvalidDataException with file and line.</summary>
    internal static void Check(string pack, string packFile, IReadOnlyList<NodePackOperator> operators, IReadOnlyList<NodePackShaderFile> files)
    {
        var prefix = Prefix(pack);
        var found = new Dictionary<string, (string Where, string Declaration, string[] Parameters)>(StringComparer.Ordinal);
        foreach (var file in files)
        {
            var code = WithoutComments(file.Text);
            string At(int index) => $"{file.Path}, line {code.AsSpan(0, index).Count('\n') + 1}";
            if (Foreign().Match(code) is { Success: true } foreign)
                throw new InvalidDataException($"{At(foreign.Index)}: '{foreign.Value}' cannot be used in a project's shader function. It gets numbers and gives a number; it reads no buffer, texture or particle.");
            foreach (Match function in Functions().Matches(code))
            {
                var name = function.Groups[1].Value;
                if (!name.StartsWith(prefix, StringComparison.Ordinal))
                    throw new InvalidDataException($"{At(function.Groups[1].Index)}: the name of function '{name}' must start with '{prefix}', the project's owner.");
                if (!found.TryAdd(name, (At(function.Groups[1].Index), function.Value.Split('(')[0].Trim(),
                        [.. function.Groups[2].Value.Split(',', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries)])))
                    throw new InvalidDataException($"{At(function.Groups[1].Index)}: function '{name}' is there twice.");
            }
        }
        foreach (var item in operators.Where(item => item.Lsl is not null))
        {
            var where = $"{packFile}, operator '{item.Id}'";
            if (item.Descriptor.Policy is not (TypePolicy.FloatUnary or TypePolicy.FloatBroadcast))
                throw new InvalidDataException($"{where}: \"lsl\" works with \"typePolicy\" FloatUnary and FloatBroadcast.");
            if (item.Descriptor.MinInputs != item.Descriptor.MaxInputs || item.Descriptor.MaxInputs > MaximumInputs || item.Descriptor.Inputs.Any(input => input.DefaultType != GpuType.Float))
                throw new InvalidDataException($"{where}: \"lsl\" needs 1 to {MaximumInputs} inputs, all Float and none optional.");
            if (!found.TryGetValue(item.Lsl!, out var function))
                throw new InvalidDataException($"{where}: no file in '{Folder}' has the function '{item.Lsl}'.");
            if (function.Declaration != $"float {item.Lsl}" || function.Parameters.Length != item.Descriptor.MaxInputs || !function.Parameters.All(part => Regex.IsMatch(part, @"^float\s+\w+$")))
                throw new InvalidDataException($"{function.Where}: expected \"float {item.Lsl}({string.Join(", ", item.Descriptor.Inputs.Select(input => "float " + input.Id))})\" for operator '{item.Id}'.");
        }
    }

    /// <summary>How an operator is called, as Core writes it too (LbGpuPayloadOperators.cpp): <c>Step FloatBroadcast edge:Float value:Float</c>.</summary>
    public static string Call(NodePackOperator item) =>
        $"{item.Id} {item.Descriptor.Policy} {string.Join(' ', item.Descriptor.Inputs.Select(input => $"{input.Id}:{input.DefaultType}"))}";

    /// <summary>
    /// The hash a package is compared with when it is loaded (docs/design/shared-contracts.md 8.8): FNV-1a over the calls of the operators
    /// one packet uses, by operator id. The functions are not in it: a changed one reaches every effect that uses it.
    /// </summary>
    public static string Table(IEnumerable<NodePackOperator> used) =>
        GpuOperatorNames.Fnv(string.Concat(used.OrderBy(item => item.Id, StringComparer.Ordinal).Select(item => Call(item) + "\n"))).ToString("x8");

    /// <summary>The hash of the pack's shader files. An engine tells with it that the functions are not the ones of the export, and plays.</summary>
    internal static string Source(IReadOnlyList<NodePackShaderFile> files) =>
        GpuHash.Of(string.Concat(files.Select(file => $"{file.Name} {GpuHash.Of(file.Text)}\n")))[..8].ToLowerInvariant();

    private static IEnumerable<NodePackOperator> Sorted(IReadOnlyList<NodePackOperator> operators) =>
        operators.Where(item => item.Lsl is not null).OrderBy(item => item.Id, StringComparer.Ordinal);

    /// <summary>The packs of the project's one interpreter, with their numbers from 1024 on: by pack id, then operator id.</summary>
    public static IReadOnlyList<ProjectShaderPack> Interpreter(IEnumerable<NodePackFile> packs)
    {
        var next = GpuBuiltInPack.Numbers;
        return [.. packs.Where(pack => pack.ShaderSource is not null).OrderBy(pack => pack.Id, StringComparer.Ordinal)
            .Select(pack => new ProjectShaderPack(pack, [.. Sorted(pack.Operators).Select(item => new ProjectShaderOperator(next++, item))]))];
    }

    // Same length, so that places stay.
    private static string WithoutComments(string text) =>
        Regex.Replace(text, @"//[^\n]*|/\*.*?\*/", match => Regex.Replace(match.Value, @"[^\n]", " "), RegexOptions.Singleline);
}
