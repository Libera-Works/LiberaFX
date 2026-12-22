using LiberaFx.Nodes;
using IPackHandler = LiberaFx.Nodes.IGpuLoweringHandler; // the converter has internal types of these names
using IPackRegistry = LiberaFx.Nodes.IGpuPackRegistry;
using PackType = LiberaFx.Nodes.GpuType;

namespace LiberaFx.Converter.Gpu;

/// <summary>#325: the handlers that the DLL of a pack has registered, and the step of the converter that runs them.</summary>
internal sealed class NodePackCode(NodePackFile pack) : IPackRegistry
{
    private sealed record Registration(IPackHandler Handler, IReadOnlyList<GpuOp> Operators, string Name);
    private readonly List<Registration> _registrations = [];
    private bool _closed;

    public void Lower(IPackHandler handler, params string[] operators)
    {
        if (_closed) throw new InvalidOperationException("Handlers are registered in Register only.");
        ArgumentNullException.ThrowIfNull(handler);
        if (operators is not { Length: > 0 }) throw new InvalidOperationException("it registers a handler for no operator");
        var numbers = new List<GpuOp>();
        foreach (var id in operators)
        {
            if (pack.Operators.FirstOrDefault(item => item.Id == id) is not { Handler: true } own)
                throw new InvalidOperationException($"it registers '{id}', which is not an operator with \"handler\": true of pack '{pack.Id}'");
            if (numbers.Contains(own.Descriptor.Op) || Of(own.Descriptor.Op) is not null)
                throw new InvalidOperationException($"it registers two handlers for '{id}'");
            numbers.Add(own.Descriptor.Op);
        }
        _registrations.Add(new(handler, numbers, $"{pack.Id}/{operators[0]}"));
    }

    private Registration? Of(GpuOp op) => _registrations.Find(item => item.Operators.Contains(op));

    public void Close()
    {
        _closed = true;
        var without = pack.Operators.Where(item => item.Handler && Of(item.Descriptor.Op) is null).Select(item => item.Id).ToArray();
        if (without.Length > 0) throw new InvalidOperationException($"it registers no handler for {string.Join(", ", without)}");
    }

    /// <summary>Replaces the nodes of the operators that the DLLs make. Before the formulas, because a handler may use those of its pack.</summary>
    public static IReadOnlyList<KernelGraph> Expand(IReadOnlyList<KernelGraph> kernels, IReadOnlyList<AttributeDeclaration> attributes, IEnumerable<UsableOperator> used)
    {
        // By name: another pack must not change the order, and with it an effect's bytes.
        foreach (var (code, registration) in used.Where(item => item.Code is not null).Select(item => (Code: item.Code!, Own: item.Code!.Of(item.Operator.Descriptor.Op)!))
                     .DistinctBy(item => item.Own.Name).OrderBy(item => item.Own.Name, StringComparer.Ordinal).ToArray())
        {
            var lowering = new GpuLoweringRegistration(GpuLoweringStage.Early, NodePackFormula.Prefix(registration.Name), new Adapter(code.Pack, registration, attributes, kernels.ToDictionary(kernel => kernel.Id, kernel => kernel.Stage, StringComparer.Ordinal)), registration.Operators);
            kernels = kernels.Select(kernel => GpuLowering.Run(kernel, lowering)).ToList();
        }
        return kernels;
    }

    private NodePackFile Pack => pack;

    private static PackType Outside(GpuType type) => type is GpuType.Matrix or GpuType.Quaternion
        ? throw new InvalidDataException($"a handler cannot use a {type}") : Enum.Parse<PackType>(type.ToString());
    private static GpuType Inside(PackType type) => Enum.Parse<GpuType>(type.ToString());

    private sealed class Adapter(NodePackFile pack, Registration registration, IReadOnlyList<AttributeDeclaration> attributes, IReadOnlyDictionary<string, KernelStage> stages) : IGpuLoweringHandler
    {
        public void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes)
        {
            var sources = kernel.Nodes.Concat(nodes).ToDictionary(node => node.Id, StringComparer.Ordinal);
            try
            {
                GpuNodeView[] views = [.. nodes.Select(node => new GpuNodeView(node.Id, GpuOperatorNames.FullName(node.Op), Outside(node.Type),
                    Array.AsReadOnly(node.Inputs.Select(id => new GpuValue(id, Outside(sources[id].Type))).ToArray())))];
                var builder = new Builder(pack, attributes, stages[kernel.KernelId], kernel, views);
                registration.Handler.Lower(builder, Array.AsReadOnly(views));
                builder.Finish();
            }
            catch (GpuNodeException error)
            { throw Problem(error.Message, nodes.FirstOrDefault(node => node.Id == error.Node?.Id) ?? nodes[0], kernel); }
            // Whatever the pack's code throws is the pack's mistake: it stops this conversion and names the pack.
            catch (Exception error)
            { throw Problem($"the pack's DLL failed: {error.GetType().Name}: {error.Message}", nodes[0], kernel); }
        }

