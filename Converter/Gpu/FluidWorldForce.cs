namespace LiberaFx.Converter.Gpu;

/// <summary>Force: the Field's Force output; Pull: Direction × Influence.</summary>
public enum FluidWorldForceOutput { Force, Pull }

/// <summary>A World Field (by name) that pushes a Fluid 2D or Fluid 3D. Lowered to a Field table index at compile time.</summary>
public sealed record FluidWorldForce
{
    public string Field { get; init; } = "";
    public FluidWorldForceOutput Output { get; init; }
    public float Strength { get; init; } = 1;
}

public static class FluidWorldForces
{
    public const int Maximum = 4;

    public static void Validate(IReadOnlyList<FluidWorldForce>? forces)
    {
        if (forces is null) return;
        if (forces.Count > Maximum) throw new ArgumentException("At most four World Field forces are supported.");
        foreach (var force in forces)
        {
            if (force is null || string.IsNullOrWhiteSpace(force.Field) || force.Field.Length > 128 ||
                !Enum.IsDefined(force.Output) || !float.IsFinite(force.Strength) || force.Strength is < -1000 or > 1000)
                throw new ArgumentException("Invalid World Field force.");
        }
    }
}
