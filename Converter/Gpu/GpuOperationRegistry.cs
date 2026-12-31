using System.Collections.ObjectModel;

namespace LiberaFx.Converter.Gpu;

public enum TypePolicy
{
    Literal, Attribute, Uniform, ArithmeticBroadcast, FloatUnary, VectorUnary, Length, Compose, Select, Random, RandomInteger, Component,
    NumericUnary, FloatBroadcast, Dot, Cross, Distance, Remap, GradientNoise, FractalNoise, ScalarComparison, Identity,
    ReadById, ReadByIdFound, WorldField, SceneDepth, SceneCollide,
    PointSetSample, PointSetRead, PointSetCount, Spring, Arrive, ArriveProgress, Scalability, ArriveColor, CollideShape,
    // #182: Decompose Transform (Matrix, or its four Float4 rows once lowered) and Transform Point / Direction (Matrix, Float3).
    Decompose, MatrixTransform,
    // #175 Emit Event (one Float condition).
    EmitEvent,
    // #359 And, Or, Xor, Not: Bool in, Bool out.
    Logic,
    // #359 Select with any number of inputs: a Float or a Bool chooses, the others have the result's type.
    Choose,
    // #359 Variable and Read Variable (no inputs), Set Variable (a Bool, then a value of the node's type).
    Variable,
    // #360 a Graph Group in a kernel and its output pins: the types are those of the group's pins, which only its content knows.
    Group
}
public sealed record GpuInputDescriptor(string Id, GpuType DefaultType, IReadOnlyList<double> DefaultValue,
    bool OptionalInDsl = false, double? Minimum = null, double? Maximum = null);
/// <summary>An output whose type does not follow from the inputs.</summary>
public sealed record GpuOutputDescriptor(string Id, GpuType Type);
public sealed record GpuOperationDescriptor([property: System.Text.Json.Serialization.JsonConverter(typeof(GpuOpJsonConverter))] GpuOp Op, int MinInputs, int MaxInputs, TypePolicy Policy)
{
    public string DisplayName { get; init; } = "";
    public string DslName { get; init; } = "";
    public IReadOnlyList<GpuInputDescriptor> Inputs { get; init; } = [];
    /// <summary>Empty: one output, whose type <see cref="Policy"/> takes from the inputs or the node.</summary>
    [System.Text.Json.Serialization.JsonIgnore] public IReadOnlyList<GpuOutputDescriptor> Outputs { get; init; } = [];
    /// <summary>#359: the author adds inputs ("+") from <see cref="MinInputs"/> to <see cref="MaxInputs"/>; <see cref="Inputs"/> lists the most.</summary>
    [System.Text.Json.Serialization.JsonIgnore] public bool Grows { get; init; }
    /// <summary>The input pins of a node with this many saved inputs.</summary>
    public int PinCount(int saved) => Grows ? Math.Clamp(saved, MinInputs, MaxInputs) : Inputs.Count;
    /// <summary>The name graphs and packages store: <c>pack/operator</c>.</summary>
    [System.Text.Json.Serialization.JsonIgnore] public string FullName { get; init; } = "";
    /// <summary>The result type when no input decides it.</summary>
    internal GpuType? ResultType => Outputs.Count == 1 ? Outputs[0].Type : null;
}

/// <summary>
/// What a graph node of each GPU operator has. The data is the built-in pack's operators.json (Converter/Gpu.Nodes, #318),
/// which Tools/Write-VmOperations.py turns into GpuOperators.generated.cs, so no JSON is read at start. The rules of the
/// type policies are here.
/// </summary>
public static partial class GpuOperationRegistry
{
    private static GpuOperationDescriptor Op(GpuOp op, string fullName, string displayName, string dslName, int minInputs, int maxInputs,
        TypePolicy policy, GpuInputDescriptor[] inputs, GpuOutputDescriptor[] outputs, bool grows = false) => new(op, minInputs, maxInputs, policy)
    {
        FullName = fullName, DisplayName = displayName, DslName = dslName,
        Inputs = Array.AsReadOnly(inputs), Outputs = Array.AsReadOnly(outputs), Grows = grows
    };
    private static GpuInputDescriptor In(string id, GpuType type, double value, bool optional = false, double? min = null, double? max = null)
    {
        var values = new double[Components(type)];
        Array.Fill(values, value);
        return new(id, type, Array.AsReadOnly(values), optional, min, max);
    }
    private static GpuInputDescriptor In(string id, GpuType type, double[] values, bool optional = false, double? min = null, double? max = null)
        => new(id, type, Array.AsReadOnly(values), optional, min, max);

