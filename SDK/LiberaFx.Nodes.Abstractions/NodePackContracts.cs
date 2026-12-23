namespace LiberaFx.Nodes;

// #325 (docs/design/node-pack-contract.md, section 3): what the DLL of a project's node pack is built against. The DLL runs when an effect
// is converted, never in a game. It names operators and wires them; the contract offers no way to compute a value.

/// <summary>The one public class of a pack's DLL that says which code makes which operator. It needs a constructor without parameters.</summary>
public interface IGpuNodePack
{
    /// <summary>Called when the pack is first used, and again after its JSON has changed, each time on a new object.</summary>
    void Register(IGpuPackRegistry registry);
}

/// <summary>Every operator with <c>"handler": true</c> in the pack's JSON needs exactly one handler.</summary>
public interface IGpuPackRegistry
{
    /// <param name="operators">The ids from the pack's JSON, for example <c>Pulse</c>. Operators named together get their nodes in one call, so
    /// that they can share what they add.</param>
    void Lower(IGpuLoweringHandler handler, params string[] operators);
}

/// <summary>Replaces the nodes of its operators by other nodes. It must keep nothing between calls, and may be called on several threads.</summary>
public interface IGpuLoweringHandler
{
    /// <param name="nodes">All nodes of the handler's operators in one kernel. Each one needs <see cref="IGpuKernelBuilder.Replace"/>.</param>
    void Lower(IGpuKernelBuilder kernel, IReadOnlyList<GpuNodeView> nodes);
}

public enum GpuType { Float, Float2, Float3, Float4, Int, UInt, Bool }

public enum GpuKernelStage { Spawn, Update, Render }

/// <summary>What a wire carries: the result of a node of the kernel.</summary>
public sealed record GpuValue(string Id, GpuType Type);

/// <summary>A node of the graph. An input that is not connected is there as a constant with its default.</summary>
public sealed record GpuNodeView(string Id, string Operator, GpuType Type, IReadOnlyList<GpuValue> Inputs);

/// <summary>
/// The kernel a handler adds nodes to. The order of the calls decides the order of the instructions, so the same graph must always give the
/// same calls.
/// </summary>
public interface IGpuKernelBuilder
{
    GpuKernelStage Stage { get; }
    /// <summary>A Float constant.</summary>
    GpuValue Constant(double value);
    /// <summary>A constant of any type, with one number for each component.</summary>
    /// <remarks>The first number is a parameter of its own, so that <c>Constant(0)</c> is the Float constant: 0 would also be a GpuType.</remarks>
    GpuValue Constant(GpuType type, double first, params double[] others);
    /// <summary>The numbers of a value that is a constant; null when it is known only in the game.</summary>
    IReadOnlyList<double>? ConstantOf(GpuValue value);
    /// <summary>Reads a particle attribute, for example <c>Age</c>. It must be one of the effect's.</summary>
    GpuValue Attribute(string name);
    /// <summary>Reads a value of the effect, for example <c>deltaTime</c>.</summary>
    GpuValue Uniform(string name);
    /// <summary>One component of a Float2, Float3 or Float4.</summary>
    GpuValue Component(GpuValue vector, int index);
    /// <summary>Adds a node.</summary>
    /// <param name="operatorName">A full name: a built-in operator whose inputs alone decide its value (<c>libera.nodes.gpu/Sin</c>), or a
    /// formula or shader operator of the same pack.</param>
    GpuValue Add(string operatorName, params GpuValue[] inputs);
    /// <summary>Everything that reads the node reads <paramref name="by"/> from now on. The types must be the same.</summary>
    void Replace(GpuNodeView node, GpuValue by);
}

/// <summary>A mistake in the graph that the artist can repair: the message is shown on the node.</summary>
public sealed class GpuNodeException(GpuNodeView node, string message) : Exception(message)
{
    public GpuNodeView Node { get; } = node;
}
