// Generated from Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.
namespace LiberaFx.Converter.Ir;

/// <summary>The types of the values of Pyxis.</summary>
public enum IrType : byte
{
    /// <summary>No value.</summary>
    None = 0,
    Float = 1,
    Float2 = 2,
    Float3 = 3,
    Float4 = 4,
    Int = 5,
    UInt = 6,
    Bool = 7,
    Quaternion = 8,
    Matrix = 9,
    Matrix3x3 = 10,
    Matrix3x4 = 11,
}

/// <summary>The operations of Pyxis. A number here is no number of a package: each target has its own (<see cref="IrOperation.Number"/>).</summary>
public enum IrOp : ushort
{
    /// <summary>None of the catalogue: an operator of a project's node pack.</summary>
    None = 0,
    Constant = 1,
    ReadAttribute = 2,
    ReadUniform = 3,
    Add = 4,
    Subtract = 5,
    Multiply = 6,
    Divide = 7,
    Sin = 8,
    Cos = 9,
    Clamp = 10,
    Min = 11,
    Max = 12,
    Normalize = 13,
    Length = 14,
    Compose = 15,
    Select = 16,
    Random = 17,
    Component = 18,
    WriteAttribute = 19,
    Abs = 20,
    Floor = 21,
    Ceil = 22,
    Round = 23,
    Frac = 24,
    Mod = 25,
    Sign = 26,
    Pow = 27,
    Sqrt = 28,
    Exp = 29,
    Log = 30,
    Lerp = 31,
    Smoothstep = 32,
    Remap = 33,
    Dot = 34,
    Cross = 35,
    Distance = 36,
    Saturate = 37,
    GradientNoise3D = 38,
    Fbm = 39,
    Turbulence = 40,
    CurlNoise = 41,
    GreaterThan = 42,
    LessThan = 43,
    ReadAttributeById = 44,
    ReadParticleFound = 45,
    Ease = 46,
    WorldField = 47,
    WorldFieldOutput = 48,
    SceneDepth = 49,
    SceneCollide = 50,
    PointSetSample = 51,
    PointSetRead = 52,
    PointSetCount = 53,
    DecomposeTransform = 54,
    EmitEvent = 55,
    FSin = 56,
    FCos = 57,
    FTan = 58,
    FExp = 59,
    FLog = 60,
    FAtan2 = 61,
    FPow = 62,
    CurveLut = 63,
    EaseSpeeds = 64,
    MultiplyThenAdd = 65,
    RandomInteger = 66,
    MatrixMultiply = 67,
    TransformPoint = 68,
    TransformDirection = 69,
    MatrixInverse = 70,
    MatrixConvert = 71,
    ComposeTransform = 72,
    QuaternionNormalize = 73,
    QuaternionConjugate = 74,
    QuaternionInverse = 75,
    QuaternionMultiply = 76,
    QuaternionFromEuler = 77,
    QuaternionToEuler = 78,
    QuaternionAxisAngle = 79,
    QuaternionSlerp = 80,
    QuaternionRotateVector = 81,
    QuaternionToMatrix = 82,
    Tan = 83,
    Asin = 84,
    Acos = 85,
    Atan = 86,
    Exp2 = 87,
    Log2 = 88,
    Log10 = 89,
    Cbrt = 90,
    Atan2 = 91,
    Hypot = 92,
    Move = 93,
    Broadcast = 94,
    Resize = 95,
    Mask = 96,
    FloatToInt32 = 97,
    Int32ToFloat = 98,
    MatrixCompose = 99,
    MatrixRows = 100,
    MatrixAxes = 101,
    SelectAtLimit = 102,
    Time = 103,
    PhaseTime = 104,
    CurrentPhase = 105,
    BranchTime = 106,
    Curve = 107,
    EnumSelect = 108,
    CallParameter = 109,
    CallSignal = 110,
    Logical = 111,
    /// <summary>A number of a node that the host may set, or that an output names: it equals no other.</summary>
    Parameter = 112,
    /// <summary>The host or a table of the package reads the outputs of a node that has no instruction, so what stands there is needed.</summary>
    HostRead = 113,
    /// <summary>The UV of the pixel.</summary>
    PictureUv = 114,
    /// <summary>A row whose numbers come from wires: known when the effect runs.</summary>
    WiredRow = 115,
    /// <summary>What the picture shows.</summary>
    PictureResult = 116,
    MultiplyAdd = 117,
    MultiplyDifference = 118,
    Product3 = 119,
    Product4 = 120,
    Sum = 121,
    Maximum = 122,
    PowerPositive = 123,
    PixelSize = 124,
    TransformUv = 125,
    MoveUv = 126,
    ScrollUv = 127,
    FlipbookUv = 128,
    Linear = 129,
    Radial = 130,
    Ring = 131,
    Stripes = 132,
    Checker = 133,
    Noise = 134,
    Curl = 135,
    DistortionRing = 136,
    TextureSample = 137,
    ColorRamp = 138,
    Swizzle = 139,
    AlphaMask = 140,
    NormalFromHeights = 141,
    OutputChannels = 142,
    Particle = 143,
    ParticleParam = 144,
    SpriteFlipbook = 145,
    SpriteFlipbookUv = 146,
    SpriteTime = 147,
    DepthFade = 148,
    CameraFade = 149,
    Tiles = 150,
    Shape = 151,
    Edge = 152,
    PolarUv = 153,
    ExposureCompensation = 154,
    Lines = 155,
    Fresnel = 156,
    SurfaceNormal = 157,
    BendNormal = 158,
    LastPicture = 159,
}