    /// <summary>
    /// The descriptors, built at the first use of an operator. Most effects have no GPU operator, so writing a packet,
    /// its hash or an instruction's name must not come here (<see cref="Built"/>). This class has no static value of its
    /// own with an initializer: each would build all of them.
    /// </summary>
    public static IReadOnlyDictionary<GpuOp, GpuOperationDescriptor> Operations => Table.Value;
    /// <summary>The most values a node can have in a saved state: four components, or what the operator's handler declares.
    /// One that counts them itself (-1) gets a plain size limit here.</summary>
    public static int MaxValues(GpuOp op) => GpuNodePacks.Table.Checks(op)?.Payload(op).Values switch { null => 4, < 0 => 64, var count => Math.Max(4, count.Value) };
    /// <summary>The descriptor of a built-in operator, or of one of a project pack that is in use (#323).</summary>
    public static GpuOperationDescriptor? Find(GpuOp op) => Operations.TryGetValue(op, out var known) ? known : ProjectNodePacks.Operator(op)?.Operator.Descriptor;
    /// <summary>The descriptor of an operator, also of one that no installed pack has (#320): that one has its name and takes any wire.</summary>
    public static GpuOperationDescriptor Describe(GpuOp op) => Find(op) ??
        new(op, 0, int.MaxValue, TypePolicy.Literal) { FullName = GpuOperatorNames.FullName(op), DisplayName = GpuOperatorNames.FullName(op)[(GpuOperatorNames.FullName(op).IndexOf('/') + 1)..] };
    /// <summary>Whether this process has built the descriptors; tests guard that a conversion without GPU operators does not.</summary>
    public static bool Built { get; private set; }

    private static class Table
    {
        public static readonly ReadOnlyDictionary<GpuOp, GpuOperationDescriptor> Value = Create();
        private static ReadOnlyDictionary<GpuOp, GpuOperationDescriptor> Create()
        {
            Built = true;
            return new(BuiltIn().ToDictionary(operation => operation.Op));
        }
    }

    private static class Decompose
    {
        public static readonly GpuOutputDescriptor[] Outputs = DecomposeTransformOutputs();
        public static readonly IReadOnlyList<string> Ids = Array.AsReadOnly(Outputs.Select(output => output.Id).ToArray());
    }

    /// <summary>#182: Decompose Transform outputs (ComponentIndex), in the CPU node's port order: position, rotation (degrees), scale, valid, quaternion.</summary>
    public static IReadOnlyList<string> DecomposeOutputs => Decompose.Ids;

    /// <summary>The result type of a Decompose Transform output.</summary>
    public static GpuType DecomposeType(int selector) =>
        (uint)selector < (uint)Decompose.Outputs.Length ? Decompose.Outputs[selector].Type : GpuType.Float3;