        private static GpuValidationException Problem(string message, GpuNode node, GpuKernelBuilder kernel) =>
            new([new("NodePack", $"{GpuOperatorNames.FullName(node.Op)}: {message}", kernel.KernelId, node.Id)]);
    }

    private sealed class Builder(NodePackFile pack, IReadOnlyList<AttributeDeclaration> attributes, KernelStage stage, GpuKernelBuilder kernel, IReadOnlyList<GpuNodeView> nodes) : IGpuKernelBuilder
    {
        private readonly Dictionary<string, string> _results = new(StringComparer.Ordinal);
        private readonly Dictionary<string, GpuNode> _known = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);

        public GpuKernelStage Stage => Enum.Parse<GpuKernelStage>(stage.ToString());
        public GpuValue Constant(double value) => Constant(PackType.Float, value);
        public GpuValue Constant(PackType type, params double[] value)
        {
            var inside = Inside(type);
            if (value.Length != GpuOperationRegistry.Components(inside)) throw new ArgumentException($"A {type} constant needs {GpuOperationRegistry.Components(inside)} numbers, not {value.Length}.");
            if (!value.All(double.IsFinite)) throw new ArgumentException("A constant must be finite.");
            return New(new() { Op = GpuOp.Constant, Type = inside, Value = [.. value] });
        }

        public IReadOnlyList<double>? ConstantOf(GpuValue value)
        {
            Type(value);
            return _known.GetValueOrDefault(value.Id) is { Op: GpuOp.Constant } node ? Array.AsReadOnly(node.Value.ToArray()) : null;
        }

        public GpuValue Attribute(string name) => New(new()
        {
            Op = GpuOp.ReadAttribute, Attribute = name,
            Type = (attributes.FirstOrDefault(item => item.Id == name) ?? throw new ArgumentException($"The effect has no particle attribute '{name}'.")).Type
        });

        public GpuValue Uniform(string name)
        {
            if (!ParticleAbi.TryGetUniform(name, out var type) || type is GpuType.Matrix or GpuType.Quaternion) throw new ArgumentException($"The effect has no value named '{name}'.");
            return New(new() { Op = GpuOp.ReadUniform, Type = type, Uniform = name });
        }

        public GpuValue Component(GpuValue vector, int index)
        {
            var type = Type(vector);
            var count = GpuOperationRegistry.Components(type);
            if (!GpuOperationRegistry.Float(type) || count < 2 || index < 0 || index >= count) throw new ArgumentException($"A {type} has no component {index}.");
            return New(new() { Op = GpuOp.Component, Type = GpuType.Float, Inputs = [vector.Id], ComponentIndex = index });
        }

        public GpuValue Add(string operatorName, params GpuValue[] inputs)
        {
            var own = pack.Operators.FirstOrDefault(item => item.Descriptor.FullName == operatorName);
            if (own is { Handler: true }) throw new ArgumentException($"'{operatorName}' is made by the DLL itself; call its code instead.");
            var descriptor = own?.Descriptor ?? GpuOperationRegistry.Operations.Values.FirstOrDefault(item => item.FullName == operatorName && NodePackFormula.FollowsInputs(item));
            if (descriptor is null) throw new ArgumentException($"'{operatorName}' is not an operator that a handler can use.");
            if (inputs.Length < descriptor.MinInputs || inputs.Length > descriptor.MaxInputs)
                throw new ArgumentException($"'{operatorName}' takes {descriptor.MinInputs} to {descriptor.MaxInputs} inputs, not {inputs.Length}.");
            if (!GpuOperationRegistry.TryInferType(descriptor, inputs.Select(Type).ToArray(), out var type))
                throw new ArgumentException($"'{operatorName}' does not take {string.Join(", ", inputs.Select(input => input.Type))}.");
            return New(new() { Op = descriptor.Op, Type = type, Inputs = [.. inputs.Select(input => input.Id)] });
        }

        public void Replace(GpuNodeView node, GpuValue by)
        {
            if (!nodes.Any(own => ReferenceEquals(own, node))) throw new ArgumentException("Only the nodes that the handler was given can be replaced.");
            if (Type(by) != Inside(node.Type)) throw new GpuNodeException(node, $"the pack's DLL gives {by.Type}, but the node is {node.Type}.");
            if (!_results.TryAdd(node.Id, by.Id)) throw new InvalidOperationException($"Node '{node.Id}' is replaced twice.");
        }

        public void Finish()
        {
            foreach (var node in nodes)
            {
                if (!_results.TryGetValue(node.Id, out var by)) throw new GpuNodeException(node, "the pack's DLL does not replace the node.");
                // Another replaced node can stand for this one, but in the end there must be one that stays.
                for (var steps = 0; _results.TryGetValue(by, out var next); by = next)
                    if (++steps > nodes.Count) throw new GpuNodeException(node, "the pack's DLL replaces the node by itself.");
                kernel.Replace(node.Id, by);
            }
        }

        private GpuValue New(GpuNode node)
        {
            if (kernel.Nodes.Count >= new GpuLimits().MaxNodesPerKernel) throw new InvalidOperationException("The kernel has too many nodes.");
            var type = Outside(node.Type);
            node = node with { Id = kernel.Id() };
            kernel.Add(node);
            _known.Add(node.Id, node);
            return new(node.Id, type);
        }

        // A value is a wire of this kernel; one that the handler kept from another call is not.
        private GpuType Type(GpuValue value)
        {
            ArgumentNullException.ThrowIfNull(value);
            var known = _known.TryGetValue(value.Id, out var node) ? node.Type.ToString() : nodes.FirstOrDefault(own => own.Id == value.Id)?.Type.ToString();
            return known == value.Type.ToString() ? Inside(value.Type) : throw new ArgumentException($"'{value.Id}' is not a {value.Type} of this kernel.");
        }
    }
}
