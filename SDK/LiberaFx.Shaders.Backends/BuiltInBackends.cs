using System.Text;

namespace LiberaFx.Shaders.Backends;

/// <summary>The backends LiberaFX ships with. They implement the public SDK contract like any plugin.</summary>
public static class BuiltInShaderBackends
{
    public static IReadOnlyList<IShaderBackend> All { get; } = [new UnrealShaderBackend(), new UnityShaderBackend(), new GodotShaderBackend()];
    public static ShaderBackendRegistry CreateRegistry() => new(All);
}

public abstract class BuiltInShaderBackend : IShaderBackend
{
    public abstract string Id { get; }
    public abstract string Name { get; }
    public int ApiVersion => ShaderSdk.ApiVersion;
    public IReadOnlySet<string> Profiles { get; } = new HashSet<string> { ShaderProfiles.Compute, ShaderProfiles.Material, ShaderProfiles.Raster };
    public abstract string PluginRoot { get; }
    public virtual string ManifestPath => ShaderSdk.ManifestFileName;
    public virtual string? FingerprintPath(ShaderOutput output) => null;
    public abstract ShaderOutput Emit(ShaderModule module, string profile, ShaderEmitContext context);

    /// <summary>Where the shipped output of a module goes, relative to <see cref="PluginRoot"/>.</summary>
    public string OutputPath(ShaderModule module, string profile) => OutputOf(module, profile, Id).Path;

    protected static ShaderProfileOutput OutputOf(ShaderModule module, string profile, string backend) =>
        module.Profiles[profile].Outputs.GetValueOrDefault(backend)
        ?? throw new InvalidDataException($"Shader module '{module.Id}' has no {backend} output for '{profile}'.");
}

/// <summary>Unreal: .usf / .ush. UE's constant-buffer parser wants names that start with a letter, so names take the module prefix.</summary>
public sealed class UnrealShaderBackend : BuiltInShaderBackend
{
    public override string Id => "unreal";
    public override string Name => "Unreal Engine (USF)";
    public override string PluginRoot => "Plugins/Unreal/LiberaRuntimeForUnreal";

    public override ShaderOutput Emit(ShaderModule module, string profile, ShaderEmitContext context)
    {
        var output = OutputOf(module, profile, Id);
        var assembled = ModuleAssembler.Assemble(module, profile, Id, new HlslDialect((m, name) => m.Prefix + name, rowVectors: true));
        var text = new StringBuilder().Append(context.Banner(module)).Append('\n');
        text.Append(ModuleAssembler.GuardStart(output.Guard));
        if (profile is ShaderProfiles.Compute or ShaderProfiles.Raster) text.Append("#include \"/Engine/Public/Platform.ush\"\n");
        text.Append(assembled.Body).Append(ModuleAssembler.GuardEnd(output.Guard));
        var result = new ShaderOutput(output.Path, text.ToString(), assembled.Bindings);
        return output.ModulePath is { } path && profile == ShaderProfiles.Compute
            ? result with { Sources = [new(path, UnrealShaderModule.Write(module, output, context))] } : result;
    }
}

/// <summary>Unity: .compute (one #pragma kernel per kernel) and .hlsl includes. Names use Unity's _Name convention.</summary>
public sealed class UnityShaderBackend : BuiltInShaderBackend
{
    public override string Id => "unity";
    public override string Name => "Unity (HLSL)";
    public override string PluginRoot => "Plugins/Unity";
    // Unity packages need a .meta per file; this one is committed next to the manifest.
    public override string ManifestPath => "Runtime/Resources/" + ShaderSdk.ManifestFileName;
    public override string? FingerprintPath(ShaderOutput output) => Path.ChangeExtension(output.Path, ".hash.txt");

