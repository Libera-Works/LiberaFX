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
    Custom0 = 9,
    Custom1 = 10,
    Custom2 = 11,
}

/// <summary>The GPU particle record (docs/design/particle-layout.md), in bytes.</summary>
public static class GpuParticleLayout
{
    public const int Stride = 80;
    public const int Words = 20;
    /// <summary>The packet slot of a program's first named attribute word.</summary>
    public const uint NamedSlot = 12;
    public const int PositionOffset = 0;
    public const int VelocityOffset = 16;
    public const int ColorOffset = 32;
    public const int SizeOffset = 48;
    public const int RotationOffset = 56;
    public const int AgeOffset = 12;
    public const int LifetimeOffset = 28;
    public const int AliveOffset = 68;
    public const int SeedOffset = 64;
    public const int Custom0Offset = 60;
    public const int Custom1Offset = 72;
    public const int Custom2Offset = 76;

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
        new("Custom0", GpuType.Float),
        new("Custom1", GpuType.Float),
        new("Custom2", GpuType.Float),
    });

    /// <summary>The fixed attributes a CPU particle has when it is drawn on the GPU (#394). A packet for it reads no other.</summary>
    public static IReadOnlyList<GpuAttributeSlot> Uploaded { get; } = Array.AsReadOnly(new[] { GpuAttributeSlot.Position, GpuAttributeSlot.Age, GpuAttributeSlot.Lifetime, GpuAttributeSlot.Size, GpuAttributeSlot.Velocity, GpuAttributeSlot.Rotation, GpuAttributeSlot.Color });
}
