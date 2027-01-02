// Generated from Converter/Gpu.Nodes/operators.json and Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.
namespace LiberaFx.Converter.Gpu;

/// <summary>The operators of a GPU graph. One that becomes one packet instruction has its number
/// (<see cref="GpuInstructionOpcode"/>); the converter replaces the others before packets.</summary>
public enum GpuOp
{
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
    GreaterThan = 42,
    LessThan = 43,
    /// <summary>One CurveLut instruction (#270) reading the node's table (GpuNode.CurveTable, or Curve baked).</summary>
    FCurve = 44,
    Reroute = 45,
    ReadAttributeById = 46,
    ReadParticleFound = 47,
    Ease = 48,
    /// <summary>World Field (#82 W6-1): a Field of the effect's Field Graph (Resource = Field name, ComponentIndex = output selector, as the CPU World Field) at a simulation-space position; with skip, no search runs and nothing is near. Outputs: GpuWorldFields.</summary>
    WorldField = 54,
    /// <summary>Scene Depth (world-layers.md W7c): the engine's depth of what the camera sees, through the program's SceneDepth slot. Resource = Scene Depth Field name, Value = [thickness]; ComponentIndex 1 inside, 2 distance, 4 surface normal, 7 surface point (as World Field). Outputs: GpuSceneDepth.</summary>
    SceneDepth = 55,
    /// <summary>settings = radius, bounce, friction; ComponentIndex 0 position, 1 velocity, 2 hit. Resource as Scene Depth. Outputs: GpuSceneDepth.</summary>
    SceneCollide = 56,
    /// <summary>Point Sets (docs/design/point-sets-attributes.md): Resource = Point Set name; index &lt; 0 is random, from the particle's Seed. ComponentIndex 0 vertex, 1 surface, Value = [random stream]; curve sets also 2 curve (index = global u), 3 sweep (Value = [duration]), 4 uniform, and the second input = the number of the curve in a set of several (#116). The result is a Location (set * 4 + domain, index, u, v), as on the CPU.</summary>
    PointSetSample = 57,
    /// <summary>ComponentIndex = attribute (0 Position, 1 Normal, 2 Tangent, 3 UV0, 4 UV1, 5 Color, 6 Binormal, 7 Scale) at a Location. Attributes: GpuPointSets.</summary>
    PointSetRead = 58,
    /// <summary>Resource = Point Set name; ComponentIndex 0 points, 1 triangles.</summary>
    PointSetCount = 59,
    /// <summary>Particle Goal (#99, docs/design/particle-goal.md): the acceleration. Lowered to existing math before packets (GpuGoalLowering).</summary>
    Spring = 60,
    /// <summary>Particle Goal (#99): the position; ease = easing type. Lowered before packets (GpuGoalLowering).</summary>
    Arrive = 61,
    /// <summary>Particle Goal (#99): the eased progress 0..1. Lowered before packets (GpuGoalLowering).</summary>
    ArriveProgress = 62,
    /// <summary>#109 (docs/design/scalability.md): Value = the five tier values (Low, Medium, High, Ultra, Cinematic); the result follows the live quality tier. Lowered before packets to the qualityTier uniform and Selects (GpuScalabilityLowering).</summary>
    Scalability = 63,
    /// <summary>#102 (docs/design/morph-colors.md): lerp(startColor, targetColor, saturate(eased progress)). Lowered by GpuGoalLowering like Arrive.</summary>
    ArriveColor = 64,
    /// <summary>#167: settings = radius, bounce, friction; Value = [shape (0 plane, 1 sphere, 2 box), inside (0 or 1)]; ComponentIndex 0 position, 1 velocity, 2 hit (Float). Lowered to existing math before packets (GpuCollideLowering).</summary>
    CollideShape = 65,
    /// <summary>#182: a matrix into position, rotation and scale, as the CPU Decompose Transform (Core/Source/Math/LbTypedRotation.cpp). Authored with one Matrix input; GpuMatrixLowering gives it the four Float4 rows (maxInputs). ComponentIndex (packet aux) = the output, in the CPU node's port order: rotation in degrees (X roll, Y pitch, Z yaw), scale with the reflection sign on X, valid 1 TRS or 0 failure (every output then reads zero, the quaternion identity), quaternion x, y, z, w.</summary>
    DecomposeTransform = 66,
    /// <summary>#182: rows * (v, 1), as on the CPU. Lowered to Dot and Compose before packets (GpuMatrixLowering).</summary>
    TransformPoint = 67,
    /// <summary>#182: rows * (v, 0), as on the CPU. Lowered like Transform Point.</summary>
    TransformDirection = 68,
    /// <summary>#175: when the condition is &gt; 0.5 the particle as it is now (the step's start, after aging, as on the CPU) becomes a GPU Event Points event. The result is 0 and unused.</summary>
    EmitEvent = 69,
    /// <summary>#144 Fast math (FSin to FPow; LiberaMath.lsl LiberaMathF*, Core LbFastMath): less accurate, faster, deterministic. Float lanes; a nonfinite input or result gives zero, as Exp, Log and Pow.</summary>
    FSin = 70,
    FCos = 71,
    FTan = 72,
    FExp = 73,
    FLog = 74,
    FAtan2 = 75,
    FPow = 76,
    /// <summary>#359: the same card as the CPU node And; the converter replaces it with Selects (GpuLogicLowering), as the other three.</summary>
    And = 78,
    /// <summary>#359: the CPU node Or.</summary>
    Or = 79,
    /// <summary>#359: the CPU node Xor.</summary>
    Xor = 80,
    /// <summary>#359: the CPU node Not.</summary>
    Not = 81,
    /// <summary>#359: the CPU node Select. ComponentIndex 1 wraps a number out of range. The converter replaces it with the instruction Select (GpuLogicLowering).</summary>
    Choose = 82,
    /// <summary>#359: the CPU node Variable. Attribute is its name, Value the initial value. The converter replaces the three with a hidden attribute (GpuVariables).</summary>
    Variable = 83,
    /// <summary>#359: the CPU node Read Variable: the value at the start of the step.</summary>
    ReadVariable = 84,
    /// <summary>#359: the CPU node Set Variable, with a condition where that one has a Signal. Nothing reads its result.</summary>
    SetVariable = 85,
    /// <summary>#360: a Graph Group in a kernel. Attribute is its node in the GPU Particle's graph, GroupPins the pin of each input. The converter puts its nodes here (GpuKernelGroups).</summary>
    Group = 86,
    /// <summary>#360: one output pin of a Graph Group: Attribute names the pin. It is drawn on the card of its group.</summary>
    GroupOutput = 87,
    /// <summary>#448: the shape Speeds of the Ease node.</summary>
    EaseSpeeds = 88,
    /// <summary>#395: A * B + C, one instruction for the node Mad. No pass makes it from Mul and Add.</summary>
    Mad = 89,
    RandomInteger = 90,
}

