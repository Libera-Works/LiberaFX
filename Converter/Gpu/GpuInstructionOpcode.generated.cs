// Generated from Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.
namespace LiberaFx.Converter.Gpu;

/// <summary>#291 GPU packet (LGPK) instruction opcodes, as the GPU interpreters dispatch on them
/// (Runtime/include/liberafx/gpu/LbGpuInstructions.generated.h has the same numbers).</summary>
public enum GpuInstructionOpcode : uint
{
    /// <summary>The packet encoder moves every constant into the constant pool (operands with the constant bit), so no packet carries this instruction.</summary>
    Constant = 0,
    ReadAttribute = 1,
    ReadUniform = 2,
    Add = 3,
    Sub = 4,
    Mul = 5,
    Div = 6,
    Sin = 7,
    Cos = 8,
    Clamp = 9,
    Min = 10,
    Max = 11,
    Normalize = 12,
    Length = 13,
    Compose = 14,
    Select = 15,
    Random = 16,
    Component = 17,
    WriteAttribute = 18,
    Abs = 19,
    Floor = 20,
    Ceil = 21,
    Round = 22,
    Frac = 23,
    Mod = 24,
    Sign = 25,
    Pow = 26,
    Sqrt = 27,
    Exp = 28,
    Log = 29,
    Lerp = 30,
    Smoothstep = 31,
    Remap = 32,
    Dot = 33,
    Cross = 34,
    Distance = 35,
    Saturate = 36,
    GradientNoise3D = 37,
    Fbm = 38,
    Turbulence = 39,
    CurlNoise = 40,
    SampleFlowMap = 41,
    GreaterThan = 42,
    LessThan = 43,
    Ease = 48,
    /// <summary>Aux = field texture slot; Integer0 = channel | outOfBounds &lt;&lt; 4 | nearest &lt;&lt; 8; immediate = default value.</summary>
    SampleField = 52,
    FieldInside = 53,
    /// <summary>Aux = index in the effect's Field table; Integer0 = output selector (0 influence … 19 capture order, 20 velocity).</summary>
    WorldField = 54,
    /// <summary>Aux = the SceneDepth slot; Integer0 = output selector; Float0 = thickness (W7c).</summary>
    SceneDepth = 55,
    SceneCollide = 56,
    /// <summary>Aux = index in the scope's Point Set table (Sample, Count); Integer0 = domain or attribute; Float0 = random stream.</summary>
    PointSetSample = 57,
    PointSetRead = 58,
    PointSetCount = 59,
    /// <summary>#182: a, b, c, d = the four Float4 rows of a matrix; Aux = output (0 position, 1 rotation degrees, 2 scale, 3 valid, 4 quaternion), in the CPU Decompose Transform's port order.</summary>
    DecomposeTransform = 66,
    /// <summary>#175: a = Float condition; records the particle into the Events buffer (header word 14).</summary>
    EmitEvent = 69,
    /// <summary>#144 Fast math, per float lane (b broadcast for FAtan2 and FPow, as Pow).</summary>
    FSin = 70,
    FCos = 71,
    FTan = 72,
    FExp = 73,
    FLog = 74,
    FAtan2 = 75,
    FPow = 76,
    /// <summary>#270 F-Curve table: a = time, immediate = (time min, steps per second, unit, bias); Aux = the kernel's table index, which the packet encoder turns into the first word of the table's samples in the constant pool; Integer0 = samples | bits &lt;&lt; 16 | steps &lt;&lt; 24 (step markers follow the levels).</summary>
    CurveLut = 77,
}

/// <summary>#294: the pack the shipped operators belong to by name, the first number of other packs, and the
/// hash of the table above (docs/design/shared-contracts.md 8.6).</summary>
public static class GpuBuiltInPack
{
    public const string Id = "libera.nodes.gpu";
    public const uint Numbers = 1024;
    public const uint TableHash = 0x9009a26au;
}
