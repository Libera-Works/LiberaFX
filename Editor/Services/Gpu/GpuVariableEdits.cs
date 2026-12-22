using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// #359: the Variable cards of a kernel and the Read and Set cards that name them stay together, in one undo step, as in the other
/// graphs (GraphWorkspaceViewModel.Variables.cs).
/// </summary>
public static class GpuVariableEdits
{
    /// <summary>The types a variable can have, in the order of the CPU card. A Color is a Vector 4 here.</summary>
    public static readonly GpuType[] Types = [GpuType.Float, GpuType.Float2, GpuType.Float3, GpuType.Float4, GpuType.Bool];

    public static IReadOnlyList<string> Names(KernelGraph kernel) => [.. kernel.Nodes.Where(node => node.Op == GpuOp.Variable && !string.IsNullOrWhiteSpace(node.Attribute))
        .Select(node => node.Attribute!).Distinct(StringComparer.Ordinal)];

    /// <summary>A new card of the three: a Variable has a name of its own, the others name none yet.</summary>
    public static GpuNode Fill(GpuNode node, KernelGraph kernel) => node.Op != GpuOp.Variable ? node : node with
    {
        Attribute = LiberaFx.Models.Graph.VariableSchema.FreeName(Names(kernel)), Value = [.. new double[GpuOperationRegistry.Width(node.Type)]]
    };

    /// <summary>A Variable card with another name, type or initial value; its Read and Set cards follow, without the wires a new type does not fit.</summary>
    public static GpuEdit[] Change(KernelGraph kernel, GpuNode variable, string name, GpuType type, IReadOnlyList<double> initial)
    {
        var width = GpuOperationRegistry.Width(type);
        var next = variable with { Attribute = name, Type = type, SourceSpan = null,
            Value = type == variable.Type && initial.Count == width ? [.. initial] : [.. new double[width]] };
        var edits = new List<GpuEdit> { Update(kernel, next) };
        // With two cards of one name, the other keeps the name's Read and Set cards.
        if (string.IsNullOrWhiteSpace(variable.Attribute) || kernel.Nodes.Any(node => node.Op == GpuOp.Variable && node.Id != variable.Id && node.Attribute == variable.Attribute))
            return [.. edits];
        foreach (var use in kernel.Nodes.Where(node => node.Op is GpuOp.ReadVariable or GpuOp.SetVariable && node.Attribute == variable.Attribute))
            edits.AddRange(Name(kernel, use, name, type));
        return [.. edits];
    }

    /// <summary>A Read or Set takes the type of the variable it names.</summary>
    public static GpuEdit[] Choose(KernelGraph kernel, GpuNode use, string? name) => Name(kernel, use, name,
        kernel.Nodes.FirstOrDefault(node => node.Op == GpuOp.Variable && node.Attribute == name)?.Type ?? use.Type);

    private static GpuEdit[] Name(KernelGraph kernel, GpuNode use, string? name, GpuType type)
    {
        if (type == use.Type) return [Update(kernel, use with { Attribute = name, SourceSpan = null })];
        var next = use with { Attribute = name, Type = type, SourceSpan = null, InputDefaults = null, Inputs = use.Op == GpuOp.SetVariable ? [use.Inputs.FirstOrDefault() ?? "", ""] : [] };
        return [Update(kernel, next), .. use.Op != GpuOp.ReadVariable ? [] : kernel.Nodes.SelectMany(node => node.Inputs.Select((source, input) => (node.Id, source, input)))
                .Where(wire => wire.source == use.Id).Select(wire => new GpuEdit { Action = "disconnect", KernelId = kernel.Id, NodeId = wire.Id, Input = wire.input }),
            .. kernel.Writes.Where(write => write.Value == use.Id).Select(write => new GpuEdit { Action = "write-remove", KernelId = kernel.Id, NodeId = write.Id })];
    }

    private static GpuEdit Update(KernelGraph kernel, GpuNode node) => new() { Action = "update", KernelId = kernel.Id, Node = node };
}