    public override ShaderOutput Emit(ShaderModule module, string profile, ShaderEmitContext context)
    {
        var output = OutputOf(module, profile, Id);
        if (profile == ShaderProfiles.Raster) return EmitShaderLab(module, output, context);
        var assembled = ModuleAssembler.Assemble(module, profile, Id, Dialect);
        var text = new StringBuilder();
        if (profile == ShaderProfiles.Compute)
            foreach (var kernel in module.Kernels) text.Append("#pragma kernel ").Append(kernel.Name).Append('\n');
        text.Append(context.Banner(module)).Append('\n');
        text.Append(ModuleAssembler.GuardStart(output.Guard)).Append(assembled.Body).Append(ModuleAssembler.GuardEnd(output.Guard));
        return new(output.Path, text.ToString(), assembled.Bindings)
        {
            // A file of its own: Unity cannot limit the pragma to Direct3D 12, and on Direct3D 11 such a shader does nothing without an error.
            Sources = [.. output.Direct3D12Path is { } path ? [new ShaderSourceFile(path, UseDxc + text)] : Array.Empty<ShaderSourceFile>(),
                .. output.ModulePath is { } names && profile == ShaderProfiles.Compute ? [new ShaderSourceFile(names, UnityShaderModule.Write(module, output, context))] : Array.Empty<ShaderSourceFile>()]
        };
    }

    /// <summary>The first line of a compute shader that Unity compiles with DXC: seconds instead of minutes for a large kernel.</summary>
    public const string UseDxc = "#pragma use_dxc\n";

    private static HlslDialect Dialect => new((_, name) => "_" + name, rowVectors: false, inlineSamplers: true);

    // One ShaderLab Pass per module pass; the fixed-function state comes from the pass declaration.
    private ShaderOutput EmitShaderLab(ShaderModule module, ShaderProfileOutput output, ShaderEmitContext context)
    {
        var name = output.ShaderName ?? throw new InvalidDataException($"Shader module '{module.Id}': Unity raster outputs need shaderName.");
        var text = new StringBuilder().Append(context.Banner(module)).Append('\n');
        text.Append($"Shader \"{name}\"\n{{\n");
        // An alpha pass blends SrcAlpha onto [_LiberaDstBlend]: OneMinusSrcAlpha (10) by default, One (1) for additive.
        // A dynamic pass blends by properties the glue sets per draw (BlendOp, colour and alpha factors; One One Add by default).
        var blends = module.Passes.Where(pass => pass.IsFor(Id)).Select(pass => (pass.State ?? new ShaderRasterState()).Blend).ToHashSet();
        if (blends.Contains("alpha") || blends.Contains("dynamic"))
        {
            text.Append("    Properties\n    {\n");
            if (blends.Contains("dynamic"))
                text.Append("        [HideInInspector] _LiberaBlendOp (\"Blend operation\", Float) = 0\n")
                    .Append("        [HideInInspector] _LiberaSrcBlend (\"Source blend\", Float) = 1\n")
                    .Append("        [HideInInspector] _LiberaSrcBlendAlpha (\"Source alpha blend\", Float) = 1\n")
                    .Append("        [HideInInspector] _LiberaDstBlendAlpha (\"Destination alpha blend\", Float) = 1\n");
            text.Append($"        [HideInInspector] _LiberaDstBlend (\"Destination blend\", Float) = {(blends.Contains("alpha") ? 10 : 1)}\n    }}\n");
        }
        text.Append("    SubShader\n    {\n");
        var bindings = new List<ShaderBinding>();
        foreach (var pass in module.Passes.Where(pass => pass.IsFor(Id)))
        {
            var assembled = ModuleAssembler.Assemble(module, ShaderProfiles.Raster, Id, Dialect, onlyPass: pass);
            ModuleAssembler.MergeBindings(module, bindings, assembled.Bindings, "pass " + pass.Name);
            var state = pass.State ?? new ShaderRasterState();
            text.Append("        Pass\n        {\n");
            text.Append($"            Cull {Capitalize(state.Cull)} ZWrite {(state.DepthWrite ? "On" : "Off")} ZTest {DepthTest(state.DepthTest)}\n");
            var blend = state.Blend switch
            {
                "alpha" => "Blend SrcAlpha [_LiberaDstBlend]",
                "additive" => "Blend SrcAlpha One",
                "premultiplied" => "Blend One OneMinusSrcAlpha",
                "dynamic" => "BlendOp [_LiberaBlendOp]\n            Blend [_LiberaSrcBlend] [_LiberaDstBlend], [_LiberaSrcBlendAlpha] [_LiberaDstBlendAlpha]",
                _ => null
            };
            if (blend is not null) text.Append("            ").Append(blend).Append('\n');
            if (state.DepthOutput) text.Append("            ColorMask 0\n");
            text.Append($"            HLSLPROGRAM\n            #pragma target 5.0\n            #pragma vertex {pass.Name}VS\n            #pragma fragment {pass.Name}PS\n");
            text.Append(assembled.Body).Append("            ENDHLSL\n        }\n");
        }
        text.Append("    }\n}\n");
        return new(output.Path, text.ToString(), bindings);
    }

