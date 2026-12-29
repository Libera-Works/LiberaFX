using System.Text;
using System.Text.RegularExpressions;

namespace LiberaFx.Shaders;

/// <summary>
/// The portable shader language (.lsl): HLSL spelling limited to what GLSL and
/// the Godot shading language can express, plus LIBERA_* intrinsics that
/// backends expand. Helpers here work on tokens, never inside comments.
/// </summary>
public static partial class PortableSource
{
    public const string Load = "LIBERA_LOAD";               // LIBERA_LOAD(Resource, index)
    public const string Store = "LIBERA_STORE";             // LIBERA_STORE(Resource, coord, value)
    public const string LoadRow = "LIBERA_LOAD_ROW";        // LIBERA_LOAD_ROW(Resource of rows, index, row): one row of an element, a uint4
    public const string StoreRow = "LIBERA_STORE_ROW";      // LIBERA_STORE_ROW(Resource of rows, index, row, value)
    public const string Layout = "LIBERA_LAYOUT";           // LIBERA_LAYOUT(Resource of rows): its layout word
    public const string SampleLevel = "LIBERA_SAMPLE_LEVEL"; // LIBERA_SAMPLE_LEVEL(Resource, uv, lod)
    public const string Const = "LIBERA_CONST";             // LIBERA_CONST(Constant)
    public const string Splat4 = "LIBERA_SPLAT4";           // LIBERA_SPLAT4(scalar) -> float4
    public const string Transform = "LIBERA_TRANSFORM";     // LIBERA_TRANSFORM(MatrixConstant, float4 v): the matrix applied to column vector v
    public const string Count = "LIBERA_COUNT";             // LIBERA_COUNT(BufferResource) -> uint element count
    public const string AtomicAdd = "LIBERA_ATOMIC_ADD";    // LIBERA_ATOMIC_ADD(RwBuffer of uint, index, value) -> the value before the add
    public const string AtomicCompareExchange = "LIBERA_ATOMIC_COMPARE_EXCHANGE"; // (RwBuffer of uint, index, compare, value) -> the value before; stores value only if it was compare
    public const string AtomicOr = "LIBERA_ATOMIC_OR";      // LIBERA_ATOMIC_OR(RwBuffer of uint, index, value) -> the value before the or
    public const string AtomicMin = "LIBERA_ATOMIC_MIN";    // LIBERA_ATOMIC_MIN(RwBuffer of uint, index, value) -> the value before; unsigned min
    public const string AtomicMax = "LIBERA_ATOMIC_MAX";    // LIBERA_ATOMIC_MAX(RwBuffer of uint, index, value) -> the value before; unsigned max
    public const string Discard = "LIBERA_DISCARD";         // LIBERA_DISCARD; in pixel code
    public const string Each = "LIBERA_EACH";               // LIBERA_EACH(Name_#){text}: the text once for each of a repeated resource, '#' is its number
    public const string Insert = "LIBERA_INSERT";           // LIBERA_INSERT(name) on its own line
    public const string Declarations = "LIBERA_DECLARATIONS"; // resource declarations go here (default: top)
    public const string Kernels = "LIBERA_KERNELS";         // the rest of the file is compute-only (kernel *Main functions)
    public const string ContextParams = "LIBERA_CONTEXT_PARAMS";
    public const string ContextArgs = "LIBERA_CONTEXT_ARGS";
    public const string Unroll = "LIBERA_UNROLL";
    public const string Loop = "LIBERA_LOOP";

    private static readonly (Regex Pattern, string Message)[] Rules =
    [
        (new(@"\[\s*(unroll|loop)\s*\]"), "write LIBERA_UNROLL / LIBERA_LOOP instead of [unroll] / [loop]"),
        (new(@"\.\s*(SampleLevel|Sample|Load|GetDimensions)\s*\("), "read textures with LIBERA_SAMPLE_LEVEL / LIBERA_LOAD"),
        (new(@"\bmul\s*\("), "mul() is not portable yet (matrix conventions differ)"),
        (new(@"\bstatic\s+const\b[^;=]*\["), "static const arrays are not portable"),
        (new(@"\b(SV_\w+)\b"), "system values belong to the backend's entry point"),
        (new(@"#\s*pragma\b"), "pragmas belong to the backend"),
        (new(@"\b(any|all)\s*\([^()]*(<|>|==|!=)"), "vector comparisons differ between HLSL and GLSL; compare components"),
        (new(@"\bcase\s+-?\d+\s*:"), "case labels need a u suffix (Godot does not convert int to uint)"),
        (new(@"\bclip\s*\(|\bdiscard\b"), "write LIBERA_DISCARD instead of clip() / discard"),
        (new(@"\bgl_\w+"), "GLSL built-ins belong to the backend's entry point"),
        (new(@"\b(input|output|sample|filter|common|partition|active|half|fixed|superp|union|enum|typedef|template|this|goto|inline|noinline|public|extern|external|interface|long|short|unsigned|cast|sizeof|namespace|using|precise|smooth|flat|varying|attribute|coherent|volatile|restrict|resource|buffer|shared|subroutine|patch|centroid|noperspective|invariant|lowp|mediump|highp|precision|uniform|layout|instance|global|hint_\w+|source_color|render_mode|shader_type)\b"),
            "reserved word in GLSL or the Godot shading language"),
        (new(@"\b(point|line|lineadj|triangle|triangleadj|vector|matrix|string|technique|pass|register|packoffset|groupshared|snorm|unorm|nointerpolation|linear)\b"),
            "reserved word in HLSL"),
    ];

