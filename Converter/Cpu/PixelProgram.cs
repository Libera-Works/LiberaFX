using System.Text;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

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

/// <summary>What one node costs: how often it runs, the calculations of all its runs, and the nodes that ask for it at another place.</summary>
internal sealed record PixelNodeCost(long Runs, double Calculations, IReadOnlyList<Guid> AskedBy);

/// <summary>
/// What a program costs for one pixel. It counts what runs, not the nodes: a step is one calculation, a noise some more (<see cref="PixelStepWeights.Count"/>).
/// TextureReads: reads of a texture or of the last picture.
/// CanBecomeTexture: nothing in it reads the particle or the scene. UsesTime: a texture of it is drawn again in every frame.
/// ComputedAgain: the calculations of the values that are computed again because the registers are full.
/// </summary>
internal sealed record PixelProgramCost(long Steps, long Noises, long TextureReads, double Calculations, bool CanBecomeTexture, bool UsesTime,
    IReadOnlyDictionary<Guid, PixelNodeCost> Nodes, double ComputedAgain)
{
    /// <summary>The part of the calculations that is computed again from which on the author is told. Below it is the normal work of the compiler.</summary>
    public const double ClearPart = .25;
    public double PartAgain => Calculations > 0 ? ComputedAgain / Calculations : 0;
    /// <summary>How many times the calculations of <see cref="SimpleMaterial"/> this is.</summary>
    public double TimesSimple => Calculations / SimpleMaterial.Calculations;
}

/// <summary>
/// What every cost is compared with (#356): a material that only shows a texture, in the colour of the particle. The number stands here and is not compiled, so a better compiler
/// does not move what authors read; a test says when the two differ.
/// </summary>
internal static class SimpleMaterial
{
    public const double Calculations = 3;

    /// <summary>The material that the number stands for.</summary>
    public static ProceduralRecipe Recipe()
    {
        ProceduralPixelOperation[] operations = [ProceduralResourceSchema.CreatePixel((uint)PictureKind.TextureSample, 0), ProceduralResourceSchema.CreatePixel((uint)PictureKind.ParticleColor, 0), ProceduralResourceSchema.WithPixelInput(ProceduralResourceSchema.CreatePixel((uint)PictureKind.Multiply, 1), 1, 2)];
        return new() { Operations = operations, OutputRegister = 3 };
    }
}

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
        writer.Write((recipe.DoubleSided ? 1u : 0u) | (recipe.ReceivesFog ? 0u : 2u));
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
