using System.Text;

namespace LiberaFx.Shaders.Backends;

/// <summary>The backends LibraFX ships with. They implement the public SDK contract like any plugin.</summary>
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
    public IReadOnlySet<string> Profiles { get; } = new HashSet<string> { ShaderProfiles.Compute, ShaderProfiles.Material };
    public abstract string PluginRoot { get; }
    public virtual string ManifestPath => ShaderSdk.ManifestFileName;
    public abstract ShaderOutput Emit(ShaderModule module, string profile, ShaderEmitContext context);

    protected static ShaderProfileOutput OutputOf(ShaderModule module, string profile, string backend) =>
        module.Profiles[profile].Outputs.GetValueOrDefault(backend)
        ?? throw new InvalidDataException($"Shader module '{module.Id}' has no {backend} output for '{profile}'.");
}

/// <summary>Unreal: .usf / .ush. UE's constant-buffer parser wants names that start with a letter, so names take the module prefix.</summary>
public sealed class UnrealShaderBackend : BuiltInShaderBackend
{
    public override string Id => "unreal";
    public override string Name => "Unreal Engine (USF)";
    public override string PluginRoot => "Runtime/Integrations/Unreal/LibraRuntimeForUnreal";

    public override ShaderOutput Emit(ShaderModule module, string profile, ShaderEmitContext context)
    {
        var output = OutputOf(module, profile, Id);
        var assembled = ModuleAssembler.Assemble(module, profile, Id, new HlslDialect((m, name) => m.Prefix + name));
        var text = new StringBuilder().Append(context.Banner(module)).Append('\n');
        text.Append(ModuleAssembler.GuardStart(output.Guard));
        if (profile == ShaderProfiles.Compute) text.Append("#include \"/Engine/Public/Platform.ush\"\n");
        text.Append(assembled.Body).Append(ModuleAssembler.GuardEnd(output.Guard));
        return new(output.Path, text.ToString(), assembled.Bindings);
    }
}

/// <summary>Unity: .compute (one #pragma kernel per kernel) and .hlsl includes. Names use Unity's _Name convention.</summary>
public sealed class UnityShaderBackend : BuiltInShaderBackend
{
    public override string Id => "unity";
    public override string Name => "Unity (HLSL)";
    public override string PluginRoot => "Runtime/Integrations/Unity";
    // Unity packages need a .meta per file; this one is committed next to the manifest.
    public override string ManifestPath => "Runtime/Resources/" + ShaderSdk.ManifestFileName;

    public override ShaderOutput Emit(ShaderModule module, string profile, ShaderEmitContext context)
    {
        var output = OutputOf(module, profile, Id);
        var assembled = ModuleAssembler.Assemble(module, profile, Id, new HlslDialect((_, name) => "_" + name));
        var text = new StringBuilder();
        if (profile == ShaderProfiles.Compute)
            foreach (var kernel in module.Kernels) text.Append("#pragma kernel ").Append(kernel.Name).Append('\n');
        text.Append(context.Banner(module)).Append('\n');
        text.Append(ModuleAssembler.GuardStart(output.Guard)).Append(assembled.Body).Append(ModuleAssembler.GuardEnd(output.Guard));
        return new(output.Path, text.ToString(), assembled.Bindings);
    }
}

/// <summary>
/// Godot: compute kernels as GLSL 4.50 for RenderingDevice, materials in the
/// Godot shading language. Both are embedded in a C++ header as raw strings
/// (one per kernel; a single kernel uses the configured symbol name).
/// </summary>
public sealed class GodotShaderBackend : BuiltInShaderBackend
{
    public override string Id => "godot";
    public override string Name => "Godot (GLSL / shading language)";
    public override string PluginRoot => "Runtime/Integrations/Godot";

    public override ShaderOutput Emit(ShaderModule module, string profile, ShaderEmitContext context)
    {
        var output = OutputOf(module, profile, Id);
        var symbol = output.CppSymbol ?? "source";
        var text = new StringBuilder().Append(context.Banner(module)).Append('\n').Append("#pragma once\n");
        text.Append("namespace ").Append(output.CppNamespace ?? throw new InvalidDataException($"Shader module '{module.Id}': Godot outputs need cppNamespace.")).Append(" {\n");
        IReadOnlyList<ShaderBinding> bindings = [];
        if (profile == ShaderProfiles.Compute)
        {
            foreach (var kernel in module.Kernels)
            {
                var assembled = ModuleAssembler.Assemble(module, profile, Id, new GlslDialect(material: false), kernel.Name);
                bindings = assembled.Bindings;
                var glsl = $"#version 450\nlayout(local_size_x={kernel.Threads[0]},local_size_y={kernel.Threads[1]},local_size_z={kernel.Threads[2]}) in;\n{assembled.Body}";
                Raw(text, module.Kernels.Count == 1 ? symbol : symbol + kernel.Name, glsl);
            }
        }
        else
        {
            var assembled = ModuleAssembler.Assemble(module, profile, Id, new GlslDialect(material: true));
            bindings = assembled.Bindings;
            Raw(text, symbol, assembled.Body);
        }
        text.Append("}\n");
        return new(output.Path, text.ToString(), bindings);
    }

    private static void Raw(StringBuilder text, string symbol, string content)
    {
        if (content.Contains(")LFX\"", StringComparison.Ordinal)) throw new InvalidDataException("Shader text contains the raw-string delimiter.");
        text.Append("inline constexpr auto ").Append(symbol).Append(" = R\"LFX(\n").Append(content).Append(")LFX\";\n");
    }
}
