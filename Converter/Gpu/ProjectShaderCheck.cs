using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;

namespace LiberaFx.Converter.Gpu;

/// <summary>A mistake in a project's shader function, in the author's own file.</summary>
/// <param name="Function">The function around the line; empty when the line is outside all of them.</param>
/// <param name="Message">What the compiler says, in English.</param>
public sealed record ProjectShaderProblem(string Pack, string File, int Line, string Function, string Message);

/// <summary>
/// #327: compiles the shader functions of the project's node packs before an engine sees them, which takes a tenth of a second. A small shader calls
/// every function, so that mistakes show that only appear when a function is really compiled; the interpreter around them is not compiled.
/// The compiler is DXC, which the user can get through the editor on Windows (ShaderCheckCompiler): elsewhere, or without it, nothing is checked. Godot's
/// compiler is another one and can still refuse a function that passes here.
/// </summary>
public static partial class ProjectShaderCheck
{
    /// <summary>Set to "off", nothing is checked: for the tests that need a function with a mistake in an engine.</summary>
    public const string Variable = "LIBERAFX_SHADER_CHECK";

    private static readonly Lock Gate = new();
    private static IntPtr _library;
    private static Create? _create;
    private static (string Text, ProjectShaderProblem? Problem) _last = ("", null);

    /// <summary>Whether this computer has the compiler.</summary>
    public static bool IsAvailable
    {
        get { lock (Gate) return Library() is not null; }
    }

    /// <summary>The first mistake in the functions of all packs together (they share one interpreter); null when there is none, or nothing can be checked.</summary>
    public static ProjectShaderProblem? Run(IReadOnlyList<ProjectShaderPack> packs)
    {
        if (packs.Count == 0 || Environment.GetEnvironmentVariable(Variable) == "off") return null;
        var text = Text(packs);
        lock (Gate)
        {
            if (Library() is not { } create) return null;
            if (_last.Text == text) return _last.Problem;
            var printed = Compile(create, text);
            var problem = printed is null ? null : Problem(packs, printed);
            _last = (text, problem);
            return problem;
        }
    }

    // The compiler can come and go while the editor runs.
    private static Create? Library()
    {
        if (_create is not null) return _create;
        if ((_library = ShaderCheckCompiler.Load()) == IntPtr.Zero) return null;
        if (NativeLibrary.TryGetExport(_library, "DxcCreateInstance", out var create)) return _create = Marshal.GetDelegateForFunctionPointer<Create>(create);
        NativeLibrary.Free(_library);
        return null;
    }

    /// <summary>Lets go of the library, so that its file can be replaced or deleted.</summary>
    internal static void Unload()
    {
        lock (Gate)
        {
            if (_create is null) return;
            _create = null;
            _last = ("", null);
            NativeLibrary.Free(_library);
        }
    }

