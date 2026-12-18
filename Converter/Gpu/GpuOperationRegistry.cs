using System.Collections.ObjectModel;

namespace LiberaFx.Converter.Gpu;

public enum TypePolicy
{
    Literal, Attribute, Uniform, ArithmeticBroadcast, FloatUnary, VectorUnary, Length, Compose, Select, Random, Component,
    NumericUnary, FloatBroadcast, Dot, Cross, Distance, Remap, GradientNoise, FractalNoise, FlowMapSample, ScalarComparison, Identity,
    ReadById, ReadByIdFound, EmitterShape, FieldSample, WorldField, SceneDepth, SceneCollide,
    PointSetSample, PointSetRead, PointSetCount, Spring, Arrive, ArriveProgress, Scalability, ArriveColor, CollideShape,
    // #182: Decompose Transform (Matrix, or its four Float4 rows once lowered) and Transform Point / Direction (Matrix, Float3).
    Decompose, MatrixTransform,
    // #175 Emit Event (one Float condition).
    EmitEvent
}
public sealed record GpuInputDescriptor(string Id, GpuType DefaultType, IReadOnlyList<double> DefaultValue,
    bool OptionalInDsl = false, double? Minimum = null, double? Maximum = null);
public sealed record GpuOperationDescriptor([property: System.Text.Json.Serialization.JsonConverter(typeof(GpuOpJsonConverter))] GpuOp Op, int MinInputs, int MaxInputs, TypePolicy Policy)
{
    public string DisplayName { get; init; } = "";
    public string DslName { get; init; } = "";
    public IReadOnlyList<GpuInputDescriptor> Inputs { get; init; } = [];
}
public static class GpuOperationRegistry
{
    private static GpuInputDescriptor Input(string id, GpuType t, double value = 0, bool optional = false, double? min = null, double? max = null)
        => new(id, t, Array.AsReadOnly(t == GpuType.Matrix ? IdentityMatrix.ToArray() : Enumerable.Repeat(value, Components(t)).ToArray()), optional, min, max);

    /// <summary>#182: the value of an unconnected Matrix input, row-major (rows 0..3), as an unconnected CPU matrix.</summary>
    public static IReadOnlyList<double> IdentityMatrix { get; } = Array.AsReadOnly(new double[] { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 });

    /// <summary>#182: Decompose Transform outputs (ComponentIndex), in the CPU node's port order: position, rotation (degrees), scale, valid, quaternion.</summary>
    public static IReadOnlyList<string> DecomposeOutputs { get; } = Array.AsReadOnly(new[] { "position", "rotation", "scale", "valid", "quaternion" });

