using System.Text;

namespace LiberaFx.Shaders.Backends;

/// <summary>
/// The C++ side of an Unreal compute module for the executor of work lists (LiberaGpuWork.h, #574, docs/design/shared-plugin-code.md):
/// Unreal wants a parameter struct and a class for each shader when the plugin is compiled. The constants of a list lie as in a C struct
/// whose vectors start at 16 bytes; the table says where each one goes in the parameter struct.
/// </summary>
internal static class UnrealShaderModule
{
    public static string Write(ShaderModule module, ShaderProfileOutput output, ShaderEmitContext context)
    {
        var prefix = module.Prefix;
        var parameters = $"F{prefix}Parameters";
        var virtualPath = "/LiberaGpu/" + output.Path.Replace('\\', '/').Split("Shaders/", 2)[^1];
        var label = prefix.StartsWith("LiberaGpu", StringComparison.Ordinal) ? "LiberaGpu." + prefix["LiberaGpu".Length..] : prefix;
        var text = new StringBuilder().Append(context.Banner(module)).Append('\n');
        text.Append("#include \"../LiberaGpuWork.h\"\n#include \"../LiberaGpuStages.h\"\n#include \"ShaderParameterStruct.h\"\n\n");
        text.Append($"BEGIN_SHADER_PARAMETER_STRUCT({parameters}, )\n");
        foreach (var resource in module.Resources)
            text.Append(resource.Kind switch
            {
                ShaderResourceKind.Buffer => $"    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<{resource.ElementType}>, {prefix}{resource.Name})\n",
                ShaderResourceKind.RwBuffer => $"    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<{resource.ElementType}>, {prefix}{resource.Name})\n",
                _ => throw new InvalidDataException($"Shader module '{module.Id}': modulePath knows buffers only, not {resource.Kind} '{resource.Name}'.")
            });
        var copies = new StringBuilder();
        var at = 0;
        foreach (var constant in module.Constants)
        {
            var (type, size) = constant.Type switch
            {
                "uint" => ("uint32", 4), "int" => ("int32", 4), "float" => ("float", 4),
                "uint4" => ("FUintVector4", 16), "int4" => ("FIntVector4", 16), "float4" => ("FVector4f", 16),
                _ => throw new InvalidDataException($"Shader module '{module.Id}': modulePath does not know the type of constant '{constant.Name}', {constant.Type}.")
            };
            if (constant.ArrayLength > 0 && size != 16)
                throw new InvalidDataException($"Shader module '{module.Id}': an array of {constant.Type} ('{constant.Name}') has a stride of its own in each engine; use a type of four.");
            text.Append(constant.ArrayLength > 0
                ? $"    SHADER_PARAMETER_ARRAY({type}, {prefix}{constant.Name}, [{constant.ArrayLength}])\n"
                : $"    SHADER_PARAMETER({type}, {prefix}{constant.Name})\n");
            at = (at + size - 1) / size * size;
            var bytes = size * Math.Max(constant.ArrayLength, 1);
            copies.Append($"            {{STRUCT_OFFSET(FParameters, {prefix}{constant.Name}), {at}, {bytes}}},\n");
            at += bytes;
        }
        text.Append("END_SHADER_PARAMETER_STRUCT()\n\n");
        text.Append($"LIBERA_GPU_STAGE_PASS(F{prefix}Stage, {parameters})\n\n");
        foreach (var kernel in module.Kernels) text.Append($"LIBERA_GPU_WORK_KERNEL({prefix}, {kernel.Name}, \"{virtualPath}\")\n");
        text.Append($"\nconst FLiberaGpuModule& {prefix}Module()\n{{\n    using FParameters = {parameters};\n    static const auto module = []\n    {{\n");
        text.Append("        auto made = FLiberaGpuModule{};\n        made.Parameters = FParameters::FTypeInfo::GetStructMetadata();\n");
        text.Append($"        made.Stage = F{prefix}Stage::FTypeInfo::GetStructMetadata();\n        made.Stride = sizeof(FParameters);\n");
        text.Append("        made.Bindings = {\n");
        foreach (var resource in module.Resources)
            text.Append($"            {{STRUCT_OFFSET(FParameters, {prefix}{resource.Name}), {(resource.IsWritable ? "true" : "false")}, TEXT(\"{label}.{resource.Name}\")}},\n");
        text.Append("        };\n        made.Copies = {\n").Append(copies).Append("        };\n");
        text.Append($"        made.ConstantsSize = {(at + 15) / 16 * 16};\n        made.Kernels = {{\n");
        foreach (var kernel in module.Kernels) text.Append($"            {{&F{prefix}{kernel.Name}WorkCS::GetStaticType(), TEXT(\"{label}.{kernel.Name}\")}},\n");
        return text.Append("        };\n        return made;\n    }();\n    return module;\n}\n").ToString();
    }
}
