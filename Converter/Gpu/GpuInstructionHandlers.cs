using System.Numerics;

namespace LiberaFx.Converter.Gpu;

/// <summary>The words of one instruction that do not follow from its node's wires and type.</summary>
/// <param name="D">Operand d when it holds a setting and not a register.</param>
/// <param name="Type">Another type than the node's.</param>
/// <param name="Opcode">Another instruction than the operator's own number.</param>
internal readonly record struct GpuInstructionWords(uint Aux = 0, uint Integer = 0, Vector4 Immediate = default, uint? D = null,
    GpuInstructionOpcode? Opcode = null, GpuType? Type = null);

/// <summary>#321, #322: fills the extra words of an operator's instruction. A handler keeps nothing between calls.</summary>
internal interface IGpuInstructionHandler
{
    GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding);
}

/// <summary>The tables of the kernel that is being encoded, by name.</summary>
internal sealed class GpuEncoding(IReadOnlyList<ResourceDeclaration> resources, IReadOnlyList<string> worldFields, IReadOnlyList<string> pointSets)
{
    private readonly Dictionary<string, uint> _resources = resources.Select((resource, index) => (resource.Id, Index: (uint)index))
        .ToDictionary(x => x.Id, x => x.Index, StringComparer.Ordinal);

    /// <summary>#270: the F-Curve tables of the kernel; the packet encoder places their words in the constant pool.</summary>
    public List<GpuCurveTable> CurveTables { get; } = [];

    public uint ResourceSlot(string id) => _resources[id];
    public ResourceDeclaration Resource(uint slot) => resources[(int)slot];
    public uint WorldField(string name) => (uint)GpuWorldFields.Index(worldFields, name);
    public uint PointSet(string name) => (uint)GpuPointSets.Index(pointSets, name);

    /// <summary>The kernel's index of a table; equal tables are one.</summary>
    public uint CurveTable(GpuCurveTable table)
    {
        var index = CurveTables.FindIndex(existing => existing.SameAs(table));
        if (index >= 0) return (uint)index;
        CurveTables.Add(table);
        return (uint)CurveTables.Count - 1;
    }
}

/// <summary>The instruction handlers of the built-in GPU operators. An operator without one has no extra words.</summary>
internal static class GpuInstructionHandlers
{
    private static readonly Dictionary<GpuOp, IGpuInstructionHandler> BuiltIn = Create();

    public static IGpuInstructionHandler? Of(GpuOp op) => BuiltIn.GetValueOrDefault(op);

    internal static IReadOnlyDictionary<GpuOp, IGpuInstructionHandler> All => BuiltIn;

    private static Dictionary<GpuOp, IGpuInstructionHandler> Create()
    {
        var handlers = new Dictionary<GpuOp, IGpuInstructionHandler>();
        void Add(IGpuInstructionHandler handler, params ReadOnlySpan<GpuOp> operators)
        {
            foreach (var op in operators) handlers.Add(op, handler);
        }
        Add(new FCurve(), GpuOp.FCurve);
        Add(new Decompose(), GpuOp.DecomposeTransform);
        Add(new FlowMap(), GpuOp.SampleFlowMap);
        Add(new Field(), GpuOp.SampleField, GpuOp.FieldInside);
        Add(new WorldField(), GpuOp.WorldField);
        Add(new SceneDepth(), GpuOp.SceneDepth, GpuOp.SceneCollide);
        Add(new PointSet(), GpuOp.PointSetSample, GpuOp.PointSetRead, GpuOp.PointSetCount);
        return handlers;
    }