    /// <summary>The result type of a Decompose Transform output.</summary>
    public static GpuType DecomposeType(int selector) => selector switch { 4 => GpuType.Float4, 3 => GpuType.Float, _ => GpuType.Float3 };
    private static GpuOperationDescriptor Describe(GpuOperationDescriptor d)
    {
        var inputs = d.Policy switch
        {
            TypePolicy.GradientNoise => new[] { Input("position", GpuType.Float3), Input("seed", GpuType.UInt, optional: true) },
            TypePolicy.FractalNoise => new[] { Input("position",GpuType.Float3),Input("seed",GpuType.UInt,optional:true),
                Input("octaves",GpuType.Int,4,true,1,8),Input("gain",GpuType.Float,0.5,true,0,1) },
            TypePolicy.FlowMapSample => new[] { Input("coordinates", GpuType.Float2) },
            TypePolicy.FieldSample or TypePolicy.SceneDepth => new[] { Input("position", GpuType.Float3) },
            TypePolicy.PointSetSample => new[] { Input("index", GpuType.Float, -1) },
            TypePolicy.PointSetRead => new[] { Input("location", GpuType.Float4) },
            TypePolicy.PointSetCount or TypePolicy.Scalability => Array.Empty<GpuInputDescriptor>(),
            TypePolicy.EmitEvent => new[] { Input("condition", GpuType.Float, 1) },
            TypePolicy.SceneCollide => new[] { Input("position", GpuType.Float3), Input("velocity", GpuType.Float3),
                new GpuInputDescriptor("settings", GpuType.Float3, Array.AsReadOnly(new double[] { 0.05, 0.5, 0.1 })) },
            TypePolicy.CollideShape => new[] { Input("position", GpuType.Float3), Input("velocity", GpuType.Float3),
                new GpuInputDescriptor("settings", GpuType.Float3, Array.AsReadOnly(new double[] { 0.05, 0.5, 0.1 })),
                Input("center", GpuType.Float3), new GpuInputDescriptor("size", GpuType.Float3, Array.AsReadOnly(new double[] { 0, 1, 0 })) },
            TypePolicy.ArithmeticBroadcast or TypePolicy.ScalarComparison => new[] { Input("a", GpuType.Float), Input("b", GpuType.Float, 1) },
            TypePolicy.Remap => new[] { Input("value",GpuType.Float),new GpuInputDescriptor("sourceRange",GpuType.Float2,Array.AsReadOnly(new double[] {0,1})),
                new GpuInputDescriptor("targetRange",GpuType.Float2,Array.AsReadOnly(new double[] {0,1})) },
            TypePolicy.Cross => new[] { Input("a", GpuType.Float3), Input("b", GpuType.Float3) },
            TypePolicy.Dot or TypePolicy.Distance => new[] { Input("a", GpuType.Float3), Input("b", GpuType.Float3) },
            TypePolicy.VectorUnary or TypePolicy.Length or TypePolicy.Component => new[] { Input("value", GpuType.Float3) },
            // #213: random(seed, sampleIndex, stream), the shared rule (GpuRandom); unconnected inputs are 0.
            TypePolicy.Random => new[] { Input("seed", GpuType.UInt), Input("sampleIndex", GpuType.UInt, optional: true),
                Input("stream", GpuType.UInt, optional: true) },
            TypePolicy.Select => new[] { Input("condition", GpuType.Bool), Input("trueValue", GpuType.Float), Input("falseValue", GpuType.Float) },
            TypePolicy.Compose => Enumerable.Range(0, d.MaxInputs)
                .Select(i => Input(new[] { "x", "y", "z", "w" }[i], GpuType.Float)).ToArray(),
            TypePolicy.FloatUnary or TypePolicy.NumericUnary => new[] { Input("value", GpuType.Float) },
            TypePolicy.ReadById or TypePolicy.ReadByIdFound => new[] { Input("id", GpuType.Float) },
            TypePolicy.Decompose => new[] { Input("matrix", GpuType.Matrix) },
            TypePolicy.MatrixTransform => new[] { Input("matrix", GpuType.Matrix), Input(d.Op == GpuOp.TransformPoint ? "point" : "direction", GpuType.Float3) },
            // Particle Goal (#99): unconnected inputs are constants like every op; the editor wires the particle's own values.
            TypePolicy.Spring => new[] { Input("position", GpuType.Float3), Input("velocity", GpuType.Float3), Input("target", GpuType.Float3),
                Input("stiffness", GpuType.Float, 20, min: 0), Input("dampingRatio", GpuType.Float, 1, min: 0) },
            TypePolicy.Arrive => new[] { Input("start", GpuType.Float3), Input("target", GpuType.Float3), Input("time", GpuType.Float),
                Input("arrivalTime", GpuType.Float, 1, min: 0), Input("ease", GpuType.Float) },
            TypePolicy.ArriveProgress => new[] { Input("time", GpuType.Float), Input("arrivalTime", GpuType.Float, 1, min: 0), Input("ease", GpuType.Float) },
            TypePolicy.ArriveColor => new[] { Input("startColor", GpuType.Float4, 1), Input("targetColor", GpuType.Float4, 1), Input("time", GpuType.Float),
                Input("arrivalTime", GpuType.Float, 1, min: 0), Input("ease", GpuType.Float) },
            _ => Enumerable.Range(0, d.MaxInputs).Select(i => Input($"in{i}", GpuType.Float)).ToArray()
        };
        if (d.Op == GpuOp.Clamp) inputs = [Input("value", GpuType.Float), Input("minimum", GpuType.Float), Input("maximum", GpuType.Float, 1)];
        if (d.Op == GpuOp.Lerp) inputs = [Input("a", GpuType.Float), Input("b", GpuType.Float, 1), Input("amount", GpuType.Float, 0.5)];
        if (d.Op == GpuOp.Smoothstep) inputs = [Input("edge0", GpuType.Float), Input("edge1", GpuType.Float, 1), Input("value", GpuType.Float, 0.5)];
        if (d.Op == GpuOp.FCurve) inputs = [Input("time", GpuType.Float, 0)];
        if (d.Op == GpuOp.Ease) inputs = [Input("t", GpuType.Float, 0), Input("type", GpuType.Float, 0)];
        if (d.Op == GpuOp.EmitterBox) inputs = [Input("halfExtents", GpuType.Float3, 1)];
        if (d.Op is GpuOp.EmitterSphere or GpuOp.EmitterCircle) inputs = [Input("radius", GpuType.Float, 1)];
        if (d.Op == GpuOp.FAtan2) inputs = [Input("y", GpuType.Float), Input("x", GpuType.Float, 1)];
        if (d.Op is GpuOp.Div or GpuOp.Mod or GpuOp.Pow or GpuOp.FPow) inputs = [Input("a", GpuType.Float), Input("b", GpuType.Float, 1)];
        return d with
        {
            DisplayName = d.Op switch { GpuOp.GradientNoise3D => "Gradient Noise 3D", GpuOp.Fbm => "FBM", GpuOp.CurlNoise => "Curl Noise", GpuOp.SampleFlowMap => "Flow Map", GpuOp.FCurve => "F-Curve", GpuOp.ReadAttributeById => "Read By ID", GpuOp.ReadParticleFound => "Exists By ID", GpuOp.EmitterBox => "Emitter Box", GpuOp.EmitterSphere => "Emitter Sphere", GpuOp.EmitterCircle => "Emitter Circle", GpuOp.SampleField => "Sample Field", GpuOp.FieldInside => "Field Inside", GpuOp.WorldField => "World Field", GpuOp.SceneDepth => "Scene Depth", GpuOp.SceneCollide => "Collide", GpuOp.CollideShape => "Collide Shape", GpuOp.PointSetSample => "Point Set Sample", GpuOp.PointSetRead => "Read Point Attributes", GpuOp.PointSetCount => "Point Set Info", GpuOp.EmitEvent => "Emit Event", GpuOp.ArriveProgress => "Arrive Progress", GpuOp.ArriveColor => "Arrive Color", GpuOp.DecomposeTransform => "Decompose Transform", GpuOp.TransformPoint => "Transform Point", GpuOp.TransformDirection => "Transform Direction", _ => d.Op.ToString() },
            DslName = d.Op switch { GpuOp.SampleFlowMap => "sampleFlowMap", GpuOp.SampleField => "sampleField", GpuOp.FieldInside => "fieldInside", GpuOp.WorldField => "worldField", GpuOp.SceneDepth => "sceneDepth", GpuOp.SceneCollide => "collide", GpuOp.CollideShape => "collideShape", GpuOp.PointSetSample => "pointSetSample", GpuOp.PointSetRead => "pointSetRead", GpuOp.PointSetCount => "pointSetCount", GpuOp.EmitEvent => "emitEvent", GpuOp.ArriveProgress => "arriveProgress", GpuOp.ArriveColor => "arriveColor", GpuOp.DecomposeTransform => "decompose", GpuOp.TransformPoint => "transformPoint", GpuOp.TransformDirection => "transformDirection", _ => d.Op.ToString().ToLowerInvariant() },
            Inputs = Array.AsReadOnly(inputs)
        };
    }
    public static IReadOnlyDictionary<GpuOp, GpuOperationDescriptor> Operations { get; } =
        new ReadOnlyDictionary<GpuOp, GpuOperationDescriptor>(new[]
        {
            new GpuOperationDescriptor(GpuOp.Constant,0,0,TypePolicy.Literal),
            new(GpuOp.ReadAttribute,0,0,TypePolicy.Attribute),new(GpuOp.ReadUniform,0,0,TypePolicy.Uniform),
            new(GpuOp.Add,2,2,TypePolicy.ArithmeticBroadcast),new(GpuOp.Sub,2,2,TypePolicy.ArithmeticBroadcast),
            new(GpuOp.Mul,2,2,TypePolicy.ArithmeticBroadcast),new(GpuOp.Div,2,2,TypePolicy.ArithmeticBroadcast),
            new(GpuOp.Min,2,2,TypePolicy.ArithmeticBroadcast),new(GpuOp.Max,2,2,TypePolicy.ArithmeticBroadcast),
            new(GpuOp.Clamp,3,3,TypePolicy.ArithmeticBroadcast),
            new(GpuOp.Sin,1,1,TypePolicy.FloatUnary),new(GpuOp.Cos,1,1,TypePolicy.FloatUnary),
            new(GpuOp.Normalize,1,1,TypePolicy.VectorUnary),new(GpuOp.Length,1,1,TypePolicy.Length),
            new(GpuOp.Compose,2,4,TypePolicy.Compose),new(GpuOp.Select,3,3,TypePolicy.Select),
            new(GpuOp.Random,1,3,TypePolicy.Random),new(GpuOp.Component,1,1,TypePolicy.Component),
            new(GpuOp.Abs,1,1,TypePolicy.NumericUnary),new(GpuOp.Floor,1,1,TypePolicy.FloatUnary),
            new(GpuOp.Ceil,1,1,TypePolicy.FloatUnary),new(GpuOp.Round,1,1,TypePolicy.FloatUnary),
            new(GpuOp.Frac,1,1,TypePolicy.FloatUnary),new(GpuOp.Mod,2,2,TypePolicy.ArithmeticBroadcast),
            new(GpuOp.Sign,1,1,TypePolicy.NumericUnary),new(GpuOp.Pow,2,2,TypePolicy.FloatBroadcast),
            new(GpuOp.Sqrt,1,1,TypePolicy.FloatUnary),new(GpuOp.Exp,1,1,TypePolicy.FloatUnary),
            new(GpuOp.Log,1,1,TypePolicy.FloatUnary),new(GpuOp.Lerp,3,3,TypePolicy.FloatBroadcast),
            new(GpuOp.Smoothstep,3,3,TypePolicy.FloatBroadcast),new(GpuOp.Remap,3,3,TypePolicy.Remap),
            new(GpuOp.Dot,2,2,TypePolicy.Dot),new(GpuOp.Cross,2,2,TypePolicy.Cross),
            new(GpuOp.Distance,2,2,TypePolicy.Distance),new(GpuOp.Saturate,1,1,TypePolicy.FloatUnary),
            new(GpuOp.GradientNoise3D,2,2,TypePolicy.GradientNoise),new(GpuOp.Fbm,4,4,TypePolicy.FractalNoise),
            new(GpuOp.Turbulence,4,4,TypePolicy.FractalNoise),new(GpuOp.CurlNoise,4,4,TypePolicy.FractalNoise),
            new(GpuOp.SampleFlowMap,1,1,TypePolicy.FlowMapSample)
            ,new(GpuOp.GreaterThan,2,2,TypePolicy.ScalarComparison),new(GpuOp.LessThan,2,2,TypePolicy.ScalarComparison),
            new(GpuOp.FCurve,1,1,TypePolicy.FloatBroadcast),
            new(GpuOp.Reroute,1,1,TypePolicy.Identity),
            new(GpuOp.ReadAttributeById,1,1,TypePolicy.ReadById),
            new(GpuOp.ReadParticleFound,1,1,TypePolicy.ReadByIdFound),
            new(GpuOp.Ease,2,2,TypePolicy.FloatBroadcast),
            new(GpuOp.FSin,1,1,TypePolicy.FloatUnary),new(GpuOp.FCos,1,1,TypePolicy.FloatUnary),
            new(GpuOp.FTan,1,1,TypePolicy.FloatUnary),new(GpuOp.FExp,1,1,TypePolicy.FloatUnary),
            new(GpuOp.FLog,1,1,TypePolicy.FloatUnary),
            new(GpuOp.FAtan2,2,2,TypePolicy.FloatBroadcast),
            new(GpuOp.FPow,2,2,TypePolicy.FloatBroadcast),
            new(GpuOp.EmitterBox,1,1,TypePolicy.EmitterShape),
            new(GpuOp.EmitterSphere,1,1,TypePolicy.EmitterShape),
            new(GpuOp.EmitterCircle,1,1,TypePolicy.EmitterShape),
            new(GpuOp.SampleField,1,1,TypePolicy.FieldSample),
            new(GpuOp.FieldInside,1,1,TypePolicy.FieldSample),
            new(GpuOp.WorldField,1,1,TypePolicy.WorldField),
            new(GpuOp.SceneDepth,1,1,TypePolicy.SceneDepth),
            new(GpuOp.SceneCollide,3,3,TypePolicy.SceneCollide),
            new(GpuOp.PointSetSample,1,1,TypePolicy.PointSetSample),
            new(GpuOp.PointSetRead,1,1,TypePolicy.PointSetRead),
            new(GpuOp.PointSetCount,0,0,TypePolicy.PointSetCount),
            new(GpuOp.EmitEvent,1,1,TypePolicy.EmitEvent),
            new(GpuOp.Spring,5,5,TypePolicy.Spring),
            new(GpuOp.Arrive,5,5,TypePolicy.Arrive),
            new(GpuOp.ArriveProgress,3,3,TypePolicy.ArriveProgress),
            new(GpuOp.Scalability,0,0,TypePolicy.Scalability),
            new(GpuOp.ArriveColor,5,5,TypePolicy.ArriveColor),
            new(GpuOp.CollideShape,5,5,TypePolicy.CollideShape),
            new(GpuOp.DecomposeTransform,1,4,TypePolicy.Decompose),
            new(GpuOp.TransformPoint,2,2,TypePolicy.MatrixTransform),
            new(GpuOp.TransformDirection,2,2,TypePolicy.MatrixTransform)
        }.Select(Describe).ToDictionary(x => x.Op));

