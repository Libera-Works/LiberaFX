using LiberaFx.Converter.Gpu.Fields;

namespace LiberaFx.Converter.Gpu;

/// <summary>
/// Fields occupy texture slots after the authored resources. Compilers, shader emitters and
/// packets index this combined list; a field's slot is a compiler-produced Field2D resource.
/// </summary>
public static class GpuFieldSlots
{
    public static IReadOnlyList<ResourceDeclaration> Resources(GpuProgram p)
    {
        IReadOnlyList<ResourceDeclaration> slots = p.Fields is not { Count: > 0 } fields ? p.Resources :
            p.Resources.Concat(fields.Select(Slot)).ToList();
        // Scene Depth (W7c): one slot after the fields when a kernel reads it.
        return GpuSceneDepth.Uses(p) ? slots.Append(GpuSceneDepth.Slot).ToList() : slots;
    }

    public static ResourceDeclaration Slot(FieldDescriptor field) =>
        new() { Id = field.Name, Kind = ResourceKind.Field2D, Field = field };

    /// <summary>The GPU register type a sampled field value has.</summary>
    public static GpuType ValueType(FieldDescriptor field) => field.ValueType switch
    {
        FieldValueType.Vector2 => GpuType.Float2, FieldValueType.Vector3 => GpuType.Float3,
        FieldValueType.Vector4 => GpuType.Float4, _ => GpuType.Float
    };

    /// <summary>
    /// Channel code: 0 = vector, 2 = density, 3 = temperature; -1 when not GPU-sampleable. Fluid 2D
    /// reads its texture (RG, B, A); Fluid 3D its Published buffer (xyz, w, heat x).
    /// </summary>
    public static int Channel(FieldDescriptor field) => field.Provider?.OutputId switch
    {
        "Velocity" or "VolumeVelocity" or "FlowVelocity" => 0, "Density" or "VolumeDensity" => 2, "Temperature" or "VolumeTemperature" => 3, _ => -1
    };

    /// <summary>A Fluid 3D volume field: the op samples the provider's 3D buffer (encoding bit 0x200).</summary>
    public static bool Volume(FieldDescriptor field) => field.Provider?.OutputId is "VolumeVelocity" or "VolumeDensity" or "VolumeTemperature";
}