    /// <summary>#270: one table lookup (docs/design/vm-speed.md, "F-Curve tables").</summary>
    private sealed class FCurve : IGpuInstructionHandler, IGpuOperatorChecks
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding)
        {
            var (samples, bits) = GpuCurveTable.Resolution;
            var table = node.CurveTable ?? (node.Curve ?? GpuCurveData.DefaultLinear()).Table(samples, bits);
            return new(encoding.CurveTable(table), (uint)table.Samples | (uint)table.Bits << 16 | (table.Steps ? 1u << 24 : 0u),
                new(table.TimeMin, table.StepsPerSecond, table.Unit, table.Bias), Opcode: GpuInstructionOpcode.CurveLut, Type: GpuType.Float);
        }

        public GpuNodePayload Payload(GpuOp op) => new(Curve: true);

        public void Validate(GpuNode n, GpuNodeCheck check)
        {
            if (n.CurveTable is { } curveTable)
            {
                // #270: a table baked by the editor (a CPU sprite's F-Curve).
                if (n.Curve is not null || !GpuCurveTable.ValidBits(curveTable.Bits) || curveTable.Samples is < GpuCurveTable.MinSamples or > GpuCurveTable.MaxSamples ||
                    curveTable.Words.Length != GpuCurveTable.WordCount(curveTable.Samples, curveTable.Bits) ||
                    !float.IsFinite(curveTable.TimeMin) || !float.IsFinite(curveTable.StepsPerSecond) || !float.IsFinite(curveTable.Unit) || !float.IsFinite(curveTable.Bias))
                    check.Error(n, "Curve", "Invalid F-Curve table.", "curve");
            }
            else if (n.Curve is null || n.Curve.Keys is not { Count: >= 1 and <= 64 } ||
                     n.Curve.Keys.Any(key => key is null || !double.IsFinite(key.Time) || !double.IsFinite(key.Value) ||
                         !double.IsFinite(key.InTangent) || !double.IsFinite(key.OutTangent) ||
                         Math.Abs(key.Time) > 1e6 || Math.Abs(key.Value) > 1e6))
                check.Error(n, "Curve", "F-Curve requires 1-64 finite keys.", "curve");
        }
    }

    private sealed class Decompose : IGpuInstructionHandler, IGpuOperatorChecks
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding) => new((uint)node.ComponentIndex!.Value);

        public GpuNodePayload Payload(GpuOp op) => new(Component: true);

        public void Validate(GpuNode n, GpuNodeCheck check)
        {
            // #182: ComponentIndex = output (position, rotation, quaternion, scale, valid); the type follows the output.
            if (n.ComponentIndex is not (>= 0 and <= 4))
                check.Error(n, "DecomposeOutput", "Decompose Transform needs one of its outputs: position, rotation, quaternion, scale or valid.", "component");
            else if (n.Type != GpuOperationRegistry.DecomposeType(n.ComponentIndex.Value))
                check.Error(n, "TypeMismatch", $"Decompose Transform output {GpuOperationRegistry.DecomposeOutputs[n.ComponentIndex.Value]} is {GpuOperationRegistry.DecomposeType(n.ComponentIndex.Value)}.", "out");
        }
    }

    private sealed class FlowMap : IGpuInstructionHandler, IGpuOperatorChecks
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding)
        {
            var slot = encoding.ResourceSlot(node.Resource!);
            var settings = encoding.Resource(slot).FlowMap!;
            var words = new GpuInstructionWords(slot, (uint)settings.Encoding);
            // A Float3 position is projected on two axes of the world rectangle.
            return node.Type != GpuType.Float3 ? words : words with
            {
                Immediate = new((float)settings.WorldMinimumU, (float)settings.WorldMinimumV,
                    (float)(settings.WorldMaximumU - settings.WorldMinimumU), (float)(settings.WorldMaximumV - settings.WorldMinimumV)),
                D = (uint)settings.AxisU | (uint)settings.AxisV << 2
            };
        }

        public GpuNodePayload Payload(GpuOp op) => new(Resource: true);

        public void ValidateConnected(GpuNode n, GpuNodeCheck check)
        {
            if (n.Resource is null || !check.Resources.TryGetValue(n.Resource, out var resource) || resource.Kind != ResourceKind.FlowMap2D)
                check.Error(n, "FlowMapResource", "Flow-map sampling requires a declared FlowMap2D resource.", "resource");
        }
    }

    private sealed class Field : IGpuInstructionHandler, IGpuOperatorChecks
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding)
        {
            var slot = encoding.ResourceSlot(node.Resource!);
            var field = encoding.Resource(slot).Field!;
            var fallback = field.DefaultValue ?? [];
            float Lane(int i) => i < fallback.Length ? (float)fallback[i] : 0f;
            return new(slot, CompiledRegisterKernel.FieldEncoding(field), new(Lane(0), Lane(1), Lane(2), Lane(3)));
        }

        public GpuNodePayload Payload(GpuOp op) => new(Resource: true);

        public void ValidateConnected(GpuNode n, GpuNodeCheck check)
        {
            if (n.Resource is null || !check.Resources.TryGetValue(n.Resource, out var slot) || slot.Field is not { } field)
                check.Error(n, "FieldReference", "Field sampling requires a declared program field.", "resource");
            else if (n.Op == GpuOp.SampleField && n.Type != GpuFieldSlots.ValueType(field))
                check.Error(n, "TypeMismatch", $"Field '{field.Name}' samples as {GpuFieldSlots.ValueType(field)}.", "out");
        }
    }

    private sealed class WorldField : IGpuInstructionHandler, IGpuOperatorChecks
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding) =>
            new(encoding.WorldField(node.Resource!), (uint)node.ComponentIndex!.Value);

        public GpuNodePayload Payload(GpuOp op) => new(Resource: true, Component: true);

        public void Validate(GpuNode n, GpuNodeCheck check)
        {
            // W6-1: a Field of the effect's Field Graph, by name; ComponentIndex selects the output.
            var selector = n.ComponentIndex ?? -1;
            if (string.IsNullOrWhiteSpace(n.Resource) || !GpuWorldFields.Outputs.Values.Contains(selector))
                check.Error(n, "WorldFieldReference", "World Field needs a Field name and one of its outputs.", "resource");
            else if (n.Type != GpuWorldFields.Type(selector))
                check.Error(n, "TypeMismatch", $"World Field output {GpuWorldFields.Format(n.Resource!, selector)} is {GpuWorldFields.Type(selector)}.", "out");
            else if (check.WorldFields is { } table && !table.Contains(n.Resource!, StringComparer.Ordinal))
                check.Error(n, "WorldFieldReference", $"World Field reads Field '{n.Resource}', which is not in this effect's Field Graph.", "resource");
            if (check.Stage == KernelStage.Render)
                check.Error(n, "WorldFieldStage", "World Field is read in Spawn and Update kernels, not in render kernels.");
        }
    }

    private sealed class SceneDepth : IGpuInstructionHandler, IGpuOperatorChecks
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding) =>
            new(encoding.ResourceSlot(GpuSceneDepth.SlotId), (uint)node.ComponentIndex!.Value,
                new((float)(node.Value.Count == 1 ? node.Value[0] : GpuSceneDepth.DefaultThickness), 0, 0, 0));

        public GpuNodePayload Payload(GpuOp op) => new(Values: 1, Resource: true, Component: true);

        public void Validate(GpuNode n, GpuNodeCheck check)
        {
            // W7c: a Scene Depth Field of the effect's Field Graph, by name; ComponentIndex selects the output.
            var selector = n.ComponentIndex ?? -1;
            if (string.IsNullOrWhiteSpace(n.Resource) || !GpuSceneDepth.Valid(n.Op, selector))
                check.Error(n, "SceneDepthReference", "Scene Depth needs a Scene Depth Field name and one of its outputs.", "resource");
            else if (n.Type != GpuSceneDepth.Type(n.Op, selector))
                check.Error(n, "TypeMismatch", $"Scene Depth output {selector} is {GpuSceneDepth.Type(n.Op, selector)}.", "out");
            if (n.Value.Count == 1 && !(n.Value[0] > 0 && n.Value[0] <= 1e6))
                check.Error(n, "SceneDepthThickness", "Scene Depth thickness must be positive.");
            if (check.Stage == KernelStage.Render)
                check.Error(n, "SceneDepthStage", "Scene Depth is read in Spawn and Update kernels, not in render kernels.");
        }
    }

    private sealed class PointSet : IGpuInstructionHandler, IGpuOperatorChecks
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding)
        {
            // An unbound user attribute (#107) gets a column no set has, so it reads zeros.
            var column = node.ComponentIndex is { } component ? (uint)component : 0xffffu;
            if (node.Op == GpuOp.PointSetRead)
                // #101: the built-in Bone Indices / Bone Weights reads are runtime columns 24 / 25 (after the user columns).
                return new(Integer: node.Resource is null && node.ComponentIndex is { } bone && GpuPointSets.IsBoneAttribute(bone)
                    ? (uint)GpuPointSets.RuntimeColumn(bone) : column);
            var value = node.Op == GpuOp.PointSetSample && node.Value.Count > 0 ? (float)node.Value[0] : 0f;
            return new(encoding.PointSet(node.Resource!), column, new(value, 0, 0, 0));
        }

        public GpuNodePayload Payload(GpuOp op) => new(Values: op == GpuOp.PointSetSample ? 1 : 0, Resource: true, Component: true);

        public void Validate(GpuNode n, GpuNodeCheck check)
        {
            // A Point Set of the Attribute Graph, by name (Sample, Count); ComponentIndex: domain or attribute.
            var selector = n.ComponentIndex ?? -1;
            if (GpuPointSets.IsUserRead(n))
            {
                // #107: a user attribute by name, bound to runtime attribute 8 + k per scope (unbound: none yet).
                if (string.IsNullOrWhiteSpace(n.Resource))
                    check.Error(n, "PointSetAttribute", "Read Point Attribute needs an attribute name.", "resource");
                else if (!GpuPointSets.IsUserType(n.Type))
                    check.Error(n, "TypeMismatch", "A Point Set user attribute is Float, Float2, Float3 or Float4.", "out");
                else if (n.ComponentIndex is { } bound && (bound < GpuPointSets.FirstUserColumn || bound >= GpuPointSets.FirstUserColumn + GpuPointSets.MaximumUserColumns))
                    check.Error(n, "PointSetAttribute", "A user attribute binds to a user column.", "component");
            }
            else if (n.Op == GpuOp.PointSetRead)
            {
                if (selector < 0 || selector >= GpuPointSets.Attributes.Count)
                    check.Error(n, "PointSetAttribute", "Read Point Attributes needs one of Position, Normal, Tangent, UV0, UV1, Color, Binormal, Scale, BoneIndices or BoneWeights.", "component");
                else if (n.Type != GpuPointSets.AttributeType(selector))
                    check.Error(n, "TypeMismatch", $"Point Set attribute {GpuPointSets.Attributes[selector]} is {GpuPointSets.AttributeType(selector)}.", "out");
            }
            else
            {
                if (string.IsNullOrWhiteSpace(n.Resource))
                    check.Error(n, "PointSetReference", "Choose a Point Set from the Attribute Graph.", "resource");
                else if (check.PointSets is { } table && !table.Contains(n.Resource!, StringComparer.Ordinal))
                    check.Error(n, "PointSetReference", $"Point Set '{n.Resource}' is not in the Attribute Graph.", "resource");
                if (!(selector is 0 or 1 || n.Op == GpuOp.PointSetSample && GpuPointSets.IsCurvePick(selector)))
                    check.Error(n, "PointSetDomain", n.Op == GpuOp.PointSetSample
                        ? "A Point Set pick is vertex (0), surface (1), curve (2), sweep (3) or uniform (4)."
                        : "A Point Set count is points (0) or triangles (1).", "component");
                if (n.Op == GpuOp.PointSetSample && selector == 3 && !(n.Value.Count == 1 && double.IsFinite(n.Value[0]) && n.Value[0] > 0))
                    check.Error(n, "PointSetDuration", "A sweep needs a duration above 0 seconds.");
                else if (n.Op == GpuOp.PointSetSample && selector is 2 or 4 && n.Value.Count != 0)
                    check.Error(n, "Payload", "Curve and uniform picks take no value.");
                else if (n.Op == GpuOp.PointSetSample && selector is 0 or 1 && n.Value.Count == 1 && !(n.Value[0] >= 0 && n.Value[0] <= 1000 && Math.Truncate(n.Value[0]) == n.Value[0]))
                    check.Error(n, "PointSetStream", "The random stream is a whole number from 0 to 1000.");
            }
            if (check.Stage == KernelStage.Render)
                check.Error(n, "PointSetStage", "Point Sets are read in Spawn and Update kernels, not in render kernels.");
        }
    }
}