    private static string DepthTest(string value) => value switch
    {
        "always" => "Always",
        "less" => "Less",
        "greaterEqual" => "GEqual",
        _ => "LEqual"
    };

    private static string Capitalize(string value) => char.ToUpperInvariant(value[0]) + value[1..];
}

/// <summary>
/// Godot: compute kernels as GLSL 4.50 for RenderingDevice, materials in the
/// Godot shading language. Each text is a C++ constant (one per kernel; a single
/// kernel uses the configured symbol name): the header at the configured path
/// declares them extern, and a generated .cpp beside it holds the raw strings, so
/// files that include the header do not parse megabytes of shader text. A material
/// whose path ends with .gdshaderinc is that file itself, for a project's own shaders.
/// </summary>
public sealed class GodotShaderBackend : BuiltInShaderBackend
{
    public override string Id => "godot";
    public override string Name => "Godot (GLSL / shading language)";
    public override string PluginRoot => "Plugins/Godot";

    public override ShaderOutput Emit(ShaderModule module, string profile, ShaderEmitContext context)
    {
        var output = OutputOf(module, profile, Id);
        if (profile == ShaderProfiles.Material && output.Path.EndsWith(".gdshaderinc", StringComparison.Ordinal))
        {
            var include = ModuleAssembler.Assemble(module, profile, Id, new GlslDialect(material: true, include: true));
            if (GlslDialect.MissingInAnInclude(include.Body) is { Length: > 0 } words)
                throw new InvalidDataException($"Shader module '{module.Id}': {string.Join(", ", words)} is not in Godot's shading language, and a .gdshaderinc brings no stand-in for it. " +
                    "Write it out, such as clamp(x, 0.0, 1.0) for saturate(x).");
            return new(output.Path, context.Banner(module) + "\n" + ModuleAssembler.GuardStart(output.Guard) + include.Body +
                ModuleAssembler.GuardEnd(output.Guard), include.Bindings);
        }
        var symbol = output.CppSymbol ?? "source";
        var cppNamespace = output.CppNamespace ?? throw new InvalidDataException($"Shader module '{module.Id}': Godot outputs need cppNamespace.");
        if (!output.Path.EndsWith(".h", StringComparison.Ordinal))
            throw new InvalidDataException($"Shader module '{module.Id}': the Godot output path must name a .h header (or, for a material, a .gdshaderinc).");
        var sources = new List<(string Symbol, string Text)>();
        var bindings = new List<ShaderBinding>();
        if (profile == ShaderProfiles.Compute)
        {
            foreach (var kernel in module.Kernels)
            {
                var (glsl, kernelBindings) = Kernel(module, kernel);
                ModuleAssembler.MergeBindings(module, bindings, kernelBindings, "kernel " + kernel.Name);
                sources.Add((module.Kernels.Count == 1 ? symbol : symbol + kernel.Name, glsl));
            }
        }
        else if (profile == ShaderProfiles.Raster)
        {
            foreach (var pass in module.Passes.Where(pass => pass.IsFor(Id)))
            {
                foreach (var (stage, suffix) in new[] { (ShaderStage.Vertex, "Vertex"), (ShaderStage.Pixel, "Fragment") })
                {
                    var assembled = ModuleAssembler.Assemble(module, profile, Id, new GlslDialect(material: false), onlyPass: pass, stage: stage);
                    ModuleAssembler.MergeBindings(module, bindings, assembled.Bindings, $"pass {pass.Name} ({suffix})");
                    sources.Add((symbol + pass.Name + suffix, "#version 450\n" + assembled.Body));
                }
            }
        }
        else
        {
            var assembled = ModuleAssembler.Assemble(module, profile, Id, new GlslDialect(material: true));
            bindings.AddRange(assembled.Bindings);
            sources.Add((symbol, assembled.Body));
        }
        var sourcePath = output.Path[..^2] + ".cpp";
        var header = new StringBuilder().Append(context.Banner(module)).Append('\n').Append("#pragma once\n");
        header.Append("// The text of each constant is in ").Append(System.IO.Path.GetFileName(sourcePath)).Append(", generated with this header.\n");
        header.Append("namespace ").Append(cppNamespace).Append(" {\n");
        var text = new StringBuilder().Append(context.Banner(module)).Append('\n');
        text.Append("#include \"").Append(System.IO.Path.GetFileName(output.Path)).Append("\"\n");
        text.Append("namespace ").Append(cppNamespace).Append(" {\n");
        var symbols = new List<string>();
        foreach (var (name, content) in sources)
        {
            // Header constants carry the kLb prefix so they never collide with engine or game names.
            var constant = "kLb" + char.ToUpperInvariant(name[0]) + name[1..];
            symbols.Add(constant);
            header.Append("extern const char* const ").Append(constant).Append(";\n");
            Raw(text, constant, content);
        }
        if (output.ModulePath is not null && profile == ShaderProfiles.Compute) header.Append(GodotShaderModule.Slots(module));
        header.Append("}\n");
        text.Append("}\n");
        return new(output.Path, header.ToString(), bindings) 
        {
            Sources = [new(sourcePath, text.ToString()),
                .. output.ModulePath is { } path && profile == ShaderProfiles.Compute ? [new ShaderSourceFile(path, GodotShaderModule.Write(module, output, symbols, context))] : Array.Empty<ShaderSourceFile>()]
        };
    }

