using LibraGpu.Core.Fields;

namespace LibraGpu.Core;

/// <summary>
/// Fields occupy texture slots after the authored resources. Compilers, shader emitters and
/// packets index this combined list; a field's slot is a compiler-produced Field2D resource.
/// </summary>
public static class GpuFieldSlots
{
    public static IReadOnlyList<ResourceDeclaration> Resources(GpuProgram p) =>
        p.Fields is not { Count: > 0 } fields ? p.Resources :
        p.Resources.Concat(fields.Select(Slot)).ToList();

    public static ResourceDeclaration Slot(FieldDescriptor field) =>
        new() { Id = field.Name, Kind = ResourceKind.Field2D, Field = field };

    /// <summary>The GPU register type a sampled field value has.</summary>
    public static GpuType ValueType(FieldDescriptor field) => field.ValueType switch
    {
        FieldValueType.Vector2 => GpuType.Float2, FieldValueType.Vector3 => GpuType.Float3,
        FieldValueType.Vector4 => GpuType.Float4, _ => GpuType.Float
    };

    /// <summary>Channel code in the provider texture: 0 = RG vector, 2 = B, 3 = A; -1 when not GPU-sampleable.</summary>
    public static int Channel(FieldDescriptor field) => field.Provider?.OutputId switch
    {
        "Velocity" => 0, "Density" => 2, "Temperature" => 3, _ => -1
    };
}
