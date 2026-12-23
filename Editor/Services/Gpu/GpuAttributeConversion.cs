using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Gpu;

/// <summary>#359: a variable of a GPU particle's Update kernel becomes a custom attribute, and back (on the CPU: ParticleAttributeConversion).</summary>
public static class GpuAttributeConversion
{
    /// <summary>Whether a right click on the node offers the conversion, and which: true = to an attribute, false = to a variable.</summary>
    public static bool? Offered(KernelGraph kernel, GpuNode node) => kernel.Stage != KernelStage.Update ? null : node.Op switch
    {
        GpuOp.Variable => true,
        GpuOp.ReadAttribute when node.Attribute is { } name && !ParticleAbi.IsBuiltinAttribute(name) && GpuVariableEdits.Types.Contains(node.Type) => false,
        _ => null
    };

    public static GpuEdit[] ToAttribute(GpuEditorState state, KernelGraph kernel, GpuNode variable)
    {
        var program = state.Program;
        var before = variable.Attribute ?? "";
        if (string.IsNullOrWhiteSpace(before) || kernel.Nodes.Count(node => node.Op == GpuOp.Variable && node.Attribute == before) > 1)
            throw new ParticleAttributeConversion.RefusedException("ParticleAttribute.Convert.Name");
        var name = Free(string.Concat(before.Trim().Select(letter => char.IsLetterOrDigit(letter) ? letter : '_')) is var plain && char.IsDigit(plain[0]) ? "_" + plain : plain,
            program.Attributes.Select(attribute => attribute.Id));
        var edits = new List<GpuEdit> { new() { Action = "attribute-add", Attribute = new(name, variable.Type) } };
        GpuEdit Edit(string action, string? node = null) => new() { Action = action, KernelId = kernel.Id, NodeId = node };
        GpuNode? read = null;
        foreach (var node in kernel.Nodes.Where(node => node.Op == GpuOp.ReadVariable && node.Attribute == before))
            edits.Add(Edit("update") with { Node = read = new() { Id = node.Id, Op = GpuOp.ReadAttribute, Type = node.Type, Attribute = name } });
        foreach (var set in kernel.Nodes.Where(node => node.Op == GpuOp.SetVariable && node.Attribute == before))
        {
            var at = state.Positions.GetValueOrDefault(GpuParticleEditorService.Key(kernel.Id, set.Id)) ?? new(60, 60);
            string Add(GpuNode node, double x, double y) { edits.Add(Edit("add") with { Node = node, Position = new(at.X + x, at.Y + y) }); return node.Id; }
            static string Id() => "n_" + Guid.NewGuid().ToString("N");
            List<double>? Typed(int input) => set.InputDefaults is { } saved && input < saved.Count && saved[input] is { Count: > 0 } numbers ? numbers : null;
            var width = GpuOperationRegistry.Width(set.Type);
            var value = set.Inputs.ElementAtOrDefault(1) is { Length: > 0 } wired ? wired
                : Add(new() { Id = Id(), Op = GpuOp.Constant, Type = set.Type, Value = Typed(1) is { } numbers && numbers.Count == width ? [.. numbers] : [.. new double[width]] }, -260, 90);
            var condition = set.Inputs.FirstOrDefault() ?? "";
            if (condition.Length == 0 && Typed(0) is [0]) condition = Add(new() { Id = Id(), Op = GpuOp.Constant, Type = GpuType.Bool, Value = [0] }, -260, -90);
            if (condition.Length > 0) // the value so far, unless the condition holds
            {
                var old = read?.Id ?? Add(new() { Id = Id(), Op = GpuOp.ReadAttribute, Type = set.Type, Attribute = name }, -260, 0);
                value = Add(new() { Id = Id(), Op = GpuOp.Choose, Type = set.Type, Inputs = [condition, old, value] }, 0, 0);
            }
            edits.Add(Edit("write") with { Write = new("w_" + Guid.NewGuid().ToString("N"), name, value) });
            edits.Add(Edit("remove", set.Id));
        }
        edits.Add(Edit("remove", variable.Id));
        if (variable.Value.Any(number => number != 0)) // an attribute is 0 at birth
        {
            var spawn = program.Flow.FirstOrDefault(step => step.Kind == FlowKind.Spawn)?.Kernel is { } id && program.Kernels.FirstOrDefault(item => item.Id == id) is { } found ? found
                : throw new ParticleAttributeConversion.RefusedException("ParticleAttribute.Convert.NoSpawn");
            var constant = new GpuNode { Id = "n_" + Guid.NewGuid().ToString("N"), Op = GpuOp.Constant, Type = variable.Type, Value = [.. variable.Value] };
            edits.Add(new() { Action = "add", KernelId = spawn.Id, Node = constant });
            edits.Add(new() { Action = "write", KernelId = spawn.Id, Write = new("w_" + Guid.NewGuid().ToString("N"), name, constant.Id) });
        }
        return [.. edits];
    }

