using System.Text.RegularExpressions;
using LiberaFx.Shaders;
using LiberaFx.Shaders.Backends;

namespace LiberaFx.Tests;

/// <summary>
/// #143: comments are skipped when intrinsics expand, GLSL material constants keep their array length,
/// float3x3 and bool vectors have a std430 size, the GLSL prelude covers every vector width, bindings
/// merge across passes and kernels, and backend imports pass the portable-source rules.
/// </summary>
internal static partial class ShaderSdkTests
{
    private const string DialectFixture = "Tests/Fixtures/ShaderSdk/Dialect/Dialect.shader.json";

    private static void Dialect(string root)
    {
        // ExpandCalls skips comments like MapCode: calls named in comments stay, comments inside arguments go.
        var expanded = PortableSource.ExpandCalls("// F(a)\nx=F(b); /* F(c) */ y=F(d, // note\n e);", "F",
            arguments => "[" + string.Join("|", arguments) + "]");
        Require(expanded == "// F(a)\nx=[b]; /* F(c) */ y=[d|e];", $"Calls in comments are not expanded: {expanded}");

        var module = ShaderModule.Load(Path.Combine(root, DialectFixture));
        var shaders = ShaderGenerator.Generate([module], BuiltInShaderBackends.CreateRegistry());
        string Of(string profile) => shaders.Single(item => item.Profile == profile).Output.Content;
        var compute = Of(ShaderProfiles.Compute);
        var material = Of(ShaderProfiles.Material);
        foreach (var text in new[] { compute, material })
            Require(text.Contains("// LIBERA_CONST(Missing) names no constant", StringComparison.Ordinal) &&
                text.Contains("/* LIBERA_LOAD(Values, 0u) in a block comment", StringComparison.Ordinal),
                "Intrinsics named in comments are left as written.");
        Require(compute.Contains("LiberaDialectShape(vec3(id) * pc.Scale)", StringComparison.Ordinal),
            "A comment inside an intrinsic's arguments is dropped.");

        // Materials: a constant array is a uniform array of the declared length.
        Require(material.Contains("uniform vec4 _Rows[3];", StringComparison.Ordinal) &&
            material.Contains("uniform mat3 _Basis;", StringComparison.Ordinal) &&
            material.Contains("uniform bvec3 _Flags;", StringComparison.Ordinal),
            "Godot materials declare constant arrays with their length.");

        // std430: vec4[3] 48 + mat3 48 (three vec4-padded columns) + bvec3 12 (align 16) + float 4 = 112 bytes.
        Require(GlslDialect.ConstantBlockSize(module) == 112 && compute.Contains("layout(push_constant,std430) uniform Parameters", StringComparison.Ordinal),
            $"float3x3 and bool3 constants have their std430 size: {GlslDialect.ConstantBlockSize(module)}.");
        int Size(params ShaderConstant[] constants) => GlslDialect.ConstantBlockSize(module with { Constants = [.. constants] });
        Require(Size(new ShaderConstant("A", "bool"), new ShaderConstant("B", "bool2"), new ShaderConstant("C", "bool4")) == 32 &&
            Size(new ShaderConstant("A", "float"), new ShaderConstant("M", "float3x3", 2)) == 112,
            "bool is 4 bytes, bool2 aligns to 8 and bool4 to 16; a float3x3 array has a 48-byte stride.");
        Require(Throws(() => Size(new ShaderConstant("A", "bool3", 2))), "Arrays of 12-byte types are still refused.");

        // The prelude: fmod for every float width, the bit casts for every width and source type.
        foreach (var signature in new[] { "vec2 fmod(vec2 a, vec2 b)", "vec3 fmod(vec3 a, vec3 b)", "uvec3 asuint(vec3 x)", "uvec2 asuint(ivec2 x)",
                     "ivec2 asint(vec2 x)", "ivec3 asint(uvec3 x)", "vec3 asfloat(uvec3 x)", "vec2 asfloat(ivec2 x)", "vec4 asfloat(vec4 x)" })
            Require(compute.Contains(signature, StringComparison.Ordinal) && material.Contains(signature, StringComparison.Ordinal),
                $"The GLSL prelude has {signature}.");

        // Two kernels: one binding list, every name once.
        var bindings = shaders.Single(item => item.Profile == ShaderProfiles.Compute).Output.Bindings;
        Require(bindings.Select(item => item.Name).SequenceEqual(["Values", "Rows", "Basis", "Flags", "Scale"]) &&
            bindings[0] == new ShaderBinding("Values", "_Values", 0) &&
            Regex.Matches(compute, @"inline constexpr auto kLbDialect(First|Second) =").Count == 2,
            "Bindings of several kernels merge into one list: " + string.Join(", ", bindings));
        var merged = new List<ShaderBinding> { new("A", "_A", 0) };
        ModuleAssembler.MergeBindings(module, merged, [new("A", "_A", 0), new("B", "_B", 1)], "kernel Second");
        Require(merged.Count == 2, "Equal bindings merge; new names are added.");
        Require(Throws(() => ModuleAssembler.MergeBindings(module, merged, [new("B", "_B", 2)], "pass Other")),
            "The same name bound differently by another pass or kernel is an error.");

        // Backend imports are portable source too.
        var directory = Path.Combine(Path.GetTempPath(), "liberafx-sdk-" + Guid.NewGuid().ToString("N"));
        try
        {
            var folder = Path.Combine(directory, "Module");
            Directory.CreateDirectory(folder);
            Directory.CreateDirectory(Path.Combine(directory, "Shared"));
            File.WriteAllText(Path.Combine(directory, "Shared", "Bad.lsl"), "float Bad(float x)\n{\n    [unroll] for (uint i = 0u; i < 2u; ++i) { x += 1.0; }\n    return x;\n}\n");
            File.WriteAllText(Path.Combine(folder, "Module.lsl"), "LIBERA_DECLARATIONS\nLIBERA_KERNELS\nvoid MainMain(uint3 id)\n{\n}\n");
            var declaration = Path.Combine(folder, "Module.shader.json");
            File.WriteAllText(declaration, """
{ "schemaVersion": 1, "id": "fixture", "prefix": "Fixture", "source": "Module.lsl",
  "kernels": [ { "name": "Main", "threads": [1, 1, 1] } ],
  "profiles": { "compute": { "backends": { "godot": { "imports": [ "../Shared/Bad.lsl" ] } },
    "outputs": { "godot": { "path": "x.h", "cppNamespace": "fixture" } } } } }
""");
            Require(Throws(() => ShaderModule.Load(declaration)), "A backend import that breaks the portable rules is refused.");
            File.WriteAllText(Path.Combine(directory, "Shared", "Bad.lsl"), "float Bad(float x)\n{\n    return x + 1.0;\n}\n");
            ShaderModule.Load(declaration);
        }
        finally
        {
            Directory.Delete(directory, recursive: true);
        }
    }
}