    public static bool TryInferType(GpuOp op, IReadOnlyList<GpuType> inputs, out GpuType result)
    {
        result = GpuType.Float;
        if (!Operations.TryGetValue(op, out var d) || inputs is null || inputs.Count < d.MinInputs || inputs.Count > d.MaxInputs ||
            inputs.Any(t => !Enum.IsDefined(t) || t == GpuType.Quaternion)) return false;
        if (d.Policy is TypePolicy.Literal or TypePolicy.Attribute or TypePolicy.Uniform or TypePolicy.ReadById) return false;
        if (d.Policy is TypePolicy.WorldField or TypePolicy.SceneDepth or TypePolicy.SceneCollide or TypePolicy.CollideShape or TypePolicy.PointSetRead or TypePolicy.Decompose) return false; // the type comes from the selected output
        if (d.Policy == TypePolicy.FieldSample)
        {
            // A sampled value's type comes from the field declaration; only the inside flag is fixed.
            result = GpuType.Bool;
            return op == GpuOp.FieldInside && TypesMatch(op, result, inputs);
        }
        result = d.Policy switch
        {
            TypePolicy.Length or TypePolicy.Random or TypePolicy.Component or TypePolicy.Dot or TypePolicy.Distance or TypePolicy.GradientNoise => GpuType.Float,
            TypePolicy.Cross or TypePolicy.EmitterShape or TypePolicy.Spring or TypePolicy.Arrive or TypePolicy.MatrixTransform => GpuType.Float3,
            TypePolicy.ArriveProgress => GpuType.Float,
            TypePolicy.PointSetSample or TypePolicy.ArriveColor => GpuType.Float4,
            TypePolicy.PointSetCount or TypePolicy.Scalability or TypePolicy.EmitEvent => GpuType.Float,
            TypePolicy.FractalNoise => op == GpuOp.CurlNoise ? GpuType.Float3 : GpuType.Float,
            TypePolicy.FlowMapSample => inputs[0],
            TypePolicy.ScalarComparison or TypePolicy.ReadByIdFound => GpuType.Bool,
            TypePolicy.Compose => inputs.Count switch { 2 => GpuType.Float2, 3 => GpuType.Float3, 4 => GpuType.Float4, _ => GpuType.Float },
            TypePolicy.Select => inputs[1],
            TypePolicy.ArithmeticBroadcast or TypePolicy.FloatBroadcast => inputs.OrderByDescending(Components).First(),
            _ => inputs[0]
        };
        return TypesMatch(op, result, inputs);
    }
    public static bool TypesMatch(GpuOp op, GpuType result, IReadOnlyList<GpuType> inputs)
    {
        if (!Operations.TryGetValue(op, out var d) || inputs.Count < d.MinInputs || inputs.Count > d.MaxInputs ||
            !Enum.IsDefined(result) || result == GpuType.Quaternion || inputs.Any(t => !Enum.IsDefined(t) || t == GpuType.Quaternion)) return false;
        // #182: a Matrix only flows through a reroute into the operations that take one.
        if ((result == GpuType.Matrix || inputs.Contains(GpuType.Matrix)) &&
            d.Policy is not (TypePolicy.Identity or TypePolicy.Decompose or TypePolicy.MatrixTransform)) return false;
        return d.Policy switch
        {
            TypePolicy.ArithmeticBroadcast => (Float(result) || result is GpuType.Int or GpuType.UInt) &&
                inputs.All(t => Broadcast(t, result)) && inputs.Contains(result),
            TypePolicy.FloatBroadcast => Float(result) && inputs.All(t => Broadcast(t, result)) && inputs.Contains(result),
            TypePolicy.FloatUnary => Float(result) && inputs[0] == result,
            TypePolicy.NumericUnary => (Float(result) || result is GpuType.Int or GpuType.UInt) && inputs[0] == result,
            TypePolicy.VectorUnary => Float(result) && Components(result) > 1 && inputs[0] == result,
            TypePolicy.Length => result == GpuType.Float && Float(inputs[0]) && Components(inputs[0]) > 1,
            TypePolicy.Compose => Float(result) && Components(result) == inputs.Count && inputs.All(t => t == GpuType.Float),
            TypePolicy.Select => inputs[0] == GpuType.Bool && inputs[1] == result && inputs[2] == result,
            TypePolicy.Random => inputs.Count is >= 1 and <= 3 && inputs.All(t => t == GpuType.UInt) && result == GpuType.Float,
            TypePolicy.Component => inputs[0] is GpuType.Float2 or GpuType.Float3 or GpuType.Float4 && result == GpuType.Float,
            TypePolicy.Identity => inputs[0] == result,
            TypePolicy.Dot => result == GpuType.Float && inputs[0] == inputs[1] && Float(inputs[0]) && Components(inputs[0]) > 1,
            TypePolicy.Cross => result == GpuType.Float3 && inputs.All(t => t == GpuType.Float3),
            TypePolicy.Distance => result == GpuType.Float && inputs[0] == inputs[1] && Float(inputs[0]),
            TypePolicy.Remap => Float(result) && inputs[0] == result && inputs[1] == GpuType.Float2 && inputs[2] == GpuType.Float2,
            TypePolicy.GradientNoise => result == GpuType.Float && inputs[0] == GpuType.Float3 && inputs[1] == GpuType.UInt,
            TypePolicy.FractalNoise => result == (op == GpuOp.CurlNoise ? GpuType.Float3 : GpuType.Float) &&
                inputs[0] == GpuType.Float3 && inputs[1] == GpuType.UInt && inputs[2] == GpuType.Int && inputs[3] == GpuType.Float,
            TypePolicy.FlowMapSample => result == inputs[0] && (inputs[0] is GpuType.Float2 or GpuType.Float3),
            TypePolicy.ScalarComparison => result == GpuType.Bool && inputs.All(type => type == GpuType.Float),
            TypePolicy.ReadById => inputs.Count == 1 && IsIdInput(inputs[0]),
            TypePolicy.ReadByIdFound => result == GpuType.Bool && inputs.Count == 1 && IsIdInput(inputs[0]),
            TypePolicy.FieldSample => inputs[0] == GpuType.Float3 && (op == GpuOp.FieldInside ? result == GpuType.Bool : Float(result)),
            TypePolicy.WorldField => inputs[0] == GpuType.Float3 && result is GpuType.Float or GpuType.Float3 or GpuType.Float4,
            TypePolicy.SceneDepth => inputs[0] == GpuType.Float3 && result is GpuType.Float or GpuType.Float3,
            TypePolicy.SceneCollide or TypePolicy.CollideShape => inputs.All(type => type == GpuType.Float3) && result is GpuType.Float or GpuType.Float3,
            TypePolicy.PointSetSample => inputs[0] == GpuType.Float && result == GpuType.Float4,
            TypePolicy.PointSetRead => inputs[0] == GpuType.Float4 && result is GpuType.Float or GpuType.Float2 or GpuType.Float3 or GpuType.Float4,
            TypePolicy.PointSetCount or TypePolicy.Scalability => inputs.Count == 0 && result == GpuType.Float,
            TypePolicy.EmitEvent => inputs.Count == 1 && inputs[0] == GpuType.Float && result == GpuType.Float,
            TypePolicy.Spring => result == GpuType.Float3 && inputs.Count == 5 && inputs.Take(3).All(type => type == GpuType.Float3) &&
                inputs.Skip(3).All(type => type == GpuType.Float),
            TypePolicy.Arrive => result == GpuType.Float3 && inputs.Count == 5 && inputs.Take(2).All(type => type == GpuType.Float3) &&
                inputs.Skip(2).All(type => type == GpuType.Float),
            TypePolicy.ArriveProgress => result == GpuType.Float && inputs.Count == 3 && inputs.All(type => type == GpuType.Float),
            TypePolicy.ArriveColor => result == GpuType.Float4 && inputs.Count == 5 && inputs.Take(2).All(type => type == GpuType.Float4) &&
                inputs.Skip(2).All(type => type == GpuType.Float),
            TypePolicy.Decompose => result is GpuType.Float or GpuType.Float3 or GpuType.Float4 &&
                (inputs.Count == 1 && inputs[0] == GpuType.Matrix || inputs.Count == 4 && inputs.All(type => type == GpuType.Float4)),
            TypePolicy.MatrixTransform => result == GpuType.Float3 && inputs.Count == 2 && inputs[0] == GpuType.Matrix && inputs[1] == GpuType.Float3,
            TypePolicy.EmitterShape => result == GpuType.Float3 && inputs.Count == 1 &&
                inputs[0] == (op == GpuOp.EmitterBox ? GpuType.Float3 : GpuType.Float),
            _ => false
        };
    }
    internal static bool IsIdInput(GpuType t) => t is GpuType.Float or GpuType.Int or GpuType.UInt;
    public static IReadOnlyList<GpuInputDescriptor> GetDefaultInputs(GpuOp op, GpuType preferredResult = GpuType.Float)
    {
        var d = Operations[op];
        if (d.Policy == TypePolicy.FlowMapSample)
        {
            var coordinates = preferredResult == GpuType.Float3 ? GpuType.Float3 : GpuType.Float2;
            return [Input("coordinates", coordinates)];
        }
        if (d.Policy is not (TypePolicy.ArithmeticBroadcast or TypePolicy.FloatBroadcast or TypePolicy.FloatUnary or TypePolicy.NumericUnary or TypePolicy.Select or TypePolicy.VectorUnary or TypePolicy.Remap))
            return d.Inputs;
        // A Matrix result is never valid here (#182); validation reports the type mismatch.
        if (preferredResult == GpuType.Matrix) return d.Inputs;
        if (!Float(preferredResult) && preferredResult is not (GpuType.Int or GpuType.UInt or GpuType.Bool))
            throw new ArgumentOutOfRangeException(nameof(preferredResult));
        var defaults = Array.AsReadOnly(d.Inputs.Select((input, i) =>
        {
            if (d.Policy == TypePolicy.Remap && i > 0) return input;
            var t = d.Policy == TypePolicy.Select && i == 0 ? GpuType.Bool : preferredResult;
            return input with { DefaultType = t, DefaultValue = Array.AsReadOnly(Enumerable.Repeat(input.DefaultValue[0], Components(t)).ToArray()) };
        }).ToArray());
        return TryInferType(op, defaults.Select(x => x.DefaultType).ToArray(), out _) ? defaults : d.Inputs;
    }
    public static bool TryGetDslOperation(string name, out GpuOp op)
    {
        foreach (var d in Operations.Values)
            if (d.DslName == name && d.Policy is not (TypePolicy.Literal or TypePolicy.Attribute or TypePolicy.Uniform or TypePolicy.Component or TypePolicy.FieldSample or TypePolicy.Scalability or TypePolicy.Decompose))
            { op = d.Op; return true; }
        op = default; return false;
    }
    internal static int Components(GpuType t) => t switch { GpuType.Float2 => 2, GpuType.Float3 => 3, GpuType.Float4 => 4, GpuType.Matrix => 16, _ => 1 };
    internal static bool Float(GpuType t) => t is GpuType.Float or GpuType.Float2 or GpuType.Float3 or GpuType.Float4;
    internal static bool Broadcast(GpuType a, GpuType result) => a == result || a == GpuType.Float && Float(result);
}
