using System.Text;

namespace LiberaFx.Shaders.Backends;

/// <summary>
/// The C++ side of a Godot compute module for the executor of work lists (LiberaFxGodotGpuWork.cpp, #574,
/// docs/design/shared-plugin-code.md): the text of each kernel, in the module's order. Buffers are bound by their number.
/// </summary>
internal static class GodotShaderModule
{
    /// <summary>
    /// The names of the module's resources, for a plugin that asks for the buffer of one or lends its own (GpuKeptBuffers). A number written by
    /// hand stayed behind when a resource left the module (#225): the pass then wrote into a buffer that nothing read.
    /// </summary>
    public static string Slots(ShaderModule module) =>
        $"// The place of each resource in the module.\nenum class {ShaderModuleLayout.NameOf(module)}Slot : unsigned {{ {string.Join(", ", module.Resources.Select(resource => resource.Name))} }};\n";

    public static string Write(ShaderModule module, ShaderProfileOutput output, IEnumerable<string> symbols, ShaderEmitContext context)
    {
        foreach (var resource in module.Resources)
            if (resource.Kind is not (ShaderResourceKind.Buffer or ShaderResourceKind.RwBuffer or ShaderResourceKind.Texture2D or ShaderResourceKind.Texture3D or ShaderResourceKind.Sampler or
                ShaderResourceKind.RwTexture2D or ShaderResourceKind.RwTexture3D))
                throw new InvalidDataException($"Shader module '{module.Id}': modulePath knows buffers, textures to read, textures to write and samplers, not {resource.Kind} '{resource.Name}'.");
        var layout = ShaderModuleLayout.Of(module);
        if ((GlslDialect.ConstantBlockSize(module) + 15) / 16 * 16 != layout.Size)
            throw new InvalidDataException($"Shader module '{module.Id}': its constants do not lie as in a work list.");
        // Godot wants exactly the declared bytes of a push constant block, without the padding at its end.
        var declared = layout.Constants.Max(constant => constant.Offset + constant.Bytes);
        var name = ShaderModuleLayout.NameOf(module);
        var text = new StringBuilder().Append(context.Banner(module)).Append('\n');
        text.Append("#include \"../LiberaFxGodotGpuWork.h\"\n");
        var header = Path.GetRelativePath(Path.GetDirectoryName(output.ModulePath!)!, output.Path).Replace('\\', '/');
        text.Append($"#include \"{header}\"\n");
        text.Append("namespace liberafx::godot_adapter::gpu_detail {\n");
        text.Append($"auto {char.ToLowerInvariant(name[0])}{name[1..]}Module() -> const GpuWorkModule&\n{{\n");
        text.Append("    static const GpuWorkKernel kernels[]{\n");
        foreach (var (kernel, symbol) in module.Kernels.Zip(symbols))
            text.Append($"        {{\"LiberaFX {module.Id} {kernel.Name}\", {output.CppNamespace}::{symbol}}},\n");
        text.Append("    };\n");
        var buffers = module.Resources.All(resource => resource.Kind is ShaderResourceKind.Buffer or ShaderResourceKind.RwBuffer);
        if (!buffers)
            text.Append($"    static constexpr GpuWorkSlot slots[]{{{string.Join(", ", module.Resources.Select(resource => "GpuWorkSlot::" + resource.Kind switch
            {
                ShaderResourceKind.Texture2D or ShaderResourceKind.Texture3D => "Texture", ShaderResourceKind.Sampler => "Sampler",
                ShaderResourceKind.RwTexture2D or ShaderResourceKind.RwTexture3D => "Image", _ => "Buffer"
            }))}}};\n");
        text.Append($"    static const GpuWorkModule made{{kernels, {module.Kernels.Count}, {module.Resources.Count}, {layout.Size}, {declared}{(buffers ? "" : ", slots")}}};\n");
        return text.Append("    return made;\n}\n}\n").ToString();
    }
}