public static partial class GpuOperationRegistry
{
    // In the order of operators.json, which the editor's palette shows.
    private static GpuOperationDescriptor[] BuiltIn() =>
    [
        Op(GpuOp.Constant, "libera.nodes.gpu/Constant", "Constant", "constant", 0, 0, TypePolicy.Literal,
            [], []),
        Op(GpuOp.ReadAttribute, "libera.nodes.gpu/ReadAttribute", "ReadAttribute", "readattribute", 0, 0, TypePolicy.Attribute,
            [], []),
        Op(GpuOp.ReadUniform, "libera.nodes.gpu/ReadUniform", "ReadUniform", "readuniform", 0, 0, TypePolicy.Uniform,
            [], []),
        Op(GpuOp.Add, "libera.nodes.gpu/Add", "Add", "add", 2, 2, TypePolicy.ArithmeticBroadcast,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1)], []),
        Op(GpuOp.Sub, "libera.nodes.gpu/Sub", "Sub", "sub", 2, 2, TypePolicy.ArithmeticBroadcast,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1)], []),
        Op(GpuOp.Mul, "libera.nodes.gpu/Mul", "Mul", "mul", 2, 2, TypePolicy.ArithmeticBroadcast,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1)], []),
        Op(GpuOp.Div, "libera.nodes.gpu/Div", "Div", "div", 2, 2, TypePolicy.ArithmeticBroadcast,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1)], []),
        Op(GpuOp.Min, "libera.nodes.gpu/Min", "Min", "min", 2, 2, TypePolicy.ArithmeticBroadcast,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1)], []),
        Op(GpuOp.Max, "libera.nodes.gpu/Max", "Max", "max", 2, 2, TypePolicy.ArithmeticBroadcast,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1)], []),
        Op(GpuOp.Clamp, "libera.nodes.gpu/Clamp", "Clamp", "clamp", 3, 3, TypePolicy.ArithmeticBroadcast,
            [In("value", GpuType.Float, 0), In("minimum", GpuType.Float, 0), In("maximum", GpuType.Float, 1)], []),
        Op(GpuOp.Sin, "libera.nodes.gpu/Sin", "Sin", "sin", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Cos, "libera.nodes.gpu/Cos", "Cos", "cos", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Normalize, "libera.nodes.gpu/Normalize", "Normalize", "normalize", 1, 1, TypePolicy.VectorUnary,
            [In("value", GpuType.Float3, 0)], []),
        Op(GpuOp.Length, "libera.nodes.gpu/Length", "Length", "length", 1, 1, TypePolicy.Length,
            [In("value", GpuType.Float3, 0)], [new("result", GpuType.Float)]),
        Op(GpuOp.Compose, "libera.nodes.gpu/Compose", "Compose", "compose", 2, 4, TypePolicy.Compose,
            [In("x", GpuType.Float, 0), In("y", GpuType.Float, 0), In("z", GpuType.Float, 0), In("w", GpuType.Float, 0)], []),
        Op(GpuOp.Select, "libera.nodes.gpu/Select", "Select", "select", 3, 3, TypePolicy.Select,
            [In("condition", GpuType.Bool, 0), In("trueValue", GpuType.Float, 0), In("falseValue", GpuType.Float, 0)], []),
        Op(GpuOp.Random, "libera.nodes.gpu/Random", "Random", "random", 1, 3, TypePolicy.Random,
            [In("seed", GpuType.UInt, 0), In("sampleIndex", GpuType.UInt, 0, optional: true), In("stream", GpuType.UInt, 0, optional: true)], [new("result", GpuType.Float)]),
        Op(GpuOp.RandomInteger, "libera.nodes.gpu/RandomInteger", "Random Integer", "randominteger", 3, 4, TypePolicy.RandomInteger,
            [In("seed", GpuType.UInt, 0), In("sampleIndex", GpuType.UInt, 0), In("range", GpuType.Float2, 0), In("stream", GpuType.UInt, 0, optional: true)], [new("result", GpuType.Float)]),
        Op(GpuOp.Component, "libera.nodes.gpu/Component", "Component", "component", 1, 1, TypePolicy.Component,
            [In("value", GpuType.Float3, 0)], [new("result", GpuType.Float)]),
        Op(GpuOp.Abs, "libera.nodes.gpu/Abs", "Abs", "abs", 1, 1, TypePolicy.NumericUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Floor, "libera.nodes.gpu/Floor", "Floor", "floor", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Ceil, "libera.nodes.gpu/Ceil", "Ceil", "ceil", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Round, "libera.nodes.gpu/Round", "Round", "round", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Frac, "libera.nodes.gpu/Frac", "Frac", "frac", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Mod, "libera.nodes.gpu/Mod", "Mod", "mod", 2, 2, TypePolicy.ArithmeticBroadcast,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1)], []),
        Op(GpuOp.Sign, "libera.nodes.gpu/Sign", "Sign", "sign", 1, 1, TypePolicy.NumericUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Pow, "libera.nodes.gpu/Pow", "Pow", "pow", 2, 2, TypePolicy.FloatBroadcast,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1)], []),
        Op(GpuOp.Sqrt, "libera.nodes.gpu/Sqrt", "Sqrt", "sqrt", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Exp, "libera.nodes.gpu/Exp", "Exp", "exp", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Log, "libera.nodes.gpu/Log", "Log", "log", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Lerp, "libera.nodes.gpu/Lerp", "Lerp", "lerp", 3, 3, TypePolicy.FloatBroadcast,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1), In("amount", GpuType.Float, 0.5)], []),
        Op(GpuOp.Smoothstep, "libera.nodes.gpu/Smoothstep", "Smoothstep", "smoothstep", 3, 3, TypePolicy.FloatBroadcast,
            [In("edge0", GpuType.Float, 0), In("edge1", GpuType.Float, 1), In("value", GpuType.Float, 0.5)], []),
        Op(GpuOp.Remap, "libera.nodes.gpu/Remap", "Remap", "remap", 3, 3, TypePolicy.Remap,
            [In("value", GpuType.Float, 0), In("sourceRange", GpuType.Float2, [0, 1]), In("targetRange", GpuType.Float2, [0, 1])], []),
        Op(GpuOp.Dot, "libera.nodes.gpu/Dot", "Dot", "dot", 2, 2, TypePolicy.Dot,
            [In("a", GpuType.Float3, 0), In("b", GpuType.Float3, 0)], [new("result", GpuType.Float)]),
        Op(GpuOp.Cross, "libera.nodes.gpu/Cross", "Cross", "cross", 2, 2, TypePolicy.Cross,
            [In("a", GpuType.Float3, 0), In("b", GpuType.Float3, 0)], [new("result", GpuType.Float3)]),
        Op(GpuOp.Distance, "libera.nodes.gpu/Distance", "Distance", "distance", 2, 2, TypePolicy.Distance,
            [In("a", GpuType.Float3, 0), In("b", GpuType.Float3, 0)], [new("result", GpuType.Float)]),
        Op(GpuOp.Saturate, "libera.nodes.gpu/Saturate", "Saturate", "saturate", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.GradientNoise3D, "libera.nodes.gpu/GradientNoise3D", "Gradient Noise 3D", "gradientnoise3d", 2, 2, TypePolicy.GradientNoise,
            [In("position", GpuType.Float3, 0), In("seed", GpuType.UInt, 0, optional: true)], [new("result", GpuType.Float)]),
        Op(GpuOp.Fbm, "libera.nodes.gpu/Fbm", "FBM", "fbm", 4, 4, TypePolicy.FractalNoise,
            [In("position", GpuType.Float3, 0), In("seed", GpuType.UInt, 0, optional: true), In("octaves", GpuType.Int, 4, optional: true, min: 1, max: 8), In("gain", GpuType.Float, 0.5, optional: true, min: 0, max: 1)], [new("result", GpuType.Float)]),
        Op(GpuOp.Turbulence, "libera.nodes.gpu/Turbulence", "Turbulence", "turbulence", 4, 4, TypePolicy.FractalNoise,
            [In("position", GpuType.Float3, 0), In("seed", GpuType.UInt, 0, optional: true), In("octaves", GpuType.Int, 4, optional: true, min: 1, max: 8), In("gain", GpuType.Float, 0.5, optional: true, min: 0, max: 1)], [new("result", GpuType.Float)]),
        Op(GpuOp.CurlNoise, "libera.nodes.gpu/CurlNoise", "Curl Noise", "curlnoise", 4, 4, TypePolicy.FractalNoise,
            [In("position", GpuType.Float3, 0), In("seed", GpuType.UInt, 0, optional: true), In("octaves", GpuType.Int, 4, optional: true, min: 1, max: 8), In("gain", GpuType.Float, 0.5, optional: true, min: 0, max: 1)], [new("result", GpuType.Float3)]),
        Op(GpuOp.GreaterThan, "libera.nodes.gpu/GreaterThan", "GreaterThan", "greaterthan", 2, 2, TypePolicy.ScalarComparison,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1)], [new("result", GpuType.Bool)]),
        Op(GpuOp.LessThan, "libera.nodes.gpu/LessThan", "LessThan", "lessthan", 2, 2, TypePolicy.ScalarComparison,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1)], [new("result", GpuType.Bool)]),
        Op(GpuOp.FCurve, "libera.nodes.gpu/FCurve", "F-Curve", "fcurve", 1, 1, TypePolicy.FloatBroadcast,
            [In("time", GpuType.Float, 0)], []),
        Op(GpuOp.Reroute, "libera.nodes.gpu/Reroute", "Reroute", "reroute", 1, 1, TypePolicy.Identity,
            [In("in0", GpuType.Float, 0)], []),
        Op(GpuOp.ReadAttributeById, "libera.nodes.gpu/ReadAttributeById", "Read By ID", "readattributebyid", 1, 1, TypePolicy.ReadById,
            [In("id", GpuType.Float, 0)], []),
        Op(GpuOp.ReadParticleFound, "libera.nodes.gpu/ReadParticleFound", "Exists By ID", "readparticlefound", 1, 1, TypePolicy.ReadByIdFound,
            [In("id", GpuType.Float, 0)], [new("result", GpuType.Bool)]),
        Op(GpuOp.Ease, "libera.nodes.gpu/Ease", "Ease", "ease", 2, 2, TypePolicy.FloatBroadcast,
            [In("t", GpuType.Float, 0), In("type", GpuType.Float, 0)], []),
        Op(GpuOp.EaseSpeeds, "libera.nodes.gpu/EaseSpeeds", "Ease with Speeds", "easespeeds", 3, 3, TypePolicy.FloatBroadcast,
            [In("t", GpuType.Float, 0), In("startSpeed", GpuType.Float, 0), In("endSpeed", GpuType.Float, 0)], []),
        Op(GpuOp.Mad, "libera.nodes.gpu/Mad", "Multiply, then Add", "mad", 3, 3, TypePolicy.FloatBroadcast,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1), In("c", GpuType.Float, 0)], []),
        Op(GpuOp.FSin, "libera.nodes.gpu/FSin", "FSin", "fsin", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.FCos, "libera.nodes.gpu/FCos", "FCos", "fcos", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.FTan, "libera.nodes.gpu/FTan", "FTan", "ftan", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.FExp, "libera.nodes.gpu/FExp", "FExp", "fexp", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.FLog, "libera.nodes.gpu/FLog", "FLog", "flog", 1, 1, TypePolicy.FloatUnary,
            [In("value", GpuType.Float, 0)], []),
        Op(GpuOp.FAtan2, "libera.nodes.gpu/FAtan2", "FAtan2", "fatan2", 2, 2, TypePolicy.FloatBroadcast,
            [In("y", GpuType.Float, 0), In("x", GpuType.Float, 1)], []),
        Op(GpuOp.FPow, "libera.nodes.gpu/FPow", "FPow", "fpow", 2, 2, TypePolicy.FloatBroadcast,
            [In("a", GpuType.Float, 0), In("b", GpuType.Float, 1)], []),
        Op(GpuOp.WorldField, "libera.nodes.gpu/WorldField", "World Field", "worldField", 1, 2, TypePolicy.WorldField,
            [In("in0", GpuType.Float3, 0), In("skip", GpuType.Bool, 0, optional: true)], []),
        Op(GpuOp.SceneDepth, "libera.nodes.gpu/SceneDepth", "Scene Depth", "sceneDepth", 1, 2, TypePolicy.SceneDepth,
            [In("position", GpuType.Float3, 0), In("skip", GpuType.Bool, 0, optional: true)], []),
        Op(GpuOp.SceneCollide, "libera.nodes.gpu/SceneCollide", "Collide", "collide", 3, 3, TypePolicy.SceneCollide,
            [In("position", GpuType.Float3, 0), In("velocity", GpuType.Float3, 0), In("settings", GpuType.Float3, [0.05, 0.5, 0.1])], []),
        Op(GpuOp.PointSetSample, "libera.nodes.gpu/PointSetSample", "Point Set Sample", "pointSetSample", 1, 2, TypePolicy.PointSetSample,
            [In("index", GpuType.Float, -1), In("curve", GpuType.Float, 0, optional: true)], [new("result", GpuType.Float4)]),
        Op(GpuOp.PointSetRead, "libera.nodes.gpu/PointSetRead", "Read Point Attributes", "pointSetRead", 1, 1, TypePolicy.PointSetRead,
            [In("location", GpuType.Float4, 0)], []),
        Op(GpuOp.PointSetCount, "libera.nodes.gpu/PointSetCount", "Point Set Info", "pointSetCount", 0, 0, TypePolicy.PointSetCount,
            [], [new("result", GpuType.Float)]),
        Op(GpuOp.EmitEvent, "libera.nodes.gpu/EmitEvent", "Emit Event", "emitEvent", 1, 1, TypePolicy.EmitEvent,
            [In("condition", GpuType.Float, 1)], [new("result", GpuType.Float)]),
        Op(GpuOp.Spring, "libera.nodes.gpu/Spring", "Spring", "spring", 5, 5, TypePolicy.Spring,
            [In("position", GpuType.Float3, 0), In("velocity", GpuType.Float3, 0), In("target", GpuType.Float3, 0), In("stiffness", GpuType.Float, 20, min: 0), In("dampingRatio", GpuType.Float, 1, min: 0)], [new("result", GpuType.Float3)]),
        Op(GpuOp.Arrive, "libera.nodes.gpu/Arrive", "Arrive", "arrive", 5, 5, TypePolicy.Arrive,
            [In("start", GpuType.Float3, 0), In("target", GpuType.Float3, 0), In("time", GpuType.Float, 0), In("arrivalTime", GpuType.Float, 1, min: 0), In("ease", GpuType.Float, 0)], [new("result", GpuType.Float3)]),
        Op(GpuOp.ArriveProgress, "libera.nodes.gpu/ArriveProgress", "Arrive Progress", "arriveProgress", 3, 3, TypePolicy.ArriveProgress,
            [In("time", GpuType.Float, 0), In("arrivalTime", GpuType.Float, 1, min: 0), In("ease", GpuType.Float, 0)], [new("result", GpuType.Float)]),
        Op(GpuOp.Scalability, "libera.nodes.gpu/Scalability", "Scalability", "scalability", 0, 0, TypePolicy.Scalability,
            [], [new("result", GpuType.Float)]),
        Op(GpuOp.ArriveColor, "libera.nodes.gpu/ArriveColor", "Arrive Color", "arriveColor", 5, 5, TypePolicy.ArriveColor,
            [In("startColor", GpuType.Float4, 1), In("targetColor", GpuType.Float4, 1), In("time", GpuType.Float, 0), In("arrivalTime", GpuType.Float, 1, min: 0), In("ease", GpuType.Float, 0)], [new("result", GpuType.Float4)]),
        Op(GpuOp.CollideShape, "libera.nodes.gpu/CollideShape", "Collide Shape", "collideShape", 5, 5, TypePolicy.CollideShape,
            [In("position", GpuType.Float3, 0), In("velocity", GpuType.Float3, 0), In("settings", GpuType.Float3, [0.05, 0.5, 0.1]), In("center", GpuType.Float3, 0), In("size", GpuType.Float3, [0, 1, 0])], []),
        Op(GpuOp.DecomposeTransform, "libera.nodes.gpu/DecomposeTransform", "Decompose Transform", "decompose", 1, 4, TypePolicy.Decompose,
            [In("matrix", GpuType.Matrix, [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1])], DecomposeTransformOutputs()),
        Op(GpuOp.TransformPoint, "libera.nodes.gpu/TransformPoint", "Transform Point", "transformPoint", 2, 2, TypePolicy.MatrixTransform,
            [In("matrix", GpuType.Matrix, [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]), In("point", GpuType.Float3, 0)], [new("result", GpuType.Float3)]),
        Op(GpuOp.TransformDirection, "libera.nodes.gpu/TransformDirection", "Transform Direction", "transformDirection", 2, 2, TypePolicy.MatrixTransform,
            [In("matrix", GpuType.Matrix, [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]), In("direction", GpuType.Float3, 0)], [new("result", GpuType.Float3)]),
        Op(GpuOp.And, "libera.nodes.gpu/And", "And", "and", 2, 16, TypePolicy.Logic,
            [In("in0", GpuType.Bool, 1), In("in1", GpuType.Bool, 1), In("in2", GpuType.Bool, 1), In("in3", GpuType.Bool, 1), In("in4", GpuType.Bool, 1), In("in5", GpuType.Bool, 1), In("in6", GpuType.Bool, 1), In("in7", GpuType.Bool, 1), In("in8", GpuType.Bool, 1), In("in9", GpuType.Bool, 1), In("in10", GpuType.Bool, 1), In("in11", GpuType.Bool, 1), In("in12", GpuType.Bool, 1), In("in13", GpuType.Bool, 1), In("in14", GpuType.Bool, 1), In("in15", GpuType.Bool, 1)], [new("result", GpuType.Bool)], grows: true),
        Op(GpuOp.Or, "libera.nodes.gpu/Or", "Or", "or", 2, 16, TypePolicy.Logic,
            [In("in0", GpuType.Bool, 0), In("in1", GpuType.Bool, 0), In("in2", GpuType.Bool, 0), In("in3", GpuType.Bool, 0), In("in4", GpuType.Bool, 0), In("in5", GpuType.Bool, 0), In("in6", GpuType.Bool, 0), In("in7", GpuType.Bool, 0), In("in8", GpuType.Bool, 0), In("in9", GpuType.Bool, 0), In("in10", GpuType.Bool, 0), In("in11", GpuType.Bool, 0), In("in12", GpuType.Bool, 0), In("in13", GpuType.Bool, 0), In("in14", GpuType.Bool, 0), In("in15", GpuType.Bool, 0)], [new("result", GpuType.Bool)], grows: true),
        Op(GpuOp.Xor, "libera.nodes.gpu/Xor", "Xor", "xor", 2, 16, TypePolicy.Logic,
            [In("in0", GpuType.Bool, 0), In("in1", GpuType.Bool, 0), In("in2", GpuType.Bool, 0), In("in3", GpuType.Bool, 0), In("in4", GpuType.Bool, 0), In("in5", GpuType.Bool, 0), In("in6", GpuType.Bool, 0), In("in7", GpuType.Bool, 0), In("in8", GpuType.Bool, 0), In("in9", GpuType.Bool, 0), In("in10", GpuType.Bool, 0), In("in11", GpuType.Bool, 0), In("in12", GpuType.Bool, 0), In("in13", GpuType.Bool, 0), In("in14", GpuType.Bool, 0), In("in15", GpuType.Bool, 0)], [new("result", GpuType.Bool)], grows: true),
        Op(GpuOp.Not, "libera.nodes.gpu/Not", "Not", "not", 1, 1, TypePolicy.Logic,
            [In("in0", GpuType.Bool, 0)], [new("result", GpuType.Bool)]),
        Op(GpuOp.Choose, "libera.nodes.gpu/Choose", "Select", "choose", 3, 17, TypePolicy.Choose,
            [In("index", GpuType.Float, 0), In("in0", GpuType.Float, 0), In("in1", GpuType.Float, 0), In("in2", GpuType.Float, 0), In("in3", GpuType.Float, 0), In("in4", GpuType.Float, 0), In("in5", GpuType.Float, 0), In("in6", GpuType.Float, 0), In("in7", GpuType.Float, 0), In("in8", GpuType.Float, 0), In("in9", GpuType.Float, 0), In("in10", GpuType.Float, 0), In("in11", GpuType.Float, 0), In("in12", GpuType.Float, 0), In("in13", GpuType.Float, 0), In("in14", GpuType.Float, 0), In("in15", GpuType.Float, 0)], [], grows: true),
        Op(GpuOp.Variable, "libera.nodes.gpu/Variable", "Variable", "variable", 0, 0, TypePolicy.Variable,
            [], []),
        Op(GpuOp.ReadVariable, "libera.nodes.gpu/ReadVariable", "Read Variable", "read", 0, 0, TypePolicy.Variable,
            [], []),
        Op(GpuOp.SetVariable, "libera.nodes.gpu/SetVariable", "Set Variable", "set", 2, 2, TypePolicy.Variable,
            [In("condition", GpuType.Bool, 1), In("value", GpuType.Float, 0)], []),
        Op(GpuOp.Group, "libera.nodes.gpu/Group", "Graph Group", "group", 0, 64, TypePolicy.Group,
            [], []),
        Op(GpuOp.GroupOutput, "libera.nodes.gpu/GroupOutput", "Group Output", "groupoutput", 1, 1, TypePolicy.Group,
            [In("group", GpuType.Float, 0)], []),
    ];
    private static GpuOutputDescriptor[] DecomposeTransformOutputs() => [new("position", GpuType.Float3), new("rotation", GpuType.Float3), new("scale", GpuType.Float3), new("valid", GpuType.Float), new("quaternion", GpuType.Float4)];

    /// <summary>Whether a GPU Render Graph may use the operator. Without the descriptors: every sprite asks.</summary>
    public static bool InRenderGraph(GpuOp op) => op is
        GpuOp.Constant or
        GpuOp.ReadAttribute or
        GpuOp.ReadUniform or
        GpuOp.Add or
        GpuOp.Sub or
        GpuOp.Mul or
        GpuOp.Div or
        GpuOp.Sin or
        GpuOp.Cos or
        GpuOp.Clamp or
        GpuOp.Min or
        GpuOp.Max or
        GpuOp.Normalize or
        GpuOp.Length or
        GpuOp.Compose or
        GpuOp.Select or
        GpuOp.Random or
        GpuOp.Component or
        GpuOp.Abs or
        GpuOp.Floor or
        GpuOp.Ceil or
        GpuOp.Round or
        GpuOp.Frac or
        GpuOp.Mod or
        GpuOp.Sign or
        GpuOp.Pow or
        GpuOp.Sqrt or
        GpuOp.Exp or
        GpuOp.Log or
        GpuOp.Lerp or
        GpuOp.Smoothstep or
        GpuOp.Dot or
        GpuOp.Cross or
        GpuOp.Distance or
        GpuOp.Saturate or
        GpuOp.GradientNoise3D or
        GpuOp.Fbm or
        GpuOp.Turbulence or
        GpuOp.CurlNoise or
        GpuOp.GreaterThan or
        GpuOp.LessThan or
        GpuOp.FCurve or
        GpuOp.Ease or
        GpuOp.DecomposeTransform or
        GpuOp.FSin or
        GpuOp.FCos or
        GpuOp.FTan or
        GpuOp.FExp or
        GpuOp.FLog or
        GpuOp.FAtan2 or
        GpuOp.FPow or
        GpuOp.EaseSpeeds or
        GpuOp.Mad or
        GpuOp.RandomInteger;

    /// <summary>The nodes of a GPU Render Graph that are one operator: kind, operator, the input ports it takes.</summary>
    public static (string Node, GpuOp Op, string[] Inputs)[] RenderNodes() =>
    [
        ("Add", GpuOp.Add, ["a", "b"]),
        ("AddVector2", GpuOp.Add, ["a", "b"]),
        ("AddVector3", GpuOp.Add, ["a", "b"]),
        ("AddVector4", GpuOp.Add, ["a", "b"]),
        ("Subtract", GpuOp.Sub, ["a", "b"]),
        ("SubtractVector2", GpuOp.Sub, ["a", "b"]),
        ("SubtractVector3", GpuOp.Sub, ["a", "b"]),
        ("SubtractVector4", GpuOp.Sub, ["a", "b"]),
        ("Multiply", GpuOp.Mul, ["a", "b"]),
        ("MultiplyVector2", GpuOp.Mul, ["a", "b"]),
        ("MultiplyVector3", GpuOp.Mul, ["a", "b"]),
        ("MultiplyVector4", GpuOp.Mul, ["a", "b"]),
        ("Divide", GpuOp.Div, ["a", "b"]),
        ("DivideVector2", GpuOp.Div, ["a", "b"]),
        ("DivideVector3", GpuOp.Div, ["a", "b"]),
        ("DivideVector4", GpuOp.Div, ["a", "b"]),
        ("Min", GpuOp.Min, ["a", "b"]),
        ("MinVector2", GpuOp.Min, ["a", "b"]),
        ("MinVector3", GpuOp.Min, ["a", "b"]),
        ("MinVector4", GpuOp.Min, ["a", "b"]),
        ("Max", GpuOp.Max, ["a", "b"]),
        ("MaxVector2", GpuOp.Max, ["a", "b"]),
        ("MaxVector3", GpuOp.Max, ["a", "b"]),
        ("MaxVector4", GpuOp.Max, ["a", "b"]),
        ("Clamp", GpuOp.Clamp, ["a", "b", "c"]),
        ("Sin", GpuOp.Sin, ["a"]),
        ("Cos", GpuOp.Cos, ["a"]),
        ("NormalizeVector2", GpuOp.Normalize, ["a"]),
        ("NormalizeVector3", GpuOp.Normalize, ["a"]),
        ("NormalizeVector4", GpuOp.Normalize, ["a"]),
        ("LengthVector2", GpuOp.Length, ["a"]),
        ("LengthVector3", GpuOp.Length, ["a"]),
        ("LengthVector4", GpuOp.Length, ["a"]),
        ("ComposeVector4", GpuOp.Compose, ["r", "g", "b", "a"]),
        ("Abs", GpuOp.Abs, ["a"]),
        ("AbsVector2", GpuOp.Abs, ["a"]),
        ("AbsVector3", GpuOp.Abs, ["a"]),
        ("AbsVector4", GpuOp.Abs, ["a"]),
        ("Ceil", GpuOp.Ceil, ["a"]),
        ("Round", GpuOp.Round, ["a"]),
        ("Fraction", GpuOp.Frac, ["a"]),
        ("Modulo", GpuOp.Mod, ["a", "b"]),
        ("Sign", GpuOp.Sign, ["a"]),
        ("Pow", GpuOp.Pow, ["a", "b"]),
        ("Sqrt", GpuOp.Sqrt, ["a"]),
        ("Exp", GpuOp.Exp, ["a"]),
        ("Log", GpuOp.Log, ["a"]),
        ("Lerp", GpuOp.Lerp, ["a", "b", "c"]),
        ("LerpVector2", GpuOp.Lerp, ["a", "b", "c"]),
        ("LerpVector3", GpuOp.Lerp, ["a", "b", "c"]),
        ("LerpVector4", GpuOp.Lerp, ["a", "b", "c"]),
        ("Smoothstep", GpuOp.Smoothstep, ["b", "c", "a"]),
        ("DotVector2", GpuOp.Dot, ["a", "b"]),
        ("DotVector3", GpuOp.Dot, ["a", "b"]),
        ("DotVector4", GpuOp.Dot, ["a", "b"]),
        ("CrossVector3", GpuOp.Cross, ["a", "b"]),
        ("Saturate", GpuOp.Saturate, ["a"]),
        ("Mad", GpuOp.Mad, ["a", "b", "c"]),
        ("MathRuntimeFastSin", GpuOp.FSin, ["a"]),
        ("MathRuntimeFastCos", GpuOp.FCos, ["a"]),
        ("MathRuntimeFastTan", GpuOp.FTan, ["a"]),
        ("MathRuntimeFastExp", GpuOp.FExp, ["a"]),
        ("MathRuntimeFastLog", GpuOp.FLog, ["a"]),
        ("MathRuntimeFastATan2", GpuOp.FAtan2, ["a", "b"]),
        ("ATan2", GpuOp.FAtan2, ["a", "b"]),
        ("MathRuntimeFastPow", GpuOp.FPow, ["a", "b"]),
    ];
}