public static partial class IrCatalogue
{
    // By IrOp. The types that an input or the result may have; a family of them has several.
    private static readonly Form[] Forms =
    [
        new(0, true, [], []),
        new(0, false, [], OfAny), // Constant
        new(0, false, [[IrType.Float]], OfValues), // ReadAttribute
        new(0, false, [], OfValues), // ReadUniform
        new(2, false, [OfNumbers, OfNumbers], OfNumbers), // Add
        new(2, false, [OfNumbers, OfNumbers], OfNumbers), // Subtract
        new(2, false, [OfNumbers, OfNumbers], OfNumbers), // Multiply
        new(2, false, [OfNumbers, OfNumbers], OfNumbers), // Divide
        new(1, false, [OfFloats], OfFloats), // Sin
        new(1, false, [OfFloats], OfFloats), // Cos
        new(3, false, [OfNumbers, OfNumbers, OfNumbers], OfNumbers), // Clamp
        new(2, false, [OfNumbers, OfNumbers], OfNumbers), // Min
        new(2, false, [OfNumbers, OfNumbers], OfNumbers), // Max
        new(1, false, [OfVectors], OfVectors), // Normalize
        new(1, false, [OfVectors], [IrType.Float]), // Length
        new(2, false, [[IrType.Float], [IrType.Float], [IrType.Float], [IrType.Float]], OfVectors), // Compose
        new(3, false, [[IrType.Bool], OfValues, OfValues], OfValues), // Select
        new(1, false, [[IrType.UInt], [IrType.UInt], [IrType.UInt]], [IrType.Float]), // Random
        new(1, false, [OfAny], OfAny), // Component
        new(1, false, [OfValues], []), // WriteAttribute
        new(1, false, [OfNumbers], OfNumbers), // Abs
        new(1, false, [OfFloats], OfFloats), // Floor
        new(1, false, [OfFloats], OfFloats), // Ceil
        new(1, false, [OfFloats], OfFloats), // Round
        new(1, false, [OfFloats], OfFloats), // Frac
        new(2, false, [OfNumbers, OfNumbers], OfNumbers), // Mod
        new(1, false, [OfNumbers], OfNumbers), // Sign
        new(2, false, [OfFloats, OfFloats], OfFloats), // Pow
        new(1, false, [OfFloats], OfFloats), // Sqrt
        new(1, false, [OfFloats], OfFloats), // Exp
        new(1, false, [OfFloats], OfFloats), // Log
        new(3, false, [OfFloats, OfFloats, OfFloats], OfFloats), // Lerp
        new(3, false, [OfFloats, OfFloats, OfFloats], OfFloats), // Smoothstep
        new(3, false, [OfFloats, [IrType.Float2], [IrType.Float2]], OfFloats), // Remap
        new(2, false, [OfVectors, OfVectors], [IrType.Float]), // Dot
        new(2, false, [[IrType.Float3], [IrType.Float3]], [IrType.Float3]), // Cross
        new(2, false, [OfVectors, OfVectors], [IrType.Float]), // Distance
        new(1, false, [OfFloats], OfFloats), // Saturate
        new(1, false, [[IrType.Float3], [IrType.UInt]], [IrType.Float]), // GradientNoise3D
        new(1, false, [[IrType.Float3], [IrType.UInt], [IrType.Int], [IrType.Float]], [IrType.Float]), // Fbm
        new(1, false, [[IrType.Float3], [IrType.UInt], [IrType.Int], [IrType.Float]], [IrType.Float]), // Turbulence
        new(1, false, [[IrType.Float3], [IrType.UInt], [IrType.Int], [IrType.Float]], [IrType.Float3]), // CurlNoise
        new(2, false, [OfFloats, OfFloats], [IrType.Bool]), // GreaterThan
        new(2, false, [OfFloats, OfFloats], [IrType.Bool]), // LessThan
        new(1, false, [[IrType.Float]], OfValues), // ReadAttributeById
        new(1, false, [[IrType.Float]], [IrType.Bool]), // ReadParticleFound
        new(2, false, [OfFloats, OfFloats], OfFloats), // Ease
        new(1, false, [[IrType.Float3], [IrType.Bool]], OfValues), // WorldField
        new(1, false, [OfValues], OfValues), // WorldFieldOutput
        new(1, false, [[IrType.Float3], [IrType.Bool]], OfValues), // SceneDepth
        new(3, false, [[IrType.Float3], [IrType.Float3], [IrType.Float3]], OfValues), // SceneCollide
        new(1, false, [[IrType.Float], [IrType.Float]], [IrType.Float4]), // PointSetSample
        new(1, false, [[IrType.Float4]], OfValues), // PointSetRead
        new(0, false, [], [IrType.Float]), // PointSetCount
        new(1, false, [OfAny, [IrType.Float4], [IrType.Float4], [IrType.Float4]], OfValues), // DecomposeTransform
        new(1, false, [[IrType.Float]], [IrType.Float]), // EmitEvent
        new(1, false, [OfFloats], OfFloats), // FSin
        new(1, false, [OfFloats], OfFloats), // FCos
        new(1, false, [OfFloats], OfFloats), // FTan
        new(1, false, [OfFloats], OfFloats), // FExp
        new(1, false, [OfFloats], OfFloats), // FLog
        new(2, false, [OfFloats, OfFloats], OfFloats), // FAtan2
        new(2, false, [OfFloats, OfFloats], OfFloats), // FPow
        new(1, false, [OfFloats], OfFloats), // CurveLut
        new(3, false, [OfFloats, OfFloats, OfFloats], OfFloats), // EaseSpeeds
        new(3, false, [OfFloats, OfFloats, OfFloats], OfFloats), // MultiplyThenAdd
        new(3, false, [[IrType.UInt], [IrType.UInt], [IrType.Float2], [IrType.UInt]], [IrType.Float]), // RandomInteger
        new(2, false, [OfMatrices, OfMatrices], OfMatrices), // MatrixMultiply
        new(2, false, [OfMatrices, [IrType.Float3]], [IrType.Float3]), // TransformPoint
        new(2, false, [OfMatrices, [IrType.Float3]], [IrType.Float3]), // TransformDirection
        new(1, false, [OfMatrices], OfMatrices), // MatrixInverse
        new(1, false, [OfMatrices], OfMatrices), // MatrixConvert
        new(4, false, [[IrType.Float3], [IrType.Float3], [IrType.Float3], [IrType.Int]], [IrType.Matrix3x4]), // ComposeTransform
        new(1, false, [[IrType.Quaternion]], [IrType.Quaternion]), // QuaternionNormalize
        new(1, false, [[IrType.Quaternion]], [IrType.Quaternion]), // QuaternionConjugate
        new(1, false, [[IrType.Quaternion]], [IrType.Quaternion]), // QuaternionInverse
        new(2, false, [[IrType.Quaternion], [IrType.Quaternion]], [IrType.Quaternion]), // QuaternionMultiply
        new(1, false, [[IrType.Float3]], [IrType.Quaternion]), // QuaternionFromEuler
        new(1, false, [[IrType.Quaternion]], [IrType.Float3]), // QuaternionToEuler
        new(2, false, [[IrType.Float3], [IrType.Float]], [IrType.Quaternion]), // QuaternionAxisAngle
        new(3, false, [[IrType.Quaternion], [IrType.Quaternion], [IrType.Float]], [IrType.Quaternion]), // QuaternionSlerp
        new(2, false, [[IrType.Quaternion], [IrType.Float3]], [IrType.Float3]), // QuaternionRotateVector
        new(1, false, [[IrType.Quaternion]], [IrType.Matrix3x3]), // QuaternionToMatrix
        new(1, false, [[IrType.Float]], [IrType.Float]), // Tan
        new(1, false, [[IrType.Float]], [IrType.Float]), // Asin
        new(1, false, [[IrType.Float]], [IrType.Float]), // Acos
        new(1, false, [[IrType.Float]], [IrType.Float]), // Atan
        new(1, false, [[IrType.Float]], [IrType.Float]), // Exp2
        new(1, false, [[IrType.Float]], [IrType.Float]), // Log2
        new(1, false, [[IrType.Float]], [IrType.Float]), // Log10
        new(1, false, [[IrType.Float]], [IrType.Float]), // Cbrt
        new(2, false, [[IrType.Float], [IrType.Float]], [IrType.Float]), // Atan2
        new(2, false, [[IrType.Float], [IrType.Float]], [IrType.Float]), // Hypot
        new(1, false, [OfAny], OfAny), // Move
        new(1, false, [[IrType.Float]], OfVectors), // Broadcast
        new(1, false, [OfVectors, [IrType.Float]], OfVectors), // Resize
        new(2, false, [[IrType.Float4], OfVectors], OfVectors), // Mask
        new(1, false, [[IrType.Float]], [IrType.Int]), // FloatToInt32
        new(1, false, [[IrType.Int]], [IrType.Float]), // Int32ToFloat
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4], [IrType.Float4]], OfMatrices), // MatrixCompose
        new(1, false, [OfMatrices], [IrType.Float4]), // MatrixRows
        new(1, false, [OfMatrices], [IrType.Float3]), // MatrixAxes
        new(4, false, [[IrType.Float], [IrType.Float], OfAny, OfAny], OfAny), // SelectAtLimit
        new(0, false, [], [IrType.Float]), // Time
        new(0, false, [], [IrType.Float]), // PhaseTime
        new(0, false, [], [IrType.Int]), // CurrentPhase
        new(0, false, [], [IrType.Float]), // BranchTime
        new(0, false, [[IrType.Float]], [IrType.Float]), // Curve
        new(0, false, [], OfAny), // EnumSelect
        new(0, true, [OfAny], OfAny), // CallParameter
        new(0, true, [OfAny], []), // CallSignal
        new(0, true, [OfAny], OfAny), // Logical
        new(0, false, [], OfAny), // Parameter
        new(0, true, [OfAny], []), // HostRead
        new(0, false, [], [IrType.Float4]), // PictureUv
        new(0, false, [], [IrType.Float4]), // WiredRow
        new(1, false, [[IrType.Float4]], []), // PictureResult
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // MultiplyAdd
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // MultiplyDifference
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Product3
        new(4, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Product4
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Sum
        new(4, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Maximum
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // PowerPositive
        new(0, false, [], [IrType.Float4]), // PixelSize
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // TransformUv
        new(4, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // MoveUv
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // ScrollUv
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // FlipbookUv
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Linear
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Radial
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Ring
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Stripes
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Checker
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Noise
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Curl
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // DistortionRing
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // TextureSample
        new(1, false, [[IrType.Float4]], [IrType.Float4]), // ColorRamp
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Swizzle
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // AlphaMask
        new(4, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // NormalFromHeights
        new(0, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // OutputChannels
        new(0, false, [], [IrType.Float4]), // Particle
        new(0, false, [], [IrType.Float4]), // ParticleParam
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // SpriteFlipbook
        new(1, false, [[IrType.Float4]], [IrType.Float4]), // SpriteFlipbookUv
        new(0, false, [], [IrType.Float4]), // SpriteTime
        new(1, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // DepthFade
        new(1, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // CameraFade
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Tiles
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Shape
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Edge
        new(3, false, [[IrType.Float4], [IrType.Float4], [IrType.Float4]], [IrType.Float4]), // PolarUv
        new(2, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // ExposureCompensation
        new(1, false, [[IrType.Float4]], [IrType.Float4]), // Lines
        new(1, false, [[IrType.Float4], [IrType.Float4]], [IrType.Float4]), // Fresnel
        new(0, false, [[IrType.Float4]], [IrType.Float4]), // SurfaceNormal
        new(0, false, [[IrType.Float4]], [IrType.Float4]), // BendNormal
        new(1, false, [[IrType.Float4]], [IrType.Float4]), // LastPicture
    ];

    private static IrType[] OfFloats => [IrType.Float, IrType.Float2, IrType.Float3, IrType.Float4];
    private static IrType[] OfVectors => [IrType.Float2, IrType.Float3, IrType.Float4];
    private static IrType[] OfNumbers => [IrType.Float, IrType.Float2, IrType.Float3, IrType.Float4, IrType.Int, IrType.UInt];
    private static IrType[] OfValues => [IrType.Float, IrType.Float2, IrType.Float3, IrType.Float4, IrType.Int, IrType.UInt, IrType.Bool];
    private static IrType[] OfMatrices => [IrType.Matrix, IrType.Matrix3x3, IrType.Matrix3x4];
    private static IrType[] OfAny => [IrType.Float, IrType.Float2, IrType.Float3, IrType.Float4, IrType.Int, IrType.UInt, IrType.Bool, IrType.Quaternion, IrType.Matrix, IrType.Matrix3x3, IrType.Matrix3x4];

    /// <summary>What stands in a program of this target and is no instruction of its package.</summary>
    public static class Cpu
    {
        public static readonly IrOperation Constant = new(IrOp.Constant, IrOperation.NoNumber, IrFlags.Constant);
        public static readonly IrOperation Component = new(IrOp.Component, IrOperation.NoNumber, IrFlags.Lane);
        public static readonly IrOperation Parameter = new(IrOp.Parameter, IrOperation.NoNumber, IrFlags.ReadsOutside);
        public static readonly IrOperation HostRead = new(IrOp.HostRead, IrOperation.NoNumber, IrFlags.HasEffect | IrFlags.NoValue);
    }

    /// <summary>What stands in a program of this target and is no instruction of its package.</summary>
    public static class Picture
    {
        public static readonly IrOperation Constant = new(IrOp.Constant, IrOperation.NoNumber, IrFlags.Constant);
        public static readonly IrOperation Uv = new(IrOp.PictureUv, IrOperation.NoNumber, IrFlags.ReadsOutside);
        public static readonly IrOperation Wired = new(IrOp.WiredRow, IrOperation.NoNumber, IrFlags.ReadsOutside);
        public static readonly IrOperation Result = new(IrOp.PictureResult, IrOperation.NoNumber, IrFlags.HasEffect | IrFlags.NoValue);
    }
}