    /// <summary>Portable-language violations, one message per line.</summary>
    public static IReadOnlyList<string> Check(string source, string file = "source")
    {
        var errors = new List<string>();
        var lines = StripComments(source).Split('\n');
        var inStruct = false;
        for (var index = 0; index < lines.Length; index++)
        {
            var line = lines[index];
            foreach (var (pattern, message) in Rules)
                if (pattern.IsMatch(line)) errors.Add($"{file}:{index + 1}: {message}: {line.Trim()}");
            if (StructStart().IsMatch(line)) inStruct = true;
            // Godot's shading language allows one member per declaration.
            if (inStruct && line.Split(';', '{').Any(segment => StructMembers().IsMatch(segment)))
                errors.Add($"{file}:{index + 1}: declare one struct member per statement: {line.Trim()}");
            if (line.Contains("};", StringComparison.Ordinal)) inStruct = false;
        }
        return errors;
    }

    [GeneratedRegex(@"\bstruct\s+\w+")] private static partial Regex StructStart();
    [GeneratedRegex(@"^\s*\w+\s+\w+\s*,\s*\w+")] private static partial Regex StructMembers();

    public static string StripComments(string source)
    {
        var builder = new StringBuilder(source.Length);
        for (var i = 0; i < source.Length; i++)
        {
            if (source[i] == '/' && i + 1 < source.Length && source[i + 1] == '/')
            {
                while (i < source.Length && source[i] != '\n') i++;
                if (i < source.Length) builder.Append('\n');
            }
            else if (source[i] == '/' && i + 1 < source.Length && source[i + 1] == '*')
            {
                i += 2;
                while (i + 1 < source.Length && !(source[i] == '*' && source[i + 1] == '/')) { if (source[i] == '\n') builder.Append('\n'); i++; }
                i++;
            }
            else builder.Append(source[i]);
        }
        return builder.ToString();
    }

    /// <summary>Replaces whole identifiers (outside comments) using the map.</summary>
    public static string ReplaceIdentifiers(string source, IReadOnlyDictionary<string, string> map) =>
        MapCode(source, code => Identifier().Replace(code, match => map.TryGetValue(match.Value, out var value) ? value : match.Value));

    [GeneratedRegex(@"\b[A-Za-z_]\w*\b")] private static partial Regex Identifier();

    /// <summary>
    /// Expands every call NAME(args...) with balanced parentheses (nested calls
    /// are expanded first). The expander receives the trimmed arguments.
    /// Like <see cref="MapCode"/>, comments are skipped: a call named in a comment
    /// stays as written, and a comment inside a call's arguments is dropped.
    /// </summary>
    public static string ExpandCalls(string source, string name, Func<IReadOnlyList<string>, string> expand)
    {
        var pattern = new Regex(@"\b" + Regex.Escape(name) + @"\s*\(");
        for (var guard = 0; guard < 100000; guard++)
        {
            // Same offsets as source, with every comment blanked out.
            var code = BlankComments(source);
            var match = pattern.Match(code);
            if (!match.Success) return source;
            var open = match.Index + match.Length - 1;
            var depth = 0;
            var arguments = new List<string>();
            var start = open + 1;
            var close = -1;
            for (var i = open; i < code.Length; i++)
            {
                if (code[i] == '(') depth++;
                else if (code[i] == ')' && --depth == 0) { close = i; break; }
                else if (code[i] == ',' && depth == 1) { arguments.Add(code[start..i].Trim()); start = i + 1; }
            }
            if (close < 0) throw new InvalidDataException($"Unbalanced {name}( call.");
            var last = code[start..close].Trim();
            if (last.Length != 0 || arguments.Count != 0) arguments.Add(last);
            for (var a = 0; a < arguments.Count; a++)
                if (pattern.IsMatch(arguments[a])) arguments[a] = ExpandCalls(arguments[a], name, expand);
            source = source[..match.Index] + expand(arguments) + source[(close + 1)..];
        }
        throw new InvalidDataException($"Too many {name}( calls.");
    }

    /// <summary>The source with each comment character replaced by a space (newlines kept), so offsets still match.</summary>
    public static string BlankComments(string source)
    {
        var chars = source.ToCharArray();
        for (var i = 0; i + 1 < chars.Length; i++)
        {
            if (chars[i] != '/' || (chars[i + 1] != '/' && chars[i + 1] != '*')) continue;
            var block = chars[i + 1] == '*';
            var end = block ? source.IndexOf("*/", i + 2, StringComparison.Ordinal) : source.IndexOf('\n', i);
            end = end < 0 ? chars.Length : block ? end + 2 : end;
            for (var c = i; c < end; c++)
                if (chars[c] != '\n') chars[c] = ' ';
            i = end - 1;
        }
        return new string(chars);
    }

    /// <summary>Applies a transform to code while leaving comments untouched.</summary>
    public static string MapCode(string source, Func<string, string> transform)
    {
        var builder = new StringBuilder(source.Length);
        var code = new StringBuilder();
        void Flush() { if (code.Length != 0) { builder.Append(transform(code.ToString())); code.Clear(); } }
        for (var i = 0; i < source.Length; i++)
        {
            if (source[i] == '/' && i + 1 < source.Length && (source[i + 1] == '/' || source[i + 1] == '*'))
            {
                Flush();
                var block = source[i + 1] == '*';
                var end = block ? source.IndexOf("*/", i + 2, StringComparison.Ordinal) : source.IndexOf('\n', i);
                end = end < 0 ? source.Length : block ? end + 2 : end;
                builder.Append(source, i, end - i);
                i = end - 1;
            }
            else code.Append(source[i]);
        }
        Flush();
        return builder.ToString();
    }

    public static string Format(string template, IReadOnlyList<string> arguments)
    {
        var result = template;
        for (var i = 0; i < arguments.Count; i++) result = result.Replace("{" + i + "}", arguments[i], StringComparison.Ordinal);
        return result;
    }
}