    /// <summary>The GLSL of one compute kernel, as RenderingDevice gets it.</summary>
    public (string Text, IReadOnlyList<ShaderBinding> Bindings) Kernel(ShaderModule module, ShaderKernel kernel)
    {
        var assembled = ModuleAssembler.Assemble(module, ShaderProfiles.Compute, Id, new GlslDialect(material: false), kernel.Name);
        return ($"#version 450\nlayout(local_size_x={kernel.Threads[0]},local_size_y={kernel.Threads[1]},local_size_z={kernel.Threads[2]}) in;\n{assembled.Body}", assembled.Bindings);
    }

    /// <summary>
    /// The definition of one shader text. The same text gives the same bytes from a checkout with LF and from one with CRLF: the
    /// raw literals of this generator's own source have the line ends of the checkout, and they would move the cuts.
    /// </summary>
    public static void Raw(StringBuilder text, string constant, string content)
    {
        content = content.Replace("\r\n", "\n");
        if (content.Contains(")LFX\"", StringComparison.Ordinal)) throw new InvalidDataException("Shader text contains the raw-string delimiter.");
        // MSVC limits one string literal to 16380 bytes (C2026): emit adjacent raw literals,
        // each ending after a newline, which the compiler concatenates into the same text.
        const int MaximumPiece = 12000;
        text.Append("const char* const ").Append(constant).Append(" =\n");
        var body = "\n" + content;
        for (var start = 0; start < body.Length;)
        {
            var length = Math.Min(MaximumPiece, body.Length - start);
            if (start + length < body.Length)
            {
                var cut = body.LastIndexOf('\n', start + length - 1, length);
                if (cut > start) length = cut - start + 1;
            }
            text.Append("R\"LFX(").Append(body, start, length).Append(")LFX\"\n");
            start += length;
        }
        text.Append(";\n");
    }
}
