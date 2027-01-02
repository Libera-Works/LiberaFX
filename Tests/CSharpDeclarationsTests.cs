using System.Reflection;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using LiberaFx.Services.Native;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #607 (docs/design/generated-csharp.md): the generated C# files against what the C++ compiler has checked, the sizes, offsets and
// function types of Core/tests/Interop/CSharpDeclarationsTests.generated.cpp, and against the functions that liberafx_native really has (the editors' liberafx_live_preview is not built here).
internal static class CSharpDeclarationsTests
{
    private const BindingFlags Fields = BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public;
    private static readonly Type Owner = typeof(LiberaNative);

    public static void Run()
    {
        RenderParticlesAreTyped();
        var text = File.ReadAllText(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Core", "tests", "Interop", "CSharpDeclarationsTests.generated.cpp"));
        var records = Records(text);
        foreach (var (type, name, member, expected) in records)
        {
            var real = member is null ? Marshal.SizeOf(type) : Marshal.OffsetOf(type, Member(type, member)).ToInt32();
            Require(real == expected, $"{type.Name} is not {name}: {(member is null ? "its size" : member)} is {real} in C#, {expected} in C");
        }
        var functions = Regex.Matches(text, @"^FUNCTION\((\w+), (.*)\);\r?$", RegexOptions.Multiline);
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        foreach (Match match in functions)
        {
            var name = match.Groups[1].Value;
            var types = match.Groups[2].Value.Split(", "); // the result first
            var owner = name.StartsWith("libera_live_preview_", StringComparison.Ordinal) ? typeof(LiberaLivePreviewNative) : Owner;
            var method = owner.GetMethod(name, BindingFlags.Static | BindingFlags.NonPublic);
            Require(method is not null, $"{name} is not in {owner.Name}");
            var parameters = method!.GetParameters();
            Require(parameters.Length == types.Length - 1, $"{name}: {parameters.Length} parameters, not {types.Length - 1}");
            Require(Kind(method.ReturnType) == Kind(types[0]), $"{name}: returns {method.ReturnType}, not {types[0]}");
            for (var index = 0; index < parameters.Length; ++index)
                Require(Kind(parameters[index].ParameterType) == Kind(types[index + 1]),
                    $"{name}: {parameters[index].Name} is {parameters[index].ParameterType}, not {types[index + 1]}");
            Require(owner != Owner || NativeLibrary.TryGetExport(library, name, out _), $"the library has no {name}");
        }
        Require(records.Count > 1000 && functions.Count > 700, $"only {records.Count} numbers and {functions.Count} functions were read");
        Require(LiberaNative.libera_abi_version() > 0, "the library answers");
        Console.WriteLine($"PASS C# declarations: {records.Count} sizes and offsets, {functions.Count} functions.");
    }

    /// <summary>Who hands Core a particle hands it the generated record, so that no test writes its size: one of 160 bytes went on for months after the record had grown to 192, and Core read behind it.</summary>
    private static unsafe void RenderParticlesAreTyped()
    {
        Require(CoreLibrary.RenderParticleDoubles * sizeof(double) == sizeof(NativeRenderParticle), $"CoreLibrary.RenderParticleDoubles is not the {sizeof(NativeRenderParticle)} bytes of a LiberaRenderParticle");
        static bool Typed(MethodInfo method) => method.GetParameters().Any(parameter => parameter.ParameterType == typeof(NativeRenderParticle[]) || parameter.ParameterType == typeof(NativeRenderParticle*));
        var names = Owner.GetMethods(BindingFlags.Static | BindingFlags.NonPublic).Where(Typed).Select(method => method.Name).ToHashSet();
        Require(names.Count >= 3, $"only {names.Count} functions take a particle");
        var types = typeof(CSharpDeclarationsTests).Assembly.GetTypes();
        foreach (var method in types.Where(type => type != Owner).SelectMany(type => type.GetMethods(BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly)))
            if (method.GetCustomAttribute<DllImportAttribute>() is { } import && names.Contains(import.EntryPoint ?? method.Name))
                Require(Typed(method), $"{method.DeclaringType!.Name}.{method.Name} takes a particle that is no {nameof(NativeRenderParticle)}[]");
        var used = 0;
        foreach (var path in Directory.EnumerateFiles(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests"), "*.cs"))
            foreach (Match match in Regex.Matches(File.ReadAllText(path), @"(?:<([\w.]+)>\s*\(\s*)?""(libera_\w+)"""))
            {
                if (!names.Contains(match.Groups[2].Value)) continue;
                var name = match.Groups[1].Value.Split('.')[^1];
                var found = types.Where(type => type.Name == name && type.IsSubclassOf(typeof(Delegate))).ToArray();
                Require(found.Length > 0 && found.All(type => Typed(type.GetMethod("Invoke")!)),
                    $"{Path.GetFileName(path)} calls {match.Groups[2].Value} with a particle that is no {nameof(NativeRenderParticle)}[]: take {nameof(GraphEvaluate)} and {nameof(RenderParticles)}");
                used++;
            }
        Require(used > 10, $"only {used} calls with a particle were found");
    }

    private static List<(Type Type, string Name, string? Member, int Expected)> Records(string text)
    {
        var records = new List<(Type, string, string?, int)>();
        foreach (Match match in Regex.Matches(text, @"^static_assert\((sizeof|offsetof)\((\w+)(?:, (\w+))?\) == (?:\(sizeof\(void\*\) == 8 \? )?(\d+)", RegexOptions.Multiline))
        {
            var name = match.Groups[2].Value;
            var type = Owner.Assembly.GetType("LiberaFx.Native" + name["Libera".Length..]);
            Require(type is not null, $"{name} is not in C#");
            records.Add((type!, name, match.Groups[1].Value == "sizeof" ? null : match.Groups[3].Value, int.Parse(match.Groups[4].Value)));
        }
        return records;
    }

    // An array of records is name0, name1, ... in C#.
    private static string Member(Type type, string name) => type.GetField(name, Fields) is null ? name + "0" : name;

    private static string Kind(Type type) =>
        type == typeof(void) ? "void" : type.IsByRef || type.IsPointer || type == typeof(IntPtr) ? "pointer" :
        type is { IsValueType: true, IsPrimitive: false, IsEnum: false } ? type.Name : // a record by value; its size is checked above
        type == typeof(float) || type == typeof(double) ? "float" + Marshal.SizeOf(type) :
        "whole" + Marshal.SizeOf(type.IsEnum ? Enum.GetUnderlyingType(type) : type);

    private static string Kind(string c) =>
        c == "void" ? "void" : c.Contains('*') ? "pointer" : c switch
        {
            "float" => "float4", "double" => "float8", "uint8_t" => "whole1", "uint16_t" => "whole2",
            "uint32_t" or "int32_t" or "LiberaResult" or "LiberaBinding" => "whole4", "uint64_t" => "whole8",
            _ => Owner.Assembly.GetType("LiberaFx.Native" + c["Libera".Length..]) is { } type ?
                    type.IsEnum ? "whole4" : type.IsValueType ? type.Name : "pointer" : // the class is a callback's delegate
                Regex.IsMatch(PointerHandles, $@"\b{c}\b") ? "pointer" : "whole8" // the other handles are uint64_t
        };

    // typedef struct X* XHandle, and the callbacks.
    private static readonly string PointerHandles = string.Join(' ', Directory
        .EnumerateFiles(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Core", "include", "liberafx"), "*.h", SearchOption.AllDirectories)
        .SelectMany(path => Regex.Matches(File.ReadAllText(path), @"typedef struct \w+\* (\w+);|typedef \w+ ?\(LIBERA_INTEROP_CALL ?\* ?(\w+)\)")
            .Select(match => match.Groups[1].Value + match.Groups[2].Value)));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("C# declarations: " + message);
    }
}
