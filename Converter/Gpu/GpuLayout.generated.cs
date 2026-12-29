// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
namespace LiberaFx.Converter.Gpu;

/// <summary>The fixed attributes' slots in an LGPK packet; a named attribute has the next ones.</summary>
public enum GpuAttributeSlot : uint
{
    Position = 0,
    Velocity = 1,
    Color = 2,
    Size = 3,
    Rotation = 4,
    Age = 5,
    Lifetime = 6,
    Alive = 7,
    Seed = 8,
}

/// <summary>The GPU particle record (docs/design/particle-layout.md), in bytes.</summary>
public static class GpuParticleLayout
{
    public const int RowBytes = 16;
    /// <summary>A particle with every row, as an event copy has it.</summary>
    public const int FullBytes = 64;
    const uint RowsMask = 63;
    /// <summary>The most rows of a particle, those of its named attributes included (limit gpu-particle-stride).</summary>
    public const int MaxRows = 32;
    /// <summary>In the layout word of uploaded CPU particles (#394).</summary>
    public const uint UploadedBit = 256;
    /// <summary>The packet slot of the first word of a particle: a named attribute has this one + its word.</summary>
    public const uint NamedSlot = 9;

    /// <summary>The layout word of a particle that stores these attributes: the number of rows, then a bit for each row that can be absent. Add the rows of the named attributes (GpuParticleRecord).</summary>
    public static uint Of(IEnumerable<string> stored)
    {
        var names = stored as IReadOnlyCollection<string> ?? stored.ToArray();
        var layout = 2u;
        if (names.Contains("Velocity") || names.Contains("Rotation")) layout += 64u + 1u;
        if (names.Contains("Color")) layout += 128u + 1u;
        return layout;
    }
    public static int Rows(uint layout) => (int)(layout & RowsMask);
    public static int Bytes(uint layout) => Rows(layout) * RowBytes;

    /// <summary>The fixed attributes in slot order.</summary>
    public static IReadOnlyList<AttributeDeclaration> Attributes { get; } = Array.AsReadOnly(new AttributeDeclaration[]
    {
        new("Position", GpuType.Float3),
        new("Velocity", GpuType.Float3),
        new("Color", GpuType.Float4),
        new("Size", GpuType.Float2),
        new("Rotation", GpuType.Float),
        new("Age", GpuType.Float),
        new("Lifetime", GpuType.Float),
        new("Alive", GpuType.Bool),
        new("Seed", GpuType.UInt),
    });

    /// <summary>The fixed attributes a CPU particle has when it is drawn on the GPU (#394). A packet for it reads no other.</summary>
    public static IReadOnlyList<GpuAttributeSlot> Uploaded { get; } = Array.AsReadOnly(new[] { GpuAttributeSlot.Position, GpuAttributeSlot.Age, GpuAttributeSlot.Lifetime, GpuAttributeSlot.Size, GpuAttributeSlot.Velocity, GpuAttributeSlot.Rotation, GpuAttributeSlot.Color });
}