    public static bool TryInferType(GpuOp op, IReadOnlyList<GpuType> inputs, out GpuType result) => TryInferType(Find(op), inputs, out result);
    internal static bool TryInferType(GpuOperationDescriptor? d, IReadOnlyList<GpuType> inputs, out GpuType result)
    {
        result = GpuType.Float;
        if (d is null || inputs is null || inputs.Count < d.MinInputs || inputs.Count > d.MaxInputs ||
            inputs.Any(t => !Enum.IsDefined(t) || t == GpuType.Quaternion)) return false;
        if (d.Policy is TypePolicy.Literal or TypePolicy.Attribute or TypePolicy.Uniform or TypePolicy.ReadById or TypePolicy.Group) return false;
        if (d.Policy is TypePolicy.WorldField or TypePolicy.SceneDepth or TypePolicy.SceneCollide or TypePolicy.CollideShape or TypePolicy.PointSetRead or TypePolicy.Decompose) return false; // the type comes from the selected output
        // A sampled value's type comes from the field declaration; only the inside flag is fixed.
        result = d.ResultType ?? d.Policy switch
        {
            TypePolicy.Compose => inputs.Count switch { 2 => GpuType.Float2, 3 => GpuType.Float3, 4 => GpuType.Float4, _ => GpuType.Float },
            TypePolicy.Variable when inputs.Count == 0 => GpuType.Float,
            TypePolicy.Select or TypePolicy.Choose or TypePolicy.Variable => inputs[1],
            TypePolicy.ArithmeticBroadcast or TypePolicy.FloatBroadcast => inputs.OrderByDescending(Components).First(),
            _ => inputs[0]
        };
        return TypesMatch(d, result, inputs);
    }
    public static bool TypesMatch(GpuOp op, GpuType result, IReadOnlyList<GpuType> inputs) => TypesMatch(Find(op), result, inputs);
    internal static bool TypesMatch(GpuOperationDescriptor? d, GpuType result, IReadOnlyList<GpuType> inputs)
    {
        if (d is null || inputs.Count < d.MinInputs || inputs.Count > d.MaxInputs ||
            !Enum.IsDefined(result) || result == GpuType.Quaternion || inputs.Any(t => !Enum.IsDefined(t) || t == GpuType.Quaternion)) return false;
        if (d.ResultType is { } fixedType && result != fixedType) return false;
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
            TypePolicy.Length => Float(inputs[0]) && Components(inputs[0]) > 1,
            TypePolicy.Compose => Float(result) && Components(result) == inputs.Count && inputs.All(t => t == GpuType.Float),
            TypePolicy.Select => inputs[0] == GpuType.Bool && inputs[1] == result && inputs[2] == result,
            TypePolicy.Random => inputs.Count is >= 1 and <= 3 && inputs.Take(2).All(t => t is GpuType.UInt or GpuType.Float) && inputs.Skip(2).All(t => t == GpuType.UInt),
            TypePolicy.RandomInteger => inputs.Count is 3 or 4 && inputs.Take(2).All(t => t is GpuType.UInt or GpuType.Float) && inputs[2] == GpuType.Float2 &&
                inputs.Skip(3).All(t => t == GpuType.UInt),
            TypePolicy.Component => inputs[0] is GpuType.Float2 or GpuType.Float3 or GpuType.Float4,
            TypePolicy.Identity => inputs[0] == result,
            TypePolicy.Dot => inputs[0] == inputs[1] && Float(inputs[0]) && Components(inputs[0]) > 1,
            TypePolicy.Cross => inputs.All(t => t == GpuType.Float3),
            TypePolicy.Distance => inputs[0] == inputs[1] && Float(inputs[0]),
            TypePolicy.Remap => Float(result) && inputs[0] == result && inputs[1] == GpuType.Float2 && inputs[2] == GpuType.Float2,
            TypePolicy.GradientNoise => inputs[0] == GpuType.Float3 && inputs[1] == GpuType.UInt,
            TypePolicy.FractalNoise => inputs[0] == GpuType.Float3 && inputs[1] == GpuType.UInt && inputs[2] == GpuType.Int && inputs[3] == GpuType.Float,
            TypePolicy.ScalarComparison => inputs.All(type => type == GpuType.Float),
            TypePolicy.ReadById or TypePolicy.ReadByIdFound => inputs.Count == 1 && IsIdInput(inputs[0]),
            TypePolicy.WorldField => inputs[0] == GpuType.Float3 && result is GpuType.Float or GpuType.Float3 or GpuType.Float4,
            TypePolicy.SceneDepth => inputs[0] == GpuType.Float3 && result is GpuType.Float or GpuType.Float3,
            TypePolicy.SceneCollide or TypePolicy.CollideShape => inputs.All(type => type == GpuType.Float3) && result is GpuType.Float or GpuType.Float3,
            TypePolicy.PointSetSample => inputs.All(type => type == GpuType.Float),
            TypePolicy.PointSetRead => inputs[0] == GpuType.Float4 && result is GpuType.Float or GpuType.Float2 or GpuType.Float3 or GpuType.Float4,
            TypePolicy.PointSetCount or TypePolicy.Scalability => inputs.Count == 0,
            TypePolicy.Choose => inputs[0] is GpuType.Float or GpuType.Bool && (Float(result) || result == GpuType.Bool) && inputs.Skip(1).All(type => type == result),
            TypePolicy.Variable => GpuVariables.IsType(result) && (inputs.Count == 0 || inputs[0] == GpuType.Bool && inputs[1] == result),
            TypePolicy.Group => true, // GpuKernelGroups checks the wires against the pins
            TypePolicy.Logic => inputs.All(type => type == GpuType.Bool),
            TypePolicy.EmitEvent => inputs.Count == 1 && inputs[0] == GpuType.Float,
            TypePolicy.Spring => inputs.Count == 5 && inputs.Take(3).All(type => type == GpuType.Float3) &&
                inputs.Skip(3).All(type => type == GpuType.Float),
            TypePolicy.Arrive => inputs.Count == 5 && inputs.Take(2).All(type => type == GpuType.Float3) &&
                inputs.Skip(2).All(type => type == GpuType.Float),
            TypePolicy.ArriveProgress => inputs.Count == 3 && inputs.All(type => type == GpuType.Float),
            TypePolicy.ArriveColor => inputs.Count == 5 && inputs.Take(2).All(type => type == GpuType.Float4) &&
                inputs.Skip(2).All(type => type == GpuType.Float),
            TypePolicy.Decompose => result is GpuType.Float or GpuType.Float3 or GpuType.Float4 &&
                (inputs.Count == 1 && inputs[0] == GpuType.Matrix || inputs.Count == 4 && inputs.All(type => type == GpuType.Float4)),
            TypePolicy.MatrixTransform => inputs.Count == 2 && inputs[0] == GpuType.Matrix && inputs[1] == GpuType.Float3,
            _ => false
        };
    }
    internal static bool IsIdInput(GpuType t) => t is GpuType.Float or GpuType.Int or GpuType.UInt;
    public static IReadOnlyList<GpuInputDescriptor> GetDefaultInputs(GpuOp op, GpuType preferredResult = GpuType.Float) => GetDefaultInputs(Describe(op), preferredResult);
    internal static IReadOnlyList<GpuInputDescriptor> GetDefaultInputs(GpuOperationDescriptor d, GpuType preferredResult)
    {
        if (d.Policy is not (TypePolicy.ArithmeticBroadcast or TypePolicy.FloatBroadcast or TypePolicy.FloatUnary or TypePolicy.NumericUnary or TypePolicy.Select or TypePolicy.Choose or TypePolicy.Variable or TypePolicy.VectorUnary or TypePolicy.Remap))
            return d.Inputs;
        // A Matrix (#182) or Quaternion result is never valid here; validation reports it.
        if (preferredResult is GpuType.Matrix or GpuType.Quaternion) return d.Inputs;
        if (!Float(preferredResult) && preferredResult is not (GpuType.Int or GpuType.UInt or GpuType.Bool))
            throw new ArgumentOutOfRangeException(nameof(preferredResult));
        var defaults = Array.AsReadOnly(d.Inputs.Select((input, i) =>
        {
            if (d.Policy == TypePolicy.Remap && i > 0 || d.Policy is TypePolicy.Choose or TypePolicy.Variable && i == 0) return input;
            var t = d.Policy == TypePolicy.Select && i == 0 ? GpuType.Bool : preferredResult;
            if (t == input.DefaultType) return input;
            return input with { DefaultType = t, DefaultValue = Array.AsReadOnly(Enumerable.Repeat(input.DefaultValue[0], Components(t)).ToArray()) };
        }).ToArray());
        return TryInferType(d, defaults.Select(x => x.DefaultType).ToArray(), out _) ? defaults : d.Inputs;
    }
    public static bool TryGetDslOperation(string name, out GpuOp op)
    {
        foreach (var d in Operations.Values)
            if (d.DslName == name && d.Policy is not (TypePolicy.Literal or TypePolicy.Attribute or TypePolicy.Uniform or TypePolicy.Component or TypePolicy.Variable or TypePolicy.Scalability or TypePolicy.Decompose or TypePolicy.Group))
            { op = d.Op; return true; }
        op = default; return false;
    }
    /// <summary>#562: false for the operators that read another particle; no shader has code for them yet, so the compiler refuses them.</summary>
    public static bool HasShaderCode(GpuOp op) => op is not (GpuOp.ReadAttributeById or GpuOp.ReadParticleFound);
    /// <summary>The numbers of a value.</summary>
    public static int Width(GpuType t) => Components(t);
    internal static int Components(GpuType t) => t switch { GpuType.Float2 => 2, GpuType.Float3 => 3, GpuType.Float4 => 4, GpuType.Matrix => 16, _ => 1 };
    internal static bool Float(GpuType t) => t is GpuType.Float or GpuType.Float2 or GpuType.Float3 or GpuType.Float4;
    internal static bool Broadcast(GpuType a, GpuType result) => a == result || a == GpuType.Float && Float(result);
}
