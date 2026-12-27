namespace LiberaFx.Shaders.Backends;

/// <summary>
/// Where the constants of a compute module lie in a work list (#574, liberafx/GpuWork.h): as in a C struct whose vectors and arrays start at
/// 16 bytes. Godot's constant blocks have the same layout.
/// </summary>
internal static class ShaderModuleLayout
{
    /// <summary>The module's name in the plugins: its prefix without Libera, or its id when the prefix says no more than that it is GPU work.</summary>
    public static string NameOf(ShaderModule module) => module.Prefix == "LiberaGpu"
        ? string.Concat(module.Id.Split('-').Select(word => char.ToUpperInvariant(word[0]) + word[1..]))
        : module.Prefix.StartsWith("Libera", StringComparison.Ordinal) ? module.Prefix["Libera".Length..] : module.Prefix;

    internal readonly record struct Constant(string Name, string Type, int ArrayLength, int Offset, int Bytes);

    public static (IReadOnlyList<Constant> Constants, int Size) Of(ShaderModule module)
    {
        var constants = new List<Constant>();
        var at = 0;
        foreach (var constant in module.Constants)
        {
            var size = constant.Type switch
            {
                "uint" or "int" or "float" => 4,
                "uint4" or "int4" or "float4" => 16,
                "float4x4" => 64, // the rows of the matrix for row vectors
                _ => throw new InvalidDataException($"Shader module '{module.Id}': modulePath does not know the type of constant '{constant.Name}', {constant.Type}.")
            };
            if (constant.ArrayLength > 0 && size < 16)
                throw new InvalidDataException($"Shader module '{module.Id}': an array of {constant.Type} ('{constant.Name}') has a stride of its own in each engine; use a type of four.");
            var alignment = Math.Min(size, 16);
            at = (at + alignment - 1) / alignment * alignment;
            constants.Add(new(constant.Name, constant.Type, constant.ArrayLength, at, size * Math.Max(constant.ArrayLength, 1)));
            at += constants[^1].Bytes;
        }
        return (constants, (at + 15) / 16 * 16);
    }
}
