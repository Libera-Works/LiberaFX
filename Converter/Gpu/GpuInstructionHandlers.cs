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
    private sealed class FCurve : IGpuInstructionHandler
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding)
        {
            var (samples, bits) = GpuCurveTable.Resolution;
            var table = node.CurveTable ?? (node.Curve ?? GpuCurveData.DefaultLinear()).Table(samples, bits);
            return new(encoding.CurveTable(table), (uint)table.Samples | (uint)table.Bits << 16 | (table.Steps ? 1u << 24 : 0u),
                new(table.TimeMin, table.StepsPerSecond, table.Unit, table.Bias), Opcode: GpuInstructionOpcode.CurveLut, Type: GpuType.Float);
        }
    }

    private sealed class Decompose : IGpuInstructionHandler
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding) => new((uint)node.ComponentIndex!.Value);
    }

    private sealed class FlowMap : IGpuInstructionHandler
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
    }

    private sealed class Field : IGpuInstructionHandler
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding)
        {
            var slot = encoding.ResourceSlot(node.Resource!);
            var field = encoding.Resource(slot).Field!;
            var fallback = field.DefaultValue ?? [];
            float Lane(int i) => i < fallback.Length ? (float)fallback[i] : 0f;
            return new(slot, CompiledRegisterKernel.FieldEncoding(field), new(Lane(0), Lane(1), Lane(2), Lane(3)));
        }
    }

    private sealed class WorldField : IGpuInstructionHandler
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding) =>
            new(encoding.WorldField(node.Resource!), (uint)node.ComponentIndex!.Value);
    }

    private sealed class SceneDepth : IGpuInstructionHandler
    {
        public GpuInstructionWords Encode(GpuNode node, GpuEncoding encoding) =>
            new(encoding.ResourceSlot(GpuSceneDepth.SlotId), (uint)node.ComponentIndex!.Value,
                new((float)(node.Value.Count == 1 ? node.Value[0] : GpuSceneDepth.DefaultThickness), 0, 0, 0));
    }

    private sealed class PointSet : IGpuInstructionHandler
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
    }
}
