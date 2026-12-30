using System.Text;

namespace LiberaFx.Shaders.Backends;

/// <summary>
/// The C++ side of an Unreal compute module for the executor of work lists (LiberaGpuWork.h, #574, docs/design/shared-plugin-code.md):
/// Unreal wants a parameter struct and a class for each shader when the plugin is compiled. The constants of a list lie as in a C struct
/// whose vectors start at 16 bytes; the table says where each one goes in the parameter struct.
/// </summary>
internal static class UnrealShaderModule
{
    /// <summary>
    /// A name that changes with the names, types and order of a struct's members (their text, as it is written). Unreal's cache of compiled
    /// shaders knows a parameter struct by a hash that takes only the first half of each member's name
    /// (FShaderParametersMetadata::FMember::HashLayout counts characters as bytes, 5.8 and 5.9). Two members of one type and length that change
    /// places, such as ParticleBase and OutputStride, would get the shader compiled before, which reads them the old way round. The first half
    /// of this name is the key.
    /// </summary>
    internal static string LayoutKey(string members)
    {
        var hash = 2166136261u; // FNV-1a
        foreach (var character in members) hash = unchecked((hash ^ character) * 16777619u);
        return $"L{hash:x8}LayoutKey";
    }

    private static string KindOf(ShaderResource resource) => resource.Kind switch
    {
        ShaderResourceKind.Texture2D => ", FLiberaGpuModule::EKind::Texture",
        ShaderResourceKind.Texture3D => ", FLiberaGpuModule::EKind::GraphTexture",
        // As in Unity, which makes the sampler from this name.
        ShaderResourceKind.Sampler => resource.BindingName?.EndsWith("_repeat", StringComparison.Ordinal) == true
            ? ", FLiberaGpuModule::EKind::SamplerRepeat" : ", FLiberaGpuModule::EKind::Sampler",
        ShaderResourceKind.RwTexture2D or ShaderResourceKind.RwTexture3D => ", FLiberaGpuModule::EKind::Image",
        _ => ""
    };

    // The name in the shader text (UnrealDialect.ResourceName).
    private static string NameOf(ShaderModule module, ShaderResource resource) => resource.BindingName ?? module.Prefix + resource.Name;

    public static string Write(ShaderModule module, ShaderProfileOutput output, ShaderEmitContext context)
    {
        var prefix = module.Prefix;
        var parameters = $"F{prefix}Parameters";
        var virtualPath = "/LiberaGpu/" + output.Path.Replace('\\', '/').Split("Shaders/", 2)[^1];
        var label = prefix.StartsWith("LiberaGpu", StringComparison.Ordinal) ? ("LiberaGpu." + prefix["LiberaGpu".Length..]).TrimEnd('.') : prefix;
        var text = new StringBuilder().Append(context.Banner(module)).Append('\n');
        text.Append("#include \"../LiberaGpuWork.h\"\n#include \"../LiberaGpuStages.h\"\n#include \"ShaderParameterStruct.h\"\n\n");
        text.Append($"BEGIN_SHADER_PARAMETER_STRUCT({parameters}, )\n");
        var members = text.Length;
        foreach (var resource in module.Resources)
            text.Append(resource.Kind switch
            {
                ShaderResourceKind.Buffer => $"    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<{resource.ElementType}>, {NameOf(module, resource)})\n",
                ShaderResourceKind.RwBuffer => $"    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<{resource.ElementType}>, {NameOf(module, resource)})\n",
                ShaderResourceKind.Texture2D => $"    SHADER_PARAMETER_TEXTURE(Texture2D, {NameOf(module, resource)})\n",
                ShaderResourceKind.Texture3D => $"    SHADER_PARAMETER_RDG_TEXTURE(Texture3D, {NameOf(module, resource)})\n", // an earlier pass of the graph may write it
                ShaderResourceKind.Sampler => $"    SHADER_PARAMETER_SAMPLER(SamplerState, {NameOf(module, resource)})\n",
                ShaderResourceKind.RwTexture2D => $"    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, {NameOf(module, resource)})\n",
                ShaderResourceKind.RwTexture3D => $"    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, {NameOf(module, resource)})\n",
                _ => throw new InvalidDataException($"Shader module '{module.Id}': modulePath knows buffers, textures to read, textures to write and samplers, not {resource.Kind} '{resource.Name}'.")
            });
        var copies = new StringBuilder();
        var (constants, size) = ShaderModuleLayout.Of(module);
        foreach (var constant in constants)
        {
            var type = constant.Type switch
            {
                "uint" => "uint32", "int" => "int32", "float" => "float", "uint4" => "FUintVector4", "int4" => "FIntVector4",
                "float4x4" => "FMatrix44f", // the rows of the matrix for row vectors: the bytes that a column vector's matrix has in GLSL
                _ => "FVector4f"
            };
            text.Append(constant.ArrayLength > 0
                ? $"    SHADER_PARAMETER_ARRAY({type}, {prefix}{constant.Name}, [{constant.ArrayLength}])\n"
                : $"    SHADER_PARAMETER({type}, {prefix}{constant.Name})\n");
            copies.Append($"            {{STRUCT_OFFSET(FParameters, {prefix}{constant.Name}), {constant.Offset}, {constant.Bytes}}},\n");
        }
        var key = LayoutKey(text.ToString(members, text.Length - members)); // before the Append, which writes its line piece by piece
        text.Append($"    SHADER_PARAMETER(uint32, {key}) // no shader reads it: UnrealShaderModule.LayoutKey\n");
        text.Append("END_SHADER_PARAMETER_STRUCT()\n\n");
        text.Append($"LIBERA_GPU_STAGE_PASS(F{prefix}Stage, {parameters})\n\n");
        foreach (var kernel in module.Kernels) text.Append($"LIBERA_GPU_WORK_KERNEL({prefix}, {kernel.Name}, \"{virtualPath}\")\n");
        text.Append($"\nconst FLiberaGpuModule& {prefix}Module()\n{{\n    using FParameters = {parameters};\n    static const auto module = []\n    {{\n");
        text.Append("        auto made = FLiberaGpuModule{};\n        made.Parameters = FParameters::FTypeInfo::GetStructMetadata();\n");
        text.Append($"        made.Stage = F{prefix}Stage::FTypeInfo::GetStructMetadata();\n        made.Stride = sizeof(FParameters);\n");
        text.Append("        made.Bindings = {\n");
        foreach (var resource in module.Resources)
            text.Append($"            {{STRUCT_OFFSET(FParameters, {NameOf(module, resource)}), {(resource.IsWritable ? "true" : "false")}, TEXT(\"{label}.{resource.Name}\"){KindOf(resource)}}},\n");
        text.Append("        };\n        made.Copies = {\n").Append(copies).Append("        };\n");
        text.Append($"        made.ConstantsSize = {size};\n        made.Kernels = {{\n");
        foreach (var kernel in module.Kernels) text.Append($"            {{&F{prefix}{kernel.Name}WorkCS::GetStaticType(), TEXT(\"{label}.{kernel.Name}\")}},\n");
        return text.Append("        };\n        return made;\n    }();\n    return module;\n}\n").ToString();
    }
}