    // A project's function may call LiberaMath* and nothing else of LIBERA FX (NodePackShader.Check).
    private static string Text(IReadOnlyList<ProjectShaderPack> packs)
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("LiberaMath.lsl")!;
        var text = new StringBuilder("#define LIBERA_LOOP [loop]\n#define LIBERA_UNROLL [unroll]\n").Append(new StreamReader(stream).ReadToEnd().Replace("\r\n", "\n"));
        foreach (var pack in packs)
            foreach (var file in pack.Pack.Shaders) text.Append($"\n#line 1 \"{pack.Pack.Id}/{file.Name}\"\n").Append(file.Text);
        text.Append("\n#line 1 \"check\"\nRWStructuredBuffer<float> values;\n[numthreads(1, 1, 1)] void Check(uint3 id : SV_DispatchThreadID)\n{\n    float r = 0.0;\n");
        foreach (var item in packs.SelectMany(pack => pack.Operators))
            text.Append($"    if (id.x == {item.Number}u) r = {item.Operator.Lsl}({string.Join(", ", Enumerable.Range(1, item.Operator.Descriptor.MaxInputs).Select(index => $"values[{index}]"))});\n");
        return text.Append("    values[0] = r;\n}\n").ToString();
    }

    [GeneratedRegex(@"^(?<pack>[\w.]+)/(?<file>[^:\r\n]+):(?<line>[0-9]+):[0-9]+: (?:fatal )?error: (?<message>[^\r\n]+)", RegexOptions.Multiline)] private static partial Regex Error();

    private static ProjectShaderProblem? Problem(IReadOnlyList<ProjectShaderPack> packs, string printed)
    {
        // Not in a file of the project: this check is wrong then, not the author. The engine's compiler decides.
        if (Error().Match(printed) is not { Success: true } match) return null;
        var line = int.Parse(match.Groups["line"].Value);
        var file = packs.Single(pack => pack.Pack.Id == match.Groups["pack"].Value).Pack.Shaders.Single(item => item.Name == match.Groups["file"].Value);
        return new(match.Groups["pack"].Value, file.Name, line, NodePackShader.FunctionAt(file.Text, line), match.Groups["message"].Value.TrimEnd('.', ' '));
    }

    // --- DXC (dxcapi.h). Its objects are COM objects; only four of their functions are needed. ---
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] private delegate int Create(in Guid type, in Guid contract, out IntPtr made);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] private delegate int CompileCall(IntPtr self, in Source source, IntPtr[] arguments, int count, IntPtr includes, in Guid contract, out IntPtr result);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] private delegate int StatusCall(IntPtr self, out int status);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] private delegate int BlobCall(IntPtr self, out IntPtr blob);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] private delegate IntPtr AddressCall(IntPtr self);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] private delegate nuint SizeCall(IntPtr self);
    [StructLayout(LayoutKind.Sequential)] private struct Source { public IntPtr Text; public nuint Size; public uint Encoding; }

    private static T Call<T>(IntPtr item, int slot) where T : Delegate =>
        Marshal.GetDelegateForFunctionPointer<T>(Marshal.ReadIntPtr(Marshal.ReadIntPtr(item), slot * IntPtr.Size));

    // What the compiler prints when it refuses the text; null when it compiles, or when the compiler itself does not work.
    private static string? Compile(Create create, string text)
    {
        if (create(new("73e22d93-e6ce-47f3-b5bf-f0664f39c1b0"), new("228b4687-5a6a-4730-900c-9702b2203f54"), out var compiler) < 0) return null;
        var bytes = Encoding.UTF8.GetBytes(text);
        var source = Marshal.AllocHGlobal(bytes.Length);
        // HLSL 2018, as the engines' own compilers take it: the newer language refuses a choice between two vectors.
        IntPtr[] arguments = [.. new[] { "-T", "cs_6_0", "-E", "Check", "-HV", "2018" }.Select(Marshal.StringToHGlobalUni)];
        IntPtr result = IntPtr.Zero, errors = IntPtr.Zero;
        try
        {
            Marshal.Copy(bytes, 0, source, bytes.Length);
            var called = Call<CompileCall>(compiler, 3)(compiler, new Source { Text = source, Size = (nuint)bytes.Length, Encoding = 65001 }, arguments, arguments.Length,
                IntPtr.Zero, new("58346cda-dde7-4497-9461-6f87af5e0659"), out result);
            if (called < 0 || Call<StatusCall>(result, 3)(result, out var status) < 0 || status >= 0) return null;
            if (Call<BlobCall>(result, 5)(result, out errors) < 0 || errors == IntPtr.Zero) return null;
            var printed = Call<AddressCall>(errors, 3)(errors);
            return printed == IntPtr.Zero ? null : Marshal.PtrToStringUTF8(printed, checked((int)Call<SizeCall>(errors, 4)(errors)));
        }
        finally
        {
            foreach (var item in new[] { errors, result, compiler })
                if (item != IntPtr.Zero) Marshal.Release(item);
            foreach (var argument in arguments) Marshal.FreeHGlobal(argument);
            Marshal.FreeHGlobal(source);
        }
    }
}
