using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #395 (docs/design/effect-ir.md, section 2): which node each operator of a kernel comes from, through every step of <see cref="GpuCompiler.Lower"/>.
/// The handlers do not say it: a node that one of them made belongs to the replaced node whose result needs it.
/// </summary>
internal static class GpuOwners
{
    public static GpuProgram Declare(GpuProgram program) => program with { Kernels = program.Kernels.Select(Declare).ToList() };

    /// <summary>Every node and write is its own, but for those that already name one (a Render Graph's operators name its nodes).</summary>
    public static KernelGraph Declare(KernelGraph kernel)
    {
        var declared = new List<IrNode>(kernel.Declared ?? []);
        IrNode Own(string id, IReadOnlyList<string>? cards = null)
        {
            var made = new IrNode(id, kernel.Id) { Cards = cards ?? [] };
            declared.Add(made);
            return made;
        }
        return kernel with
        {
            Nodes = kernel.Nodes.Select(node => node.Owner is null ? node with { Owner = Own(node.Id, node.Cards) } : node).ToList(),
            Writes = kernel.Writes.Select(write => write.Owner is null ? write with { Owner = Own(write.Id) } : write).ToList(),
            Declared = declared
        };
    }

    public static GpuProgram Assign(GpuProgram before, GpuProgram after, string step)
    {
        if (ReferenceEquals(before, after)) return after;
        var old = before.Kernels.ToDictionary(kernel => kernel.Id, StringComparer.Ordinal);
        return after with { Kernels = after.Kernels.Select(kernel => Assign(old[kernel.Id], kernel, step)).ToList() };
    }

    /// <summary>
    /// Gives an owner to all that <paramref name="step"/> made: the replaced node that needs it, a further one that needs it too as
    /// <see cref="GpuNode.AlsoFor"/>, and the step itself for what no node asked for.
    /// </summary>
    /// <param name="replacements">What stands for a replaced node whose id is gone.</param>
    /// <param name="lower">The step for one kernel, when it works on nodes of their own: the test then lowers each of them alone.</param>
    public static KernelGraph Assign(KernelGraph before, KernelGraph after, string step, IReadOnlyDictionary<string, string>? replacements = null,
        Func<KernelGraph, KernelGraph>? lower = null)
    {
        var result = Named(before, after, step, replacements);
        if (lower is not null && before.Declared is not null && !ReferenceEquals(before, after)) GpuIr.Watch?.Lowered(before, result, lower);
        return result;
    }

    private static KernelGraph Named(KernelGraph before, KernelGraph after, string step, IReadOnlyDictionary<string, string>? replacements)
    {
        if (ReferenceEquals(before, after) || before.Declared is null) return after;
        var made = after.Nodes.Where(node => node.Owner is null).ToDictionary(node => node.Id, StringComparer.Ordinal);
        if (made.Count == 0 && replacements is null && after.Writes.All(write => write.Owner is not null)) return after;
        var now = after.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        var results = before.Nodes.Select(node => node.Id).Concat(replacements?.Values ?? []).ToHashSet(StringComparer.Ordinal);
        var claims = new Dictionary<string, List<IrNode>>(StringComparer.Ordinal);
        void Claim(IrNode owner, string result)
        {
            var open = new Stack<string>([result]);
            while (open.TryPop(out var id))
            {
                // The result of another node is its own.
                if (!made.TryGetValue(id, out var node) || id != result && results.Contains(id)) continue;
                if (!claims.TryGetValue(id, out var owners)) claims.Add(id, owners = []);
                if (owners.Contains(owner)) continue;
                owners.Add(owner);
                for (var index = node.Inputs.Count - 1; index >= 0; index--) open.Push(node.Inputs[index]);
            }
        }
        foreach (var node in before.Nodes)
        {
            if (node.Owner is not { } owner) continue;
            if (made.ContainsKey(node.Id)) Claim(owner, node.Id);
            else if (replacements?.TryGetValue(node.Id, out var by) == true)
            {
                if (made.ContainsKey(by)) Claim(owner, by);
                else owner.Lowered ??= IrNodeState.Place; // one of its inputs, as it is
            }
        }
        // A node that stays can read something new.
        foreach (var node in before.Nodes)
        {
            if (node.Owner is not { } owner || !now.TryGetValue(node.Id, out var stays) || made.ContainsKey(node.Id)) continue;
            for (var index = 0; index < stays.Inputs.Count; index++)
            {
                var was = index < node.Inputs.Count ? node.Inputs[index] : "";
                if (was != stays.Inputs[index] && replacements?.ContainsKey(was) != true) Claim(owner, stays.Inputs[index]);
            }
        }
        IrNode? itself = null;
        IrNode Step() => itself ??= new(step, after.Id, fromStep: true);
        return after with
        {
            Nodes = after.Nodes.Select(node => node.Owner is not null ? node : claims.TryGetValue(node.Id, out var owners)
                ? node with { Owner = owners[0], AlsoFor = owners.Count > 1 ? owners[1..] : null } : node with { Owner = Step() }).ToList(),
            Writes = after.Writes.Select(write => write.Owner is null ? write with { Owner = Step() } : write).ToList()
        };
    }
}
