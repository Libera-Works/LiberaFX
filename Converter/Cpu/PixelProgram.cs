using System.Text;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The numbers of a pixel program's steps (Core/include/liberafx/engine/Procedural/LbPixelProgram.h, which says what each
/// reads). Below 1024 they are the shared operation table's.
/// </summary>
internal enum PixelStepKind
{
    // The shared table (GpuInstructionOpcode), on four lanes.
    Add = 3, Subtract = 4, Multiply = 5, Divide = 6, Sin = 7, Cos = 8, Clamp = 9, Min = 10, Max = 11, Abs = 19, Floor = 20, Round = 22, Frac = 23, Power = 26, Lerp = 30, Smoothstep = 31, Saturate = 36, Less = 43,
    // Several of them in one step, on four lanes (FusedPixelOperation in LbPixelProgram.h). PowerPositive is the step of a Power node.
    // Until #395 the converter joined the steps of several nodes to the others; packages from before have them.
    MultiplyAdd = 1000, MultiplyDifference, Product3, Product4, Sum, Maximum, PowerPositive,
    PixelSize = 1024, Time, TransformUv, MoveUv, ScrollUv, FlipbookUv,
    Linear, Radial, Ring, Stripes, Checker, Noise, Curl, DistortionRing, TextureSample,
    ColorRamp, Curve, Swizzle, Compose, AlphaMask, NormalFromHeights, OutputChannels,
    Particle, ParticleParam, SpriteFlipbook, SpriteFlipbookUv, SpriteTime, DepthFade, CameraFade,
    Tiles, Shape, Edge, PolarUv, ExposureCompensation,
    /// <summary>Texture only (<see cref="PictureLineTable"/>).</summary>
    Lines,
    /// <summary>Material only.</summary>
    Fresnel,
    /// <summary>Material only.</summary>
    SurfaceNormal,
    /// <summary>Material only: what the Normal slot of its result says, as a normal of the world.</summary>
    BendNormal
}

/// <summary>Four floats of a program.</summary>
internal readonly record struct PixelRow(float X, float Y, float Z, float W)
{
    public float this[int lane] => lane switch { 0 => X, 1 => Y, 2 => Z, _ => W };
    public uint[] Bits => [BitConverter.SingleToUInt32Bits(X), BitConverter.SingleToUInt32Bits(Y), BitConverter.SingleToUInt32Bits(Z), BitConverter.SingleToUInt32Bits(W)];
    public static PixelRow Of(uint[] bits) => new(BitConverter.UInt32BitsToSingle(bits[0]), BitConverter.UInt32BitsToSingle(bits[1]), BitConverter.UInt32BitsToSingle(bits[2]), BitConverter.UInt32BitsToSingle(bits[3]));
}

/// <summary>
/// One step. An input of 0 or more is a register, a negative one constant row -1 - n, <see cref="PixelProgram.NoInput"/>
/// none. Table is the first row of the step's own table, or 0.
/// </summary>
internal readonly record struct PixelStep(PixelStepKind Kind, int Destination, int A, int B, int C, int D, int Table, int Variant);

/// <summary>
/// A wired value block of a node (<see cref="ProceduralResourceSchema.Port"/>) writes these lanes of a constant row at each
/// update: for each lane the component of the input, or -1.
/// </summary>
internal sealed record PixelBinding(Guid Node, int Block, int Row, int X, int Y, int Z, int W)
{
    public string Port => ProceduralResourceSchema.Port(Node, Block);
    public int[] Lanes => [X, Y, Z, W];
}

/// <summary>What one node costs: how often it runs, the weight of all its runs, and the nodes that ask for it at another place.</summary>
internal sealed record PixelNodeCost(long Runs, double Weight, IReadOnlyList<Guid> AskedBy);

/// <summary>
/// What a program costs. It counts what runs, not the nodes. The weight of one Perlin noise is 1.
/// CanBecomeTexture: nothing in it reads the particle or the scene. UsesTime: a texture of it is drawn again in every frame.
/// ComputedAgain: the weight of the values that are computed again because the registers are full.
/// </summary>
internal sealed record PixelProgramCost(long Steps, long Noises, double Weight, bool CanBecomeTexture, bool UsesTime,
    IReadOnlyDictionary<Guid, PixelNodeCost> Nodes, double ComputedAgain);

/// <summary>A compiled picture: steps and constants in the row form of docs/design/procedural-textures-2.md section 4.</summary>
internal sealed record PixelProgram(PixelStep[] Steps, PixelRow[] Constants, int Output, int Registers,
    PixelBinding[] Bindings, PixelProgramCost Cost)
{
    public const uint Magic = 0x31584650u; // PFX1
    public const uint Version = 1;
    public const int NoInput = 8388607;
    /// <summary>Of a material.</summary>
    public const int MaximumRegisters = 8;
    public const int BakeRegisters = 128;
    /// <summary>A guard against broken files, far above real use.</summary>
    public const int MaximumRows = 65536;
    public const int CurveHolds = 65536;
    /// <summary>Added to the destination of a step whose result is limited to 0..1. As the joined steps, only packages from before #395 have it.</summary>
    public const int Saturate = 256;

    public int Rows => Steps.Length * 2 + Constants.Length;

    /// <summary>The PFX1 packet: a header of 48 bytes, two rows for each step, then the constants.</summary>
    public byte[] Encode(string kind, ProceduralRecipe recipe)
    {
        using var stream = new MemoryStream(48 + Rows * 16);
        using var writer = new BinaryWriter(stream, Encoding.UTF8, true);
        var blend = Array.IndexOf(ProceduralResourceSchema.Blends, recipe.Blend);
        writer.Write(Magic); writer.Write(Version);
        writer.Write(kind == "ProceduralTexture" ? 1u : 2u);
        writer.Write((uint)recipe.Resolution);
        writer.Write(blend >= 0 ? (uint)blend : throw new InvalidDataException($"Unknown blend '{recipe.Blend}'."));
        writer.Write(recipe.DoubleSided ? 1u : 0u);
        writer.Write(recipe.Emission);
        writer.Write(recipe.Blend == "masked" ? recipe.Cutoff : 0f);
        writer.Write((uint)Steps.Length); writer.Write((uint)Constants.Length);
        writer.Write(Output); writer.Write((uint)Registers);
        foreach (var step in Steps)
        {
            foreach (var number in (int[])[(int)step.Kind, step.Destination, step.A, step.B, step.C, step.D, step.Table, step.Variant])
                writer.Write((float)number);
        }
        foreach (var row in Constants)
            for (var lane = 0; lane < 4; ++lane) writer.Write(row[lane]);
        return stream.ToArray();
    }
}
