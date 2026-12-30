using System.Text;

namespace LiberaFx.Shaders.Backends;

/// <summary>
/// The C# side of a Unity compute module for the executor of work lists (LiberaGpuWork.cs, #574, docs/design/shared-plugin-code.md): Unity binds
/// by name, and a list names a kernel, a resource and a constant by its index in the module.
/// </summary>
internal static class UnityShaderModule
{
    public static string Write(ShaderModule module, ShaderProfileOutput output, ShaderEmitContext context)
    {
        var name = ShaderModuleLayout.NameOf(module);
        if (name.StartsWith("Gpu", StringComparison.Ordinal)) name = name["Gpu".Length..];
        foreach (var resource in module.Resources)
            if (resource.Kind is not (ShaderResourceKind.Buffer or ShaderResourceKind.RwBuffer or ShaderResourceKind.Texture2D or ShaderResourceKind.Texture3D or ShaderResourceKind.Sampler or
                ShaderResourceKind.RwTexture2D or ShaderResourceKind.RwTexture3D))
                throw new InvalidDataException($"Shader module '{module.Id}': modulePath knows buffers, textures to read, textures to write and samplers, not {resource.Kind} '{resource.Name}'.");
        var (constants, size) = ShaderModuleLayout.Of(module);
        static string List(IEnumerable<string> names) => string.Join(", ", names.Select(item => $"\"{item}\""));
        var text = new StringBuilder().Append(context.Banner(module)).Append('\n');
        text.Append("namespace LiberaFx.Unity\n{\n    internal static partial class LiberaGpuModules\n    {\n");
        text.Append($"        internal static readonly LiberaGpuModule {name} = new LiberaGpuModule(\"{Path.GetFileNameWithoutExtension(output.Path)}\", {size},\n");
        text.Append($"            new[] {{ {List(module.Kernels.Select(kernel => kernel.Name))} }},\n");
        text.Append($"            new[] {{ {List(module.Resources.Select(resource => "_" + resource.Name))} }},\n");
        text.Append("            new[]\n            {\n");
        foreach (var constant in constants)
            text.Append($"                new LiberaGpuModule.Constant(\"_{constant.Name}\", {(constant.Type.StartsWith("float", StringComparison.Ordinal) ? "true" : "false")}, " +
                $"{constant.Offset}, {constant.Bytes}, {(constant.ArrayLength > 0 ? "true" : "false")}),\n");
        return text.Append("            });\n    }\n}\n").ToString();
    }
}