    public static GpuEdit[] ToVariable(GraphSnapshot root, GraphNodeSnapshot container, GpuEditorState state, KernelGraph kernel, string name)
    {
        var program = state.Program;
        var attribute = program.Attributes.FirstOrDefault(item => item.Id == name) ?? throw new ParticleAttributeConversion.RefusedException("ParticleAttribute.Convert.Name");
        if (ParticleAttributeReaders.First(root, container, name, ParticleMaterialBindings.GpuAttribute(attribute)) is { } reader) throw Used(reader);
        var edits = new List<GpuEdit>();
        var initial = new double[GpuOperationRegistry.Width(attribute.Type)];
        var spawn = program.Flow.FirstOrDefault(step => step.Kind == FlowKind.Spawn)?.Kernel;
        foreach (var other in program.Kernels.Where(item => item.Id != kernel.Id))
        {
            var writes = other.Writes.Where(write => write.Attribute == name).ToArray();
            if (other.Nodes.Any(node => node.Op == GpuOp.ReadAttribute && node.Attribute == name)) throw Used(other.Id);
            if (writes.Length == 0) continue;
            // One constant for every new particle is the initial value.
            if (other.Id != spawn || writes.Length != 1 || other.Nodes.FirstOrDefault(node => node.Id == writes[0].Value) is not { Op: GpuOp.Constant } constant || constant.Value.Count != initial.Length)
                throw Used(other.Id);
            initial = [.. constant.Value];
            if (other.Nodes.All(node => !node.Inputs.Contains(constant.Id)) && other.Writes.Count(write => write.Value == constant.Id) == 1)
                edits.Add(new() { Action = "remove", KernelId = other.Id, NodeId = constant.Id });
        }
        GpuEdit Edit(string action) => new() { Action = action, KernelId = kernel.Id };
        var reads = kernel.Nodes.Where(node => node.Op == GpuOp.ReadAttribute && node.Attribute == name).ToArray();
        var at = reads.Select(node => state.Positions.GetValueOrDefault(GpuParticleEditorService.Key(kernel.Id, node.Id))).FirstOrDefault(place => place is not null) ?? new(60, 200);
        var variable = Free(name, GpuVariableEdits.Names(kernel));
        edits.Add(Edit("add") with { Position = new(at.X, at.Y - 160), Node = new() { Id = "n_" + Guid.NewGuid().ToString("N"), Op = GpuOp.Variable, Type = attribute.Type, Attribute = variable, Value = [.. initial] } });
        edits.AddRange(reads.Select(node => Edit("update") with { Node = new() { Id = node.Id, Op = GpuOp.ReadVariable, Type = node.Type, Attribute = variable } }));
        if (kernel.Writes.LastOrDefault(write => write.Attribute == name) is { } last)
            edits.Add(Edit("add") with { Position = new(at.X + 520, at.Y), Node = new() { Id = "n_" + Guid.NewGuid().ToString("N"), Op = GpuOp.SetVariable, Type = attribute.Type, Attribute = variable, Inputs = ["", last.Value] } });
        edits.Add(new() { Action = "attribute-remove", NodeId = name }); // its writes go with it
        return [.. edits];

        ParticleAttributeConversion.RefusedException Used(string by) => new("ParticleAttribute.Convert.Used", name, by);
    }

    private static string Free(string name, IEnumerable<string> taken)
    {
        var names = taken.ToHashSet(StringComparer.Ordinal);
        for (var number = 1; ; number++)
            if ((number == 1 ? name : $"{name}{number}") is var free && !names.Contains(free)) return free;
    }
}
